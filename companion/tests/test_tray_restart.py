"""Tray restart: relaunch must reuse the running interpreter, script and CLI args."""
import inspect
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


class SingleInstanceTests(unittest.TestCase):
    def test_waits_briefly_before_deciding_the_old_instance_is_alive(self):
        # 旧实例刚启动时窗口还没建出来,立刻 FindWindowW 会得到 0 并误判成“没在运行”。
        src = inspect.getsource(studio_app._acquire_windows_single_instance)
        self.assertIn("FindWindowW", src)
        self.assertIn("for _ in range(", src)
        self.assertIn("time.sleep(", src)

    def test_a_windowless_ghost_instance_does_not_block_startup(self):
        # 重启后残留的幽灵进程(单线程、无窗口)仍然占着命名互斥体。以前这里直接
        # return None,新实例静默退出 —— 用户点图标完全没反应,看起来像“伴侣打不开”。
        # 找不到窗口时必须放行,让新实例自己起服务。
        src = inspect.getsource(studio_app._acquire_windows_single_instance)
        tail = src[src.index("for _ in range("):]
        self.assertIn("return True", tail)


if __name__ == "__main__":
    unittest.main()
