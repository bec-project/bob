"""Keep the packaged OpenCode release aligned with the runtime's tested security policy."""

import re
import unittest
from pathlib import Path


class SandboxPackageTest(unittest.TestCase):
    def test_packaged_opencode_matches_the_policy_version(self):
        root = Path(__file__).resolve().parents[1]
        runtime = (root / "launcher" / "sandbox" / "sandbox_tools.go").read_text()
        supported = re.search(r'^const pinnedOpenCodeVersion = "([0-9.]+)"$', runtime, re.MULTILINE)
        self.assertIsNotNone(supported, "runtime must pin its tested OpenCode policy")
        for script in ("build_qt_rpm.sh", "build_qt_macos.sh"):
            with self.subTest(script):
                build = (root / "ci" / script).read_text()
                packaged = re.search(r"^opencode_version=([0-9.]+)$", build, re.MULTILINE)
                self.assertIsNotNone(packaged, f"{script} must pin OpenCode")
                self.assertEqual(packaged.group(1), supported.group(1))


if __name__ == "__main__":
    unittest.main()
