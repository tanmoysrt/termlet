"""Unit tests for the target/console serial protocol bridge."""

from __future__ import annotations

import importlib.machinery
import importlib.util
import os
import tempfile
import unittest
from pathlib import Path

CONSOLE_SCRIPT = Path(__file__).with_name("console")


def load_console_module():
    loader = importlib.machinery.SourceFileLoader("termlet_console", str(CONSOLE_SCRIPT))
    spec = importlib.util.spec_from_loader(loader.name, loader)
    module = importlib.util.module_from_spec(spec)
    loader.exec_module(module)
    return module


console = load_console_module()


class ControlFramingTests(unittest.TestCase):
    def test_extracts_multiple_frames_and_preserves_terminal_bytes(self) -> None:
        raw = b"hello\x1b_termlet;resize;40;120\x1b\\ world\x1b_termlet;ping\x1b\\!"
        clean, frames, held = console.extract_control_frames(raw)

        self.assertEqual(clean, b"hello world!")
        self.assertEqual(frames, [(b"resize", [b"40", b"120"]), (b"ping", [])])
        self.assertEqual(held, b"")

    def test_holds_partial_marker_and_completes_on_next_chunk(self) -> None:
        clean1, frames1, held1 = console.extract_control_frames(b"abc\x1b_term")
        self.assertEqual(clean1, b"abc")
        self.assertEqual(frames1, [])
        self.assertEqual(held1, b"\x1b_term")

        clean2, frames2, held2 = console.extract_control_frames(held1 + b"let;sysrq;reboot\x1b\\xyz")
        self.assertEqual(clean2, b"xyz")
        self.assertEqual(frames2, [(b"sysrq", [b"reboot"])])
        self.assertEqual(held2, b"")

    def test_ignores_lone_escape_when_followed_by_normal_ansi_sequence(self) -> None:
        raw = b"\x1b[32mgreen\x1b[0m"
        clean, frames, held = console.extract_control_frames(raw)

        self.assertEqual(clean, raw)
        self.assertEqual(frames, [])
        self.assertEqual(held, b"")


class HostIntrospectionTests(unittest.TestCase):
    def test_sanitize_hostname_strips_domain_and_invalid_chars(self) -> None:
        self.assertEqual(console.sanitize_hostname("My_Server-01.home.arpa"), b"myserver-01")
        self.assertEqual(console.sanitize_hostname("a-very-long-hostname-exceeding-limit"), b"a-very-long-host")
        self.assertEqual(console.sanitize_hostname("..."), b"target")

    def test_list_network_cards_filters_virtual_and_caps_at_four(self) -> None:
        with tempfile.TemporaryDirectory() as sys_net:
            def add_iface(name: str, mac: str, physical: bool = True, wireless: bool = False) -> None:
                iface_dir = Path(sys_net) / name
                iface_dir.mkdir()
                (iface_dir / "address").write_text(mac + "\n")
                if physical:
                    (iface_dir / "device").mkdir()
                if wireless:
                    (iface_dir / "wireless").mkdir()

            add_iface("docker0", "02:42:ac:11:00:01", physical=False)
            add_iface("eth0", "AA:BB:CC:DD:EE:01", physical=True, wireless=False)
            add_iface("wlan0", "aa:bb:cc:dd:ee:02", physical=True, wireless=True)
            add_iface("eth1", "aa:bb:cc:dd:ee:03")
            add_iface("eth2", "aa:bb:cc:dd:ee:04")
            add_iface("eth3", "aa:bb:cc:dd:ee:05")

            result = console.list_network_cards(sys_net)
            self.assertEqual(
                result,
                b"wired-aabbccddee01,wired-aabbccddee03,wired-aabbccddee04,wired-aabbccddee05",
            )


if __name__ == "__main__":
    unittest.main()
