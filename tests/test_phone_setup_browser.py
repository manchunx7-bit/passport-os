"""Exercise the shipped page in a real browser. All HTTP requests end in this fixture.

Run with Python Playwright and an installed Chromium, e.g. --channel chrome.
"""
import argparse
from contextlib import contextmanager
from pathlib import Path
from urllib.parse import urlsplit

from playwright.sync_api import expect, sync_playwright

HTML = (Path(__file__).resolve().parents[1] / 'main/apps/home/phone_setup.html').read_text(encoding='utf-8')
ORIGIN = 'http://127.0.0.1:48123'
SSID = 'Fixture Wi-Fi'


@contextmanager
def portal(browser, *, saved=False, offline=False, width=375):
    data = {'state': 'idle', 'offline': offline, 'finishing': False, 'drop': None, 'writes': [], 'reads': []}
    external = []
    js_errors = []

    def handle(route):
        url = urlsplit(route.request.url)
        path = url.path
        if url.scheme + '://' + url.netloc != ORIGIN:
            external.append(url.netloc)
            return route.abort()
        if path == '/':
            return route.fulfill(content_type='text/html; charset=utf-8', body=HTML,
                                 headers={'Set-Cookie': 'pt=1234; Path=/'})
        post = route.request.method == 'POST'
        (data['writes'] if post else data['reads']).append(path)
        if data['offline'] or (post and data['drop'] == path):
            return route.abort('internetdisconnected')
        if post:
            assert path in {'/api/profile', '/api/finish', '/api/connect'}, path
            return route.fulfill(json={'ok': True})
        replies = {
            '/api/setup': {'state': data['state'], 'finishing': data['finishing'], 'ssid': SSID,
                           'saved_network': saved, 'saved_networks': [SSID] if saved else []},
            '/api/profile': {'name': '原名字', 'signature': '原签名'},
            '/api/networks': [{'ssid': SSID, 'secure': True}], '/api/cities': [],
            '/api/cards': {'images': [], 'max': 6, 'storage_free': 99000, 'storage_reserve': 65536},
            '/api/muse': {},
        }
        assert path in replies, path
        return route.fulfill(json=replies[path])

    with browser.new_context(viewport={'width': width, 'height': 760}, is_mobile=True,
                             has_touch=True, service_workers='block') as context:
        context.route('**/*', handle)
        page = context.new_page()
        page.on('pageerror', lambda error: js_errors.append(str(error)))
        page.goto(ORIGIN)
        yield page, data
        assert not external and not js_errors, (external, js_errors)


def daily_edit(browser):
    with portal(browser, saved=True, offline=True, width=320) as (page, data):
        button = page.get_by_role('button')
        expect(page.locator('#loadStatus')).to_contain_text('设备热点')
        expect(page.locator('#title2')).to_be_hidden()
        data['offline'] = False
        button.get_by_text('重新读取').click()
        expect(page.locator('#title2')).to_be_visible()
        expect(page.locator('#connectionSummary')).to_contain_text('已保存的 Wi-Fi')
        assert '/api/networks' not in data['reads'] and not data['writes']
        page.get_by_label('名字').fill('姓名草稿')
        button.get_by_text('Wi-Fi 设置').click()
        expect(page.locator('#scanStatus')).to_contain_text('已找到')
        button.get_by_text('找不到网络？手动输入').click()
        page.get_by_label('网络名称').fill('未提交的网络')
        button.get_by_text('返回个人资料').click()
        expect(page.get_by_label('名字')).to_have_value('姓名草稿')
        assert not data['writes']
        data['drop'] = '/api/profile'
        button.get_by_text('保存并完成').click()
        expect(page.locator('#saveStatus')).to_contain_text('设备热点')
        expect(page.locator('#save')).to_be_enabled()
        assert '/api/finish' not in data['writes']
        data['drop'] = '/api/finish'
        button.get_by_text('保存并完成').click()
        expect(page.locator('#saveStatus')).to_contain_text('未收到完成确认')
        expect(page.locator('#title3')).to_be_hidden()
        expect(page.get_by_label('名字')).to_have_value('姓名草稿')
        data['drop'] = None
        button.get_by_text('保存并完成').click()
        expect(page.locator('#doneName')).to_have_text('姓名草稿')
        assert '/api/connect' not in data['writes']
        print('320px saved network: offline load/retry, direct profile, cancel network edit, retained draft, lost save/finish replies, retry: PASS')


def first_connection(browser):
    with portal(browser) as (page, data):
        expect(page.locator('#title1')).to_be_visible()
        expect(page.locator('#keepSaved')).to_be_hidden()
        page.get_by_label('网络', exact=True).select_option(SSID)
        page.locator('#password').fill('fixture-password')
        # A dropped connect POST leaves the device idle. A positive idle read can unlock Retry.
        data['drop'] = '/api/connect'
        page.locator('#connect').click()
        expect(page.locator('#networkStatus')).to_contain_text('设备尚未开始连接')
        data.update(drop=None, state='failed')
        page.locator('#connect').click()
        expect(page.locator('#networkStatus')).to_contain_text('检查密码')
        expect(page.locator('#password')).to_have_value('fixture-password')
        data['state'] = 'connected'
        page.locator('#connect').click()
        expect(page.locator('#connectionSummary')).to_have_text('已连接 ' + SSID)
        page.get_by_label('签名').fill('待保存')
        page.locator('#back').click()
        expect(page.locator('#networkStatus')).to_have_text('已连接 ' + SSID)
        expect(page.locator('#password')).to_have_value('')
        writes = list(data['writes'])
        page.get_by_role('button', name='返回个人资料').click()
        expect(page.get_by_label('签名')).to_have_value('待保存')
        assert data['writes'] == writes
        page.locator('#save').click()
        expect(page.locator('#title3')).to_be_visible()
        assert data['writes'][len(writes):] == ['/api/profile', '/api/finish']
        print('375px first setup: idle after lost request, rejected connection/retry, verified Wi-Fi, return to draft without reconnect, finish: PASS')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--channel', help='Use an existing Chromium channel such as chrome or msedge')
    args = parser.parse_args()
    with sync_playwright() as pw:
        with pw.chromium.launch(channel=args.channel, headless=True, args=['--disable-background-networking',
                '--no-proxy-server', '--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1']) as browser:
            daily_edit(browser)
            first_connection(browser)
