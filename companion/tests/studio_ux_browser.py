"""Exercise Studio through its real HTTP routes and browser DOM, with a local device double.

Run manually with: python companion/tests/studio_ux_browser.py --channel msedge
"""

from __future__ import annotations

import argparse
from copy import deepcopy
from pathlib import Path
import sys
import threading
import time
from types import SimpleNamespace
from unittest.mock import patch

from playwright.sync_api import expect, sync_playwright

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from studio_app import APP_NAMES, StudioBackend, create_http_server


class Device:
    def __init__(self):
        self.calls = []
        self.fail_next = False
        self.hold = threading.Event()
        self.hold.set()
        self.due = int(time.time()) + 86400
        self.state = {
            "online": True,
            "ip": "127.0.0.1",
            "auth": {"required": True, "paired": True, "did": "fixture"},
            "status": {
                "pomo": {"phase": 0, "status": 0, "remaining": 1500},
                "volume": 23,
                "battery": 76,
                "screen_on": False,
            },
            "reminders": {
                "ok": True,
                "items": [
                    {
                        "id": 3,
                        "status": 1,
                        "due": self.due,
                        "repeat_days": 127,
                        "title": "给花浇水",
                    },
                    {"id": 4, "status": 2, "due": self.due, "title": "还书"},
                    {"id": 5, "status": 3, "due": self.due, "title": "取快递"},
                ],
            },
            "lists": {
                "ok": True,
                "active_list": {
                    "id": 7,
                    "title": "出门",
                    "items": [{"id": 2, "text": "带钥匙", "done": False}],
                },
            },
            "profile": {"ok": True, "name": "测试名片", "city": "", "signature": ""},
        }

    def snapshot(self):
        return deepcopy(self.state)

    def cached_avatar(self):
        return None

    def cached_screen(self):
        return None, {}

    def online(self):
        return False  # Do not capture any hardware.

    def refresh_all(self):
        pass

    def pair_begin(self):
        self.calls.append(("pair_begin", {}, {}))
        self.state["auth"]["pairing_left"] = 60
        return {"ok": True}

    def pair_finish(self, code):
        self.calls.append(("pair_finish", {}, {}))
        self.hold.wait(4)
        if code != "123456":
            return {"ok": False, "error": "bad_code", "left": 2}
        self.state["auth"].update({"paired": True, "pairing_left": 0})
        return {"ok": True}

    def rpc(self, op, data, **options):
        self.calls.append((op, dict(data), options))
        self.hold.wait(4)
        if self.fail_next:
            self.fail_next = False
            return {"ok": False, "error": "timeout"}
        st = self.state["status"]
        reminders = self.state["reminders"]["items"]
        items = self.state["lists"]["active_list"]["items"]
        if op == "app_set_enabled":
            if getattr(self, "switch_busy", False):
                self.switch_busy = False
                return {"ok": False, "error": "busy"}
            bit = 1 << data["app"]
            st["disabled_apps"] = st["disabled_apps"] & ~bit if data["enabled"] else st["disabled_apps"] | bit
            return dict(ok=True, disabled_apps=st["disabled_apps"])
        if op == "settings_set":
            st.update(data)
            return dict(ok=True, **data)
        if op == "pomodoro":
            st["pomo"]["status"] = {"start": 1, "pause": 2, "resume": 1, "reset": 0}[
                data["action"]
            ]
        elif op == "list_item_add":
            items.append({"id": 99, "text": data["text"], "done": False})
        elif op == "list_item_set":
            next(i for i in items if i["id"] == data["item_id"])["done"] = data["done"]
        elif op == "list_item_remove":
            items[:] = [i for i in items if i["id"] != data["item_id"]]
        elif op == "reminder_change":
            it = next(i for i in reminders if i["id"] == data["reminder_id"])
            assert data["expected_due"] == it["due"]
            if data["erase"]:
                reminders.remove(it)
            elif it["repeat_days"]:
                it["due"] += 86400
            else:
                it["status"] = 2
        elif op == "reminder_create":
            reminders.append(dict(data, id=6, status=1))
        elif op == "profile_set":
            self.state["profile"].update(data)
        else:
            raise AssertionError(op)
        return {"ok": True}


