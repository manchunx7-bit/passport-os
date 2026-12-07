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

from playwright.sync_api import expect, sync_playwright

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from studio_app import StudioBackend, create_http_server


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
    mic = {"active": False, "manual_active": False}
    manual_calls = []

    def manual(active):
        manual_calls.append(active)
        mic.update(active=active, manual_active=active)
        return {"ok": True}

    backend = SimpleNamespace(
        device=dev,
        state_payload=lambda: {"device": deepcopy(dev.state), "voice": dict(voice), "auto_mic": dict(mic)},
        set_manual_bg_mic=manual,
        telemetry=SimpleNamespace(history=lambda **_: {}),
        voice=SimpleNamespace(snapshot=lambda: {}),
    )
    backend._volume_lock = threading.Lock()
    backend._audible_volume = {}
    backend.set_speaker = StudioBackend.set_speaker.__get__(backend)
    server = create_http_server(backend, window_ctrl={"is_visible": lambda: False})
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        with sync_playwright() as pw:
            browser = pw.chromium.launch(channel=channel, headless=True)
            page = browser.new_page(
                viewport={"width": 1152, "height": 800}, timezone_id="UTC"
            )
            page.set_default_timeout(5000)
            errors = []
            page.on("pageerror", lambda error: errors.append(str(error)))
            origin = f"http://127.0.0.1:{server.server_port}"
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

            expect(el("volumeVal")).to_have_text("23%")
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
            dev.state["online"] = False
            tab("voice")
            expect(el("bgMicTestBtn")).to_be_disabled()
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
            assert not errors, errors
            browser.close()
    finally:
        dev.hold.set()
        server.shutdown()
        server.server_close()
        thread.join()


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--channel")
    ap.add_argument("--screenshots", type=Path)
    args = ap.parse_args()
    run(args.channel, args.screenshots)
