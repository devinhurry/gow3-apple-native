# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


@unittest.skipUnless(sys.platform == "darwin", "Darwin dispatch queues")
class AudioQueueTests(unittest.TestCase):
    def test_mac_start_timeout_and_ios_lifecycle(self):
        tests = Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory() as tmp:
            for name, flags in (("mac_audio_queue", ["-DG3_TEST_MAC_AUDIO"]),
                                ("ios_audio_queue_silent", [])):
                with self.subTest(name=name):
                    binary = Path(tmp) / name
                    subprocess.run([
                        "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=address,undefined", *flags,
                        "-I", tests / "fixtures/ios_audio_queue",
                        tests / (name + ".c"), "-o", binary,
                    ], check=True)
                    subprocess.run([binary], check=True, timeout=10)