def run(channel=None, screenshots=None):
    dev = Device()
    voice = {"enabled": True, "paired_voice": True, "linked": False, "bind_error": ""}
    voice["config"] = {"voice_mode": "monitor", "hotkey_key": "f9", "hotkey_mode": "tap",
                       "pc_ptt": False, "inject_enabled": False, "audio_device": "CABLE Input"}
    physical_mic = {"id": "{0.0.1.00000000}.{ef2bd383-b541-4e43-b594-da23984dd6ca}",
                    "name": "桌面麦克风 (USB Audio)"}
    virtual_mic = {"id": "{0.0.1.00000000}.{aabb540e-884e-43c9-a889-e119f8260d07}",
                   "name": "CABLE Output (VB-Audio Virtual Cable)"}
    capture = {"devices": [physical_mic, virtual_mic], "default_id": virtual_mic["id"],
               "communications_id": physical_mic["id"]}
    capture_writes = []

    def switch_capture(endpoint_id):
        capture_writes.append(endpoint_id)
        if not any(device["id"] == endpoint_id for device in capture["devices"]):
            raise OSError("所选麦克风已断开")
        capture.update(default_id=endpoint_id, communications_id=endpoint_id)
        return deepcopy(capture)

    mic = {"active": False, "manual_active": False}
    manual_calls = []
    pet = {"supported": True, "renderer": "3d", "config": {"character": "rongrong"}}

    def save_pet(patch):
        pet["config"].update(patch)
        return {"ok": True, "config": dict(pet["config"])}

    def manual(active):
        manual_calls.append(active)
        mic.update(active=active, manual_active=active)
        return {"ok": True}

    backend = SimpleNamespace(
        device=dev,
        state_payload=lambda: {"app_names": APP_NAMES, "device": deepcopy(dev.state), "voice": deepcopy(voice),
                               "auto_mic": dict(mic), "pet": deepcopy(pet)},
        set_manual_bg_mic=manual,
        save_pet_config=save_pet,
        telemetry=SimpleNamespace(history=lambda **_: {}),
        voice=SimpleNamespace(snapshot=lambda: {}),
    )
    backend._volume_lock = threading.Lock()
    backend._audible_volume = {}
    backend.set_speaker = StudioBackend.set_speaker.__get__(backend)
    maximized = False

    def toggle_maximize():
        nonlocal maximized
        maximized = not maximized
        return {"ok": True, "maximized": maximized}

    server = create_http_server(backend, window_ctrl={
        "is_visible": lambda: False, "is_maximized": lambda: maximized,
        "minimize": lambda: None, "toggle_maximize": toggle_maximize, "hide": lambda: None,
    })
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        with (
            patch("studio_app.list_capture_devices", side_effect=lambda: deepcopy(capture)),
            patch("studio_app.set_default_capture_device", side_effect=switch_capture),
            sync_playwright() as pw,
        ):
            browser = pw.chromium.launch(channel=channel, headless=True)
            page = browser.new_page(
                viewport={"width": 1152, "height": 800}, timezone_id="UTC"
            )
            page.set_default_timeout(5000)
            errors = []
            page.on("pageerror", lambda error: errors.append(str(error)))
            origin = f"http://127.0.0.1:{server.server_port}"
            state_url = origin + "/api/state"
            page.route(state_url, lambda route: route.abort())
            page.goto(origin)

            def tab(name):
                page.locator(f'.nav-item[data-tab="{name}"]').click()

            def el(name):
                return page.locator("#" + name)

            def two_polls():
                for _ in range(2):
                    page.wait_for_event(
                        "response", predicate=lambda r: r.url == origin + "/api/state"
                    )

            def shot(name):
                if screenshots:
                    screenshots.mkdir(parents=True, exist_ok=True)
                    page.screenshot(path=screenshots / f"{name}.png")

            expect(el("topCapsuleText")).to_have_text("Studio 服务暂未响应")
            expect(el("offlineBanner")).to_contain_text("本机 Studio 服务")
            expect(el("volumeSlider")).to_be_disabled()
            expect(el("volumeVal")).to_have_text("—")
            expect(el("brightnessVal")).to_have_text("—")
            expect(el("keySoundUnknown")).to_be_visible()
            expect(el("mirrorRefreshBtn")).to_be_disabled()
            expect(page.locator(".remote-app-btn:enabled")).to_have_count(0)
            dev.state["online"] = False
            page.unroute(state_url)
            expect(el("offlineBanner")).to_contain_text("相同的局域网")
            expect(el("mVoicePill")).to_have_text("未连接")
            expect(el("screenshotBtn")).to_be_enabled()
            shot("studio-waiting-device")
            dev.state["online"] = True
            expect(el("volumeVal")).to_have_text("23%")
            expect(el("mirrorRefreshBtn")).to_be_enabled()
            page.route(state_url, lambda route: route.fulfill(status=503, json={}))
            expect(el("offlineBanner")).to_contain_text("上次同步于")
            expect(el("volumeVal")).to_have_text("—")
            expect(page.locator(".remote-app-btn:enabled")).to_have_count(0)
            page.unroute(state_url)
            expect(el("offlineBanner")).to_be_hidden()
            expect(el("volumeVal")).to_have_text("23%")
            print("PASS first launch, local service interruption, offline device and automatic recovery")
            el("muteQuickBtn").click()
            expect(el("muteQuickBtn")).to_have_text("取消静音")
            el("muteQuickBtn").click()
            expect(el("volumeVal")).to_have_text("23%")
            assert (
                backend.set_speaker()["volume"] == 0
            )  # Same entry point used by the real tray.
            expect(el("muteQuickBtn")).to_have_text("取消静音")
            el("muteQuickBtn").click()
            expect(el("volumeVal")).to_have_text("23%")
            print("PASS original volume restored across window and tray")
            dev.state["status"].update(manageable_apps=(1 << 13) | (1 << 18), disabled_apps=0)
            page.locator("details:has(#appSwitches) summary").click()
            qq = page.locator('#appSwitches input[value="18"]')
            netease = page.locator('#appSwitches input[value="13"]')
            cloud = page.locator('[data-appid="13"]')
            expect(qq).to_be_checked()
            expect(netease).to_be_checked()
            dev.switch_busy = True
            qq.uncheck()
            expect(el("qqMusicOpenBtn")).to_be_hidden()
            expect(cloud).to_be_visible()
            netease.uncheck()
            expect(cloud).to_be_hidden()
            qq.check()
            expect(el("qqMusicOpenBtn")).to_be_visible()
            expect(cloud).to_be_hidden()
            shot("music-independent")
            netease.check()
            expect(cloud).to_be_visible()
            page.locator("details:has(#appSwitches) summary").click()
            print("PASS independent music visibility")
            tab("tasks")
            expect(el("pomoPauseBtn")).to_be_hidden()
            expect(el("pomoResetBtn")).to_be_hidden()
            el("pomoStartBtn").click()
            expect(el("pomoPauseBtn")).to_have_text("暂停")
            expect(el("pomoStartBtn")).to_be_hidden()
            el("pomoPauseBtn").click()
            expect(el("pomoPauseBtn")).to_have_text("继续")
            el("pomoResetBtn").click()
            expect(page.get_by_role("button", name="确认重置本轮")).to_be_visible()
            page.keyboard.press("Escape")
            expect(el("pomoResetBtn")).to_have_text("重置")
            el("pomoPauseBtn").click()
            expect(el("pomoPauseBtn")).to_have_text("暂停")
            el("pomoPauseBtn").click()
            el("pomoResetBtn").click()
            page.get_by_role("button", name="确认重置本轮").click()
            expect(el("pomoStartBtn")).to_be_visible()
            print("PASS start/pause/resume/reset, cancel and confirm")
            recurring = (
                el("remindersList").locator(".task-row").filter(has_text="给花浇水")
            )
            expect(
                el("remindersList")
                .locator(".task-row")
                .filter(has_text="还书")
                .get_by_role("button", name="标记完成")
            ).to_have_count(0)
            expect(
                el("remindersList")
                .locator(".task-row")
                .filter(has_text="取快递")
                .get_by_role("button", name="标记完成")
            ).to_be_visible()
            expect(
                el("remindersList").get_by_text("已错过", exact=False)
            ).to_be_visible()
            done = recurring.get_by_role("button", name="完成本次")
            done.focus()
            two_polls()
            expect(done).to_be_focused()
            done.click()
            expect(el("taskFeedback")).to_have_text("本次已完成，下一次仍会提醒")
            assert dev.state["reminders"]["items"][0]["due"] == dev.due + 86400
            recurring.get_by_role("button", name="删除", exact=True).click()
            two_polls()
            expect(recurring.get_by_role("button", name="取消")).to_be_focused()
            shot("studio-confirm")
            recurring.get_by_role("button", name="取消").click()
            assert len(dev.state["reminders"]["items"]) == 3
            el("reminderInput").fill("给自己一个提醒")
            el("reminderForm").get_by_role("button").click()
            expect(el("remindersList").get_by_text("给自己一个提醒")).to_be_visible()
            expect(el("reminderInput")).to_have_value("")
            req = next(entry for entry in dev.calls if entry[0] == "reminder_create")
            assert req[1]["utc_offset_min"] == 0 and req[2] == {"retries": 1}
            print(
                "PASS reminder statuses, recurring occurrence, inline cancel, focus, UTC and one send"
            )
            page.locator("[data-sub=lists]").click()
            check = el("checklistBox").get_by_role("button", name="带钥匙")
            check.click()
            expect(check).to_have_attribute("aria-pressed", "true")
            check.click()
            expect(check).to_have_attribute("aria-pressed", "false")
            el("listInput").fill("带伞")
            dev.fail_next = True
            el("listForm").get_by_role("button").click()
            expect(el("taskFeedback")).to_contain_text("核对")
            expect(el("listInput")).to_have_value("带伞")
            el("listForm").get_by_role("button").click()
            expect(el("listInput")).to_have_value("")
            row = el("checklistBox").locator(".task-row").filter(has_text="带伞")
            row.get_by_role("button", name="删除").click()
            tab("voice")
            tab("tasks")
            expect(row.get_by_role("button", name="确认删除")).to_have_count(0)
            row.get_by_role("button", name="删除").click()
            row.get_by_role("button", name="确认删除").click()
            expect(row).to_have_count(0)
            assert len([op for op, *_ in dev.calls if op == "list_item_remove"]) == 1
            el("listInput").fill("断线草稿")
            dev.state["online"] = False
            expect(el("pomoBanner")).to_be_hidden()
            expect(el("listForm").get_by_role("button")).to_be_disabled()
            expect(el("checklistBox")).to_contain_text("设备连接后会自动同步")
            shot("studio-offline")
            dev.state["online"] = True
            expect(el("listForm").get_by_role("button")).to_be_enabled()
            expect(el("listInput")).to_have_value("断线草稿")
            shot("studio-tasks")
            print(
                "PASS reversible check, delete once, navigation cancel, network error/recovery and retained draft"
            )
            hits = len(dev.calls)
            invalid = page.request.post(
                origin + "/api/tasks/list",
                data={"action": "mistype", "list_id": 7, "item_id": 2},
                headers={"Origin": origin},
            )
            assert invalid.status == 400 and len(dev.calls) == hits
            invalid = page.request.post(
                origin + "/api/tasks/reminder",
                data={"action": "mistype", "id": 3},
                headers={"Origin": origin},
            )
            assert invalid.status == 400 and len(dev.calls) == hits
            tab("card")
            expect(el("profileNameInput")).to_have_value("测试名片")
            expect(el("pushProfileBtn")).to_be_disabled()
            el("profileNameInput").fill("第一版")
            dev.hold.clear()
            el("pushProfileBtn").click()
            el("profileNameInput").fill("第二版")
            dev.hold.set()
            two_polls()
            expect(el("profileNameInput")).to_have_value("第二版")
            expect(el("pushProfileBtn")).to_be_enabled()
            el("pushProfileBtn").click()
            expect(el("pushProfileBtn")).to_be_disabled()
            two_polls()
            el("profileNameInput").fill("本地草稿")
            dev.state["profile"].update({"name": "另一端姓名", "city": "新城市"})
            expect(el("profileCityInput")).to_have_value("新城市")
            before = len(dev.calls)
            page.once("dialog", lambda dlg: dlg.dismiss())
            el("pushProfileBtn").click()
            assert len(dev.calls) == before
            expect(el("profileNameInput")).to_have_value("本地草稿")
            page.once("dialog", lambda dlg: dlg.accept())
            el("pushProfileBtn").click()
            two_polls()
            assert (
                dev.calls[-1][1] == {"name": "本地草稿"}
                and dev.state["profile"]["city"] == "新城市"
            )
            print(
                "PASS invalid actions rejected; concurrent drafts, field merge and overwrite consent"
            )
            tab("overview")
            dev.state["auth"]["paired"] = False
            expect(el("pairCard")).to_be_visible()
            expect(el("sidebarFwText")).to_have_text("待配对")
            expect(el("mVoicePill")).to_have_text("待配对")
            expect(page.locator(".remote-app-btn:enabled")).to_have_count(0)
            el("pairStartBtn").click()
            expect(el("pairCodeRow")).to_be_visible()
            el("pairCodeInput").fill("123")
            expect(el("pairFinishBtn")).to_be_disabled()
            el("pairCodeInput").fill("111111")
            el("pairFinishBtn").click()
            expect(el("pairMsg")).to_contain_text("2 次")
            el("pairCodeInput").fill("123456")
            dev.hold.clear()
            el("pairCodeInput").press("Enter")
            el("pairCodeInput").press("Enter")
            expect(el("pairFinishBtn")).to_be_disabled()
            dev.hold.set()
            expect(el("pairCard")).to_be_hidden()
            assert sum(op == "pair_finish" for op, *_ in dev.calls) == 2
            print(
                "PASS pair begins explicitly, incomplete code, wrong code and repeated Enter"
            )
            dev.state["status"].update(app=2, bg_mic_ready=False)
            voice["linked"] = True
            tab("voice")
            expect(el("bgMicTestBtn")).to_be_enabled()
            el("bgMicTestBtn").click()
            expect(el("bgMicTestBtn")).to_have_text("结束手动收音")
            el("bgMicTestBtn").click()
            expect(el("bgMicTestBtn")).to_have_text("开启设备麦克风")
            assert manual_calls == [True, False]
            dev.state["status"].update(app=13, bg_mic_ready=False)
            expect(el("bgMicTestBtn")).to_be_disabled()
            expect(el("loopbackBtn")).to_be_disabled()
            dev.state["status"].update(app=6, bg_mic_ready=True)
            expect(el("bgMicTestBtn")).to_be_enabled()
            expect(el("loopbackBtn")).to_be_enabled()
            print("PASS foreground microphone toggle and stale link on busy or ready home")
            expect(el("hotkeySelect")).to_have_value("f9")
            expect(el("view-voice").get_by_text("工作模式", exact=True)).to_have_count(0)
            expect(el("view-voice").get_by_text("Studio 音频输出", exact=True)).to_have_count(0)
            expect(el("pcPttSwitch")).to_have_attribute("aria-checked", "false")
            expect(el("injectSwitch")).to_have_attribute("aria-checked", "false")
            def change_voice(patch):
                if patch.get("hotkey_key") == "f10":
                    return {"ok": False, "error": "config_write_failed"}
                voice["config"].update(patch)
                return {"ok": True, "config": dict(voice["config"])}
            backend.save_voice_config = change_voice
            el("hotkeySelect").select_option("f10")
            expect(el("hotkeySelect")).to_have_value("f9")
            expect(el("toast")).to_contain_text("未保存")
            el("pcPttSwitch").click()
            expect(el("pcPttSwitch")).to_be_enabled()
            assert voice["config"]["pc_ptt"]
            expect(el("pcPttSwitch")).to_have_attribute("aria-checked", "true")
            print("PASS simplified voice settings, persisted controls and failed save rollback")
            dev.state["online"] = False
            tab("voice")
            expect(el("bgMicTestBtn")).to_be_disabled()
            capture_select = el("captureDeviceSelect")
            expect(capture_select).to_be_enabled()
            expect(capture_select).to_have_value("")
            expect(el("captureDeviceHint")).to_contain_text(virtual_mic["name"])
            expect(el("captureDeviceHint")).to_contain_text(physical_mic["name"])
            expect(capture_select.get_by_role("option", name=virtual_mic["name"], exact=False)).to_have_count(1)
            assert not capture_writes
            capture_select.scroll_into_view_if_needed()
            shot("studio-split-microphones")
            capture_url = origin + "/api/voice/capture-devices"
            with page.expect_response(lambda r: r.url == capture_url and r.request.method == "POST"):
                capture_select.select_option(virtual_mic["id"])
            expect(capture_select).to_be_enabled()
            expect(capture_select).to_have_value(virtual_mic["id"])
            assert capture["default_id"] == capture["communications_id"] == virtual_mic["id"]
            capture_select.scroll_into_view_if_needed()
            shot("studio-default-microphone")
            with page.expect_response(lambda r: r.url == capture_url and r.request.method == "POST"):
                capture_select.select_option(physical_mic["id"])
            expect(capture_select).to_be_enabled()
            assert capture["default_id"] == capture["communications_id"] == physical_mic["id"]

            # A device can be unplugged after the menu opens and before the write reaches Windows.
            capture["devices"] = [physical_mic]
            capture_select.select_option(virtual_mic["id"])
            expect(el("captureDeviceHint")).to_contain_text("断开")
            expect(capture_select).to_have_value(physical_mic["id"])
            expect(capture_select.get_by_role("option", name=virtual_mic["name"])).to_have_count(0)

            capture.update(devices=[physical_mic, virtual_mic], default_id=virtual_mic["id"],
                           communications_id=virtual_mic["id"])
            el("captureRefreshBtn").click()
            expect(capture_select).to_have_value(virtual_mic["id"])
            assert capture_writes == [virtual_mic["id"], physical_mic["id"], virtual_mic["id"]]
            print("PASS split Windows recording and calls, offline switching, unplugged-device rollback and refresh")
            tab("muse")
            expect(el("museSyncProxyBtn")).to_be_disabled()
            expect(el("museCopyReplyBtn")).to_be_disabled()
            dev.state["muse"] = {"ok": True, "reply": "模拟回复"}
            expect(el("museCopyReplyBtn")).to_be_enabled()
            page.evaluate(
                "Object.defineProperty(navigator, 'clipboard', {value:{writeText:async()=>{throw Error('denied')}}})"
            )
            el("museCopyReplyBtn").click()
            expect(el("toast")).to_contain_text("Ctrl+C")
            assert page.evaluate("getSelection().toString()") == "模拟回复"
            print(
                "PASS offline microphone and Muse actions; unsuccessful copy selects the actual reply"
            )
            dev.state["online"] = True
            check_navigation_and_feedback(page, voice, screenshots)
            check_titlebar_and_preferences(page, voice, screenshots)
            assert not errors, errors
            browser.close()
    finally:
        dev.hold.set()
        server.shutdown()
        server.server_close()
        thread.join()


