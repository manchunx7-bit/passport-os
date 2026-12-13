"""Tray restart: relaunch must reuse the running interpreter, script and CLI args."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import studio_app


class RelaunchCommandTests(unittest.TestCase):
    def test_uses_the_running_interpreter_and_script(self):
        cmd = studio_app.relaunch_command()
        self.assertEqual(cmd[0], sys.executable)
        self.assertEqual(Path(cmd[1]).name, "studio_app.py")

    def test_keeps_extra_arguments(self):
        original = sys.argv
        try:
            sys.argv = ["studio_app.py", "--port", "8765"]
            cmd = studio_app.relaunch_command()
        finally:
            sys.argv = original
        self.assertEqual(cmd[-2:], ["--port", "8765"])

    def test_helper_waits_for_the_old_process_before_starting(self):
        # 直接 Popen 会和旧进程抢端口,新窗口一闪而过;helper 必须先等 PID 退出。
        self.assertIn("WaitForSingleObject", studio_app._RELAUNCH_HELPER)
        self.assertIn("sys.argv[1]", studio_app._RELAUNCH_HELPER)
        self.assertIn("0x00000008", studio_app._RELAUNCH_HELPER)

    def test_helper_kills_a_stuck_instance_before_relaunching(self):
        # 旧进程若迟迟不退出,新实例会撞上单实例互斥体、只把旧窗口调到前台就退出,
        # 表现成“点了重新启动但界面还是卡着的那个”。所以超时后必须强制结束旧进程。
        helper = studio_app._RELAUNCH_HELPER
        self.assertIn("TerminateProcess", helper)
        self.assertLess(helper.index("TerminateProcess"), helper.index("subprocess.Popen"))


if __name__ == "__main__":
    unittest.main()
