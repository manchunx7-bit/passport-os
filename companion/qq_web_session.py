"""Attach the signed-in WEB session to the SDK's account and playback requests."""

from contextvars import ContextVar
from dataclasses import replace

from qqmusic_api import Client
from qqmusic_api.core.transport import NiquestsTransport, TransportError
from qqmusic_api.core.versioning import Platform


_MUSIC_CGI = "https://u.y.qq.com/cgi-bin/musicu.fcg"
_PLAY = ("music.vkey.GetVkey", "UrlGetVkey")
_GUESS = ("music.radioProxy.MbTrackRadioSvr", "get_radio_track")
_COLLECTED = ("music.musicasset.PlaylistFavRead", "CgiGetPlaylistFavInfo")


def _authorized_request(request, credential, operation=_PLAY):
    payload = request.kwargs.get("json", {})
    item = payload.get("req_0", {})
    if (request.method != "POST" or request.url != _MUSIC_CGI
            or set(payload) != {"comm", "req_0"}
            or payload["comm"].get("platform") != "yqq.json"
            or payload["comm"].get("uin") != str(credential.musicid)
            or operation not in (_PLAY, _GUESS, _COLLECTED)
            or (item.get("module"), item.get("method")) != operation):
        raise TransportError("Unexpected destination or method for QQ Music authorization")
    # These are the session cookie names used by qqmusic-api-python 0.9.0's HttpExecutor.
    uin = credential.str_musicid or str(credential.musicid)
    cookies = {"uin": uin, "qqmusic_uin": uin,
               "qm_keyst": credential.musickey, "qqmusic_key": credential.musickey}
    return replace(request, kwargs={**request.kwargs, "cookies": cookies, "allow_redirects": False})


class _AccountTransport(NiquestsTransport):
    def __init__(self):
        super().__init__()
        self.account_scope = ContextVar("qq_account_scope", default=None)

    async def request_many(self, requests, *, return_exceptions=True):
        scope = self.account_scope.get()
        if scope is not None:
            requests = [_authorized_request(request, *scope) for request in requests]
        return await super().request_many(requests, return_exceptions=return_exceptions)


class WebMusicClient(Client):
    def __init__(self, *, device_path):
        self._account_transport = _AccountTransport()
        super().__init__(platform=Platform.WEB, device_path=device_path, transport=self._account_transport)

    async def _call_with_session(self, operation, method, *args, **kwargs):
        credential = self.credential
        scope = self._account_transport.account_scope
        token = scope.set((credential, operation) if credential.is_valid() else None)
        try:
            return await method(*args, credential=credential, **kwargs)
        finally:
            scope.reset(token)

    async def playback_urls(self, files):
        return await self._call_with_session(_PLAY, self.song.get_song_urls, files)

    async def personal_recommendations(self):
        return await self._call_with_session(_GUESS, self.recommend.get_guess_recommend)

    async def collected_playlists(self, page, num):
        return await self._call_with_session(_COLLECTED, self.user.get_fav_songlist,
                                             self.credential.encrypt_uin, page=page, num=num)