def check_navigation_and_feedback(page, voice, screenshots):
    def tab(name):
        page.locator(f'nav [data-tab="{name}"]').click()

    pane = page.locator(".main-pane")
    for width, height in [(1180, 780), (940, 640)]:
        page.set_viewport_size({"width": width, "height": height})
        page.reload()
        expect(page.locator("#volumeVal")).to_have_text("23%")
        pane.evaluate("(e) => e.scrollTop = e.scrollHeight")
        overview_scroll = pane.evaluate("(e) => e.scrollTop")
        assert overview_scroll > 0
        tab("voice")
        assert pane.evaluate("(e) => e.scrollTop") == 0
        expect(page.locator("#loopbackBtn")).to_be_in_viewport()
        expect(page.locator("#petEnabledSwitch")).to_be_hidden()
        pane.evaluate("(e) => e.scrollTop = 135")
        voice_scroll = pane.evaluate("(e) => e.scrollTop")
        tab("pet")
        expect(page.locator('nav [aria-current="page"]')).to_have_text("桌面宠物")
        expect(page.get_by_role("heading", level=1, name="桌面宠物")).to_be_in_viewport()
        expect(page.locator("#petEnabledSwitch")).to_be_in_viewport()
        expect(page.locator("#loopbackBtn")).to_be_hidden()
        assert pane.evaluate("(e) => e.scrollTop") == 0
        assert pane.evaluate("(e) => e.scrollWidth <= e.clientWidth")
        if screenshots:
            page.screenshot(path=screenshots / f"desktop-pet-{width}.png")
        pane.evaluate("(e) => e.scrollTop = e.scrollHeight")
        pet_scroll = pane.evaluate("(e) => e.scrollTop")
        expect(page.locator("#petCtSwitch")).to_be_in_viewport()
        tab("overview")
        assert abs(pane.evaluate("(e) => e.scrollTop") - overview_scroll) <= 1
        tab("pet")
        assert pane.evaluate("(e) => e.scrollTop") == pet_scroll
        tab("voice")
        assert pane.evaluate("(e) => e.scrollTop") == voice_scroll
    print("PASS independent voice and pet pages, controls and scroll positions at both window sizes")

    tab("pet")
    rabbit = page.locator('#petCharSeg [data-char="rabbit"]')
    with page.expect_response(lambda r: r.url.endswith("/api/pet/config") and r.ok):
        rabbit.click()
    page.reload()
    tab("pet")
    expect(rabbit).to_have_attribute("aria-pressed", "true")
    atlas_width, atlas_height = page.evaluate("""async () => {
      const atlas = new Image();
      atlas.src = '/assets/pet/portraits.webp';
      await atlas.decode();
      return [atlas.naturalWidth, atlas.naturalHeight];
    }""")
    characters = page.locator("#petCharSeg [data-char]").count()
    skins = page.locator("#petSkinSeg [data-skin]").count()
    assert atlas_width * skins == atlas_height * characters, (
        f"Portrait atlas {atlas_width}×{atlas_height} must fit {characters}×{skins} square tiles"
    )
    tab("voice")
    print("PASS selected pet survives reopening the page and all portrait columns fit")

    voice["events"] = [
        {"time": "09:45:06", "text": "设备结束录音（5.0s）"},
        {"time": "09:45:01", "text": "设备开始录音"},
    ]
    voice["loopback_status"] = "试音完成：已在电脑回放 (5.0s)"
    expect(page.locator("#voiceLatest")).to_contain_text("设备结束录音")
    pane.evaluate("(e) => e.scrollTop = 0")
    expect(page.locator("#voiceLatest")).to_be_in_viewport()
    if screenshots:
        page.screenshot(path=screenshots / "voice-feedback-small.png")
        page.set_viewport_size({"width": 1180, "height": 780})
        page.screenshot(path=screenshots / "voice-feedback.png")
    page.locator("#voiceHistory summary").click()
    expect(page.locator("#voiceEventsList")).to_contain_text("设备开始录音")
    voice["events"] = []
    expect(page.locator("#voiceLatest")).to_be_hidden()
    expect(page.locator("#voiceHistory")).to_be_hidden()

    page.evaluate("""() => {
      const ctx = document.querySelector('#voiceWaveCanvas').getContext('2d');
      const clear = ctx.clearRect.bind(ctx);
      window.wavePaints = 0;
      ctx.clearRect = (...args) => { window.wavePaints++; clear(...args); };
    }""")
    tab("pet")
    page.evaluate("window.wavePaints = 0")
    for _ in range(2):
        page.wait_for_event("response", predicate=lambda r: r.url.endswith("/api/state"))
    assert page.evaluate("window.wavePaints") == 0
    tab("voice")
    page.wait_for_function("window.wavePaints > 0")
    print("PASS latest voice event, earlier records and hidden waveform drawing")

    tab("tasks")
    reminder = page.locator("#reminderDateTime")
    original = reminder.input_value()
    page.evaluate("window.testClock = Date.now.bind(Date); Date.now = () => testClock() + 7200000")
    expect(reminder).not_to_have_value(original)
    reminder.fill(original)
    tab("overview")
    tab("tasks")
    page.wait_for_event("response", predicate=lambda r: r.url.endswith("/api/state"))
    expect(reminder).to_have_value(original)
    print("PASS expired suggested reminder time refreshes and explicit time survives navigation")


