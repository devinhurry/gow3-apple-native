"""Check Screen.m's real batched-write loop against its previous semantics."""
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
IOS = ROOT / 'packaging/ios'


@unittest.skipUnless(sys.platform == 'darwin' and platform.machine() == 'arm64' and shutil.which('xcrun'),
                     'requires native Apple Silicon and Xcode')
class TransferRuns(unittest.TestCase):
    def test_production_loop_byte_ranges_and_failure_prefix(self):
        source = (IOS / 'Screen.m').read_text()
        transfer = source.index('- (BOOL)transfer:')
        marker = source.index('    const uint8_t *result=pixels.bytes;', transfer)
        begin_marker = '        /* G3_TILED_WRITEBACK_BEGIN */\n'
        start = source.index(begin_marker, marker) + len(begin_marker)
        end = source.index('        /* G3_TILED_WRITEBACK_END */\n', start)
        body = source[start:end]
        self.assertIn('runtime_memory_write_backing_runs', body)
        self.assertIn('wroteRuns:', body)
        self.assertNotIn('TARGET_OS_', body)
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            (tmp / 'RunBody.inc').write_text(body)
            common = ['-arch', 'arm64', '-mmacosx-version-min=26.0', '-O1', '-g',
                      '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-omit-frame-pointer']
            def run(*args):
                result = subprocess.run(args, cwd=ROOT, text=True, capture_output=True, timeout=120)
                if result.returncode:
                    raise AssertionError(result.stdout + result.stderr)
                return result
            run('xcrun', '--sdk', 'macosx', 'clang++', '-std=c++17', '-fobjc-arc', *common,
                '-I', str(IOS), '-c', str(IOS / 'TileLayout.mm'), '-o', str(tmp / 'tile.o'))
            run('xcrun', '--sdk', 'macosx', 'clang', '-fobjc-arc', *common, '-I', str(IOS), '-I', str(tmp),
                '-c', str(ROOT / 'tests/mac_transfer_runs.m'), '-o', str(tmp / 'runs.o'))
            run('xcrun', '--sdk', 'macosx', 'clang++', '-arch', 'arm64', '-mmacosx-version-min=26.0',
                '-fsanitize=address,undefined', str(tmp / 'tile.o'), str(tmp / 'runs.o'),
                '-framework', 'Foundation', '-o', str(tmp / 'runs'))
            output = run(str(tmp / 'runs')).stdout
            self.assertIn('Screen transfer batches match original bytes, ranges and failure prefix', output)


if __name__ == '__main__':
    unittest.main()
