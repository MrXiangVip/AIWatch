"""Development input validation and lossless bounded pagination regression."""
from pathlib import Path
import json
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'backend'))
import server


class PanelTests(unittest.TestCase):
    def setUp(self):
        with server.INPUT_LOCK:
            server.INPUT_EVENTS.clear()
            server.INPUT_NEXT_ID = 1

    def test_mqchat_commands_and_invalid_payloads(self):
        for command in ('contacts', 'peer0', 'chat', 'replies', 'reply3', 'code:123456789ABCD', 'next', 'scroll_up', 'scroll_down'):
            event = server.normalize_input_event({'action': 'app_command', 'app': 'mqchat', 'command': command})
            self.assertEqual((event['app_id'], event['command']), (5, command))
        for extra in ({'app': 'weather'}, {'phase': 'long'}, {'command': 'reply8'},
                      {'command': 'code:' + 'A' * 14}, {'command': 'code:<script>'}, {'command': None}):
            with self.assertRaises(ValueError):
                server.normalize_input_event({'action': 'app_command', 'app': 'mqchat', 'command': 'chat', **extra})

    def test_backlog_is_paginated_without_skipping_inputs(self):
        for _ in range(25):
            server.append_input_event({'action': 'home'})
        cursor, received = 0, []
        while cursor < 25:
            batch = server.poll_input_events(cursor)
            self.assertLessEqual(len(batch['events']), 8)
            received.extend(e['id'] for e in batch['events'])
            cursor = batch['latest_id']
        self.assertEqual(received, list(range(1, 26)))
        self.assertEqual(server.poll_input_events(-1)['events'], [])
        self.assertEqual(server.poll_input_events(25)['events'], [])

    def test_free_text_is_preserved_and_bounded_in_utf8_bytes(self):
        text = '\u4e2d\u6587 English 123 "quoted" \\ \U0001f44b\nsecond line'
        for command in ('compose', 'send_message', 'cancel_message', 'draft:', 'draft:' + text,
                        'draft:' + '\u4e2d' * 170 + 'ab', 'draft:' + '\U0001f44b' * 128):
            event = server.normalize_input_event({'action': 'app_command', 'app': 'mqchat', 'command': command})
            self.assertEqual(event['command'], command)
        for text in ('a' * 513, '\u4e2d' * 171, '\U0001f44b' * 129, 'before\0after', '\x01', '\ud800'):
            with self.assertRaises(ValueError):
                server.normalize_input_event({'action': 'app_command', 'app': 'mqchat', 'command': 'draft:' + text})

    def test_large_drafts_fit_poll_buffer_without_skipping_events(self):
        for _ in range(20):
            server.append_input_event({'action': 'app_command', 'app': 'mqchat', 'command': 'draft:' + '\n' * 512})
        cursor, received = 0, []
        while cursor < 20:
            batch = server.poll_input_events(cursor)
            self.assertTrue(batch['events'])
            body = json.dumps({'ok': True, 'data': batch}, ensure_ascii=False, separators=(',', ':')).encode('utf-8')
            self.assertLessEqual(len(body), 4096)
            received.extend(event['id'] for event in batch['events'])
            cursor = batch['latest_id']
        self.assertEqual(received, list(range(1, 21)))


if __name__ == '__main__':
    unittest.main(verbosity=2)