def check_titlebar_and_preferences(page, voice, screenshots):
    expect(page.locator("#windowControls")).to_be_hidden()
    page.add_init_script("window.pywebview = {api: {}}")
    page.reload()
    expect(page.locator("#volumeVal")).to_have_text("23%")
    titlebar = page.locator("#titlebar")
    expect(titlebar.locator(".traffic-lights, #appearanceBtn, #capsuleToggleBtn")).to_have_count(0)
    caption_buttons = titlebar.locator("button[id^=win]")
    assert caption_buttons.evaluate_all("(buttons) => buttons.map(b => b.id)") == [
        "winMinBtn", "winMaxBtn", "winCloseBtn",
    ]
    appearance = page.locator(".sidebar").get_by_role("switch", name="深色外观")
    voice_tab = page.get_by_role("navigation").get_by_role("button", name="随身语音")
    capsule = page.locator("#view-voice").get_by_role("switch", name="录音时显示悬浮提示")
    pill = page.locator("#floatingPill")
    for width, height in [(940, 640), (1180, 780)]:
        page.set_viewport_size({"width": width, "height": height})
        expect(appearance).to_be_in_viewport()
        expect(caption_buttons.last).to_be_in_viewport()
        controls = [button.bounding_box() for button in caption_buttons.all()]
        status = titlebar.locator("#topCapsuleBtn").bounding_box()
        assert status["x"] + status["width"] <= controls[0]["x"]
        assert controls[0]["x"] < controls[1]["x"] < controls[2]["x"]
        if screenshots:
            page.screenshot(path=screenshots / f"studio-titlebar-{width}.png")

    for button, action in zip(caption_buttons.all(), ["minimize", "toggle_maximize", "hide"]):
        with page.expect_response(lambda res: res.url.endswith("/api/window/action")) as sent:
            button.click()
        assert sent.value.request.post_data_json == {"action": action} and sent.value.json()["ok"]
    expect(titlebar.get_by_role("button", name="还原")).to_be_visible()
    page.locator("#winTitle").dblclick()
    expect(titlebar.get_by_role("button", name="最大化")).to_be_visible()

    appearance.press("Space")
    expect(appearance).to_be_checked()
    expect(page.locator("#studioWindow")).to_have_attribute("data-appearance", "dark")
    voice_tab.click()
    expect(capsule).to_be_checked()
    voice["recording"] = True
    expect(pill).to_be_visible()
    page.locator("#pillHideBtn").click()
    expect(capsule).not_to_be_checked()
    expect(pill).to_be_hidden()
    assert page.evaluate("localStorage.getItem('passport_studio_capsule')") == "0"
    assert page.evaluate("localStorage.getItem('passport_studio_appearance')") == "dark"

    page.reload()
    expect(appearance).to_be_checked()
    expect(page.locator("#studioWindow")).to_have_attribute("data-appearance", "dark")
    voice_tab.click()
    expect(capsule).not_to_be_checked()
    capsule.press("Enter")
    expect(pill).to_be_visible()
    voice["recording"] = False
    expect(pill).to_be_hidden()
    if screenshots:
        capsule.scroll_into_view_if_needed()
        page.screenshot(path=screenshots / "studio-voice-appearance-dark.png")
    appearance.click()
    expect(page.locator("#studioWindow")).to_have_attribute("data-appearance", "light")
    print("PASS Windows caption button order and actions, sidebar appearance and recording indicator preferences")


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--channel")
    ap.add_argument("--screenshots", type=Path)
    args = ap.parse_args()
    run(args.channel, args.screenshots)
