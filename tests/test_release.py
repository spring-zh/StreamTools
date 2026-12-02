"""Offline release safety tests: no real tags, builds, uploads or releases."""
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("github_release", ROOT / "scripts/github_release.py")
release = importlib.util.module_from_spec(spec)
spec.loader.exec_module(release)
TAG = "v1.2.3"
COMMIT = "a" * 40


class ReleaseTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.artifacts = self.root / "artifacts"
        self.output = self.root / "output"

    def packages(self):
        for platform in ("windows-x64", "macOS-arm64", "macOS-x86_64"):
            folder = self.artifacts / f"BitScope-{platform}-42"
            folder.mkdir(parents=True)
            name = "BitScope-windows-x64.zip" if platform == "windows-x64" else "BitScope.zip"
            with zipfile.ZipFile(folder / name, "w") as archive:
                info = zipfile.ZipInfo("BitScope.app/Contents/MacOS/BitScope")
                info.external_attr = 0o100755 << 16
                archive.writestr(info, b"synthetic binary")
            for sidecar in ("build-manifest.json", "smoke-tests.json", "dependencies.json",
                            "homebrew-versions.txt", "使用说明.txt"):
                (folder / sidecar).write_text("{}", encoding="utf-8")
        return release.prepare(TAG, "42", self.artifacts, self.output)

    def test_valid_versions(self):
        for tag in ("v0.0.0", "v1.2.3", "v20.0.100"):
            self.assertFalse(release.validate_tag(tag))
        for tag in ("v1.2.3-rc.1", "v1.2.3-beta.2", "v1.2.3-alpha.0"):
            self.assertTrue(release.validate_tag(tag))

    def test_invalid_tags(self):
        for tag in ("1.2.3", "v1", "v01.2.3", "v1.2.3+foo", "v1.2.3-rc",
                    "v1.2.3\n", "v1.2.3/evil", "v1.2.3;echo bad"):
            with self.subTest(tag=tag), self.assertRaises(ValueError):
                release.validate_tag(tag)

    def test_all_platforms_versioned_and_bytes_preserved(self):
        assets = self.packages()
        self.assertEqual(len(assets), 15)  # Three ZIPs, eleven sidecars, checksums.
        for platform in ("macOS-arm64", "macOS-x86_64"):
            source = self.artifacts / f"BitScope-{platform}-42/BitScope.zip"
            target = self.output / f"BitScope-{TAG}-{platform}.zip"
            self.assertEqual(source.read_bytes(), target.read_bytes())
            with zipfile.ZipFile(target) as archive:
                self.assertEqual(archive.infolist()[0].external_attr >> 16, 0o100755)
        checksums = (self.output / "SHA256SUMS.txt").read_text(encoding="utf-8").splitlines()
        self.assertEqual(len(checksums), 14)
        for line in checksums:
            digest, name = line.split("  ", 1)
            self.assertEqual(digest, hashlib.sha256((self.output / name).read_bytes()).hexdigest())

    def test_missing_platform_stops_before_output(self):
        with self.assertRaisesRegex(ValueError, "artifact"):
            release.prepare(TAG, "42", self.artifacts, self.output)
        self.assertFalse(self.output.exists())

    def test_missing_sidecar_stops_before_output(self):
        self.packages()
        (self.artifacts / "BitScope-macOS-arm64-42/smoke-tests.json").unlink()
        with self.assertRaisesRegex(ValueError, "smoke-tests"):
            release.prepare(TAG, "42", self.artifacts, self.root / "another-output")

    def test_invalid_zip_rejected(self):
        self.packages()
        (self.artifacts / "BitScope-macOS-arm64-42/BitScope.zip").write_bytes(b"not zip")
        with self.assertRaisesRegex(ValueError, "Invalid package ZIP"):
            release.prepare(TAG, "42", self.artifacts, self.root / "another-output")

    def test_output_not_overwritten(self):
        self.packages()
        with self.assertRaisesRegex(ValueError, "refusing to overwrite"):
            release.prepare(TAG, "42", self.artifacts, self.output)

    def test_draft_uploaded_before_published(self):
        self.packages()
        with patch.object(release, "gh", return_value="") as gh:
            release.publish(TAG, "owner/repo", COMMIT, self.output)
        calls = [call.args for call in gh.call_args_list]
        self.assertEqual([call[:2] for call in calls], [
            ("api", "--paginate"), ("release", "create"), ("release", "upload"),
            ("release", "edit"), ("release", "view")])
        self.assertIn("--draft", calls[1])
        self.assertIn("--verify-tag", calls[1])
        self.assertIn("--prerelease=false", calls[1])
        self.assertIn("--draft=false", calls[3])

    def test_prerelease_flag(self):
        self.packages()
        for path in self.output.iterdir():
            if TAG in path.name:
                path.rename(path.with_name(path.name.replace(TAG, TAG + "-rc.1")))
        with patch.object(release, "gh", return_value="") as gh:
            release.publish(TAG + "-rc.1", "owner/repo", COMMIT, self.output)
        self.assertIn("--prerelease=true", gh.call_args_list[1].args)
        self.assertIn("--prerelease=true", gh.call_args_list[3].args)

    def test_own_draft_retry_allowed(self):
        self.packages()
        existing = json.dumps({"draft": True, "body": f"<!-- bitscope-release:{TAG}:{COMMIT} -->"})
        with patch.object(release, "gh", side_effect=[existing, "", "", ""]) as gh:
            release.publish(TAG, "owner/repo", COMMIT, self.output)
        self.assertEqual(gh.call_args_list[1].args[:2], ("release", "upload"))

    def test_published_release_or_unrelated_draft_never_overwritten(self):
        self.packages()
        for existing in ({"draft": False}, {"draft": True, "body": "user draft"}):
            with patch.object(release, "gh", return_value=json.dumps(existing)) as gh:
                with self.assertRaisesRegex(ValueError, "refusing to overwrite"):
                    release.publish(TAG, "owner/repo", COMMIT, self.output)
                self.assertEqual(gh.call_count, 1)

    def test_upload_failure_never_publishes(self):
        self.packages()
        error = subprocess.CalledProcessError(1, ["gh"], stderr="upload failure")
        with patch.object(release, "gh", side_effect=["", "", error]) as gh:
            with self.assertRaises(subprocess.CalledProcessError):
                release.publish(TAG, "owner/repo", COMMIT, self.output)
        self.assertEqual(gh.call_count, 3)

    def test_api_failure_does_not_create_release(self):
        self.packages()
        with patch.object(release, "gh", side_effect=subprocess.CalledProcessError(1, ["gh"])) as gh:
            with self.assertRaises(subprocess.CalledProcessError):
                release.publish(TAG, "owner/repo", COMMIT, self.output)
        self.assertEqual(gh.call_count, 1)

    def test_incomplete_publish_has_no_network_side_effects(self):
        self.packages()
        (self.output / f"BitScope-{TAG}-windows-x64.zip").unlink()
        with patch.object(release, "gh") as gh:
            with self.assertRaises(ValueError):
                release.publish(TAG, "owner/repo", COMMIT, self.output)
        gh.assert_not_called()

    def test_only_release_workflow_listens_for_tags(self):
        workflows = ROOT / ".github/workflows"
        source = (workflows / "release.yml").read_text()
        self.assertIn("tags: ['v*']", source)
        self.assertNotIn("branches:", source)
        self.assertNotIn("workflow_dispatch:", source)
        self.assertIn("needs: [windows, macos]", source)
        self.assertIn("architecture: both", source)
        self.assertIn("merge-multiple: false", source)
        self.assertEqual(source.count("contents: write"), 1)
        self.assertNotIn("if: always()", source)
        for name in ("macos-build.yml", "windows-build.yml"):
            source = (workflows / name).read_text()
            self.assertIn("workflow_call:", source)
            self.assertIn("workflow_dispatch:", source)
            self.assertNotIn("push:", source)
            self.assertNotIn("contents: write", source)


if __name__ == "__main__":
    unittest.main()
