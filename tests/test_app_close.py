"""A slow hidden window must not prevent the budget check from saving results."""
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parent / 'use'))
import input_smoke as base


class AppCloseTest(unittest.TestCase):
    def test_slow_window_closes_without_sending_synchronous_messages(self):
        app = base.App.__new__(base.App)
        app.proc = Mock()
        app.proc.poll.return_value = None
        app.proc.wait.side_effect = [subprocess.TimeoutExpired('test app', 3), 0]
        app.our_tid, app.tid, app.hwnd = 1, 2, 3
        app.keys = Mock(side_effect=AssertionError('synchronous key cleanup'))
        app.msg = Mock(side_effect=AssertionError('synchronous window message'))
        with patch.object(base, 'U') as user:
            app.close(asynchronous=True)
        app.keys.assert_not_called()
        app.msg.assert_not_called()
        self.assertEqual([call.args for call in user.method_calls], [(1, 2, False), (3, 0x10, 0, 0)])
        app.proc.kill.assert_called_once_with()
        self.assertEqual(app.proc.wait.call_count, 2)


if __name__ == '__main__':
    unittest.main()
