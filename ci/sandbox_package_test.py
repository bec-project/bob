"""Keep the releases that the desktop app bundles at those bob's sandbox was tested with."""

import json
import re
import unittest
from pathlib import Path


class SandboxPackageTest(unittest.TestCase):
    root = Path(__file__).resolve().parents[1]

    def pinned(self, constant):
        """The release that the launcher's source names in constant."""
        runtime = (self.root / "launcher" / "sandbox" / "sandbox_tools.go").read_text()
        release = re.search(rf'^\s*{constant}\s*= "([0-9.]+)"$', runtime, re.MULTILINE)
        self.assertIsNotNone(release, f"sandbox_tools.go must name a release in {constant}")
        return release.group(1)

    def test_packaged_opencode_matches_the_policy_version(self):
        supported = self.pinned("pinnedOpenCodeVersion")
        for script in ("build_qt_rpm.sh", "build_qt_macos.sh"):
            with self.subTest(script):
                build = (self.root / "ci" / script).read_text()
                packaged = re.search(r"^opencode_version=([0-9.]+)$", build, re.MULTILINE)
                self.assertIsNotNone(packaged, f"{script} must pin OpenCode")
                self.assertEqual(packaged.group(1), supported)

    def test_packaged_sandbox_runtime_is_the_accepted_one(self):
        packaging = self.root / "gui" / "qt" / "packaging" / "sandbox-runtime"
        lock = json.loads((packaging / "package-lock.json").read_text())
        packaged = lock["packages"]["node_modules/@anthropic-ai/sandbox-runtime"]["version"]
        self.assertEqual(packaged, self.pinned("pinnedSRTVersion"))


if __name__ == "__main__":
    unittest.main()
