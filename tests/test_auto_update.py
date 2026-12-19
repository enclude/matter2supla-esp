# SPDX-License-Identifier: GPL-2.0-or-later
"""Test crona webflashera bez sieci i Dockera. Uruchom python3 tests/test_auto_update.py."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class AutoUpdateTest(unittest.TestCase):
    def test_retry(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            shutil.copy(Path(__file__).resolve().parents[1] / "webflasher/auto-update.sh", root)
            env = dict(os.environ, PATH=tmp + os.pathsep + os.environ["PATH"])

            def stub(name, script):
                path = root / name
                path.write_text("#!/bin/bash\nset -eu\n" + script)
                path.chmod(0o755)

            stub("curl", 'while [ "$1" != -o ]; do shift; done; cp latest "$2"')
            stub("fetch-release.sh", """
                mkdir -p gateway-firmware
                cp latest gateway-firmware/version.json
                [ ! -f interrupt ]
            """)
            stub("docker", 'echo build >> attempts; [ ! -f fail ]')

            def run():
                return subprocess.run(["bash", "auto-update.sh"], cwd=root, env=env,
                                      capture_output=True, text=True)

            (root / "latest").write_text('{"version":"1.2.3"}')
            (root / "fail").touch()
            self.assertNotEqual(run().returncode, 0)
            (root / "fail").unlink()
            self.assertEqual(run().returncode, 0)
            self.assertEqual(run().stdout, "")
            self.assertEqual((root / "attempts").read_text().splitlines(), ["build"] * 2)

            # Ręczna zmiana wersji i przerwanie pobierania po zapisie version.json.
            (root / "gateway-firmware/version.json").write_text('{"version":"1.2.2"}')
            (root / "interrupt").touch()
            self.assertNotEqual(run().returncode, 0)
            (root / "interrupt").unlink()
            self.assertEqual(run().returncode, 0)
            self.assertEqual((root / "attempts").read_text().splitlines(), ["build"] * 3)


if __name__ == "__main__":
    unittest.main()
