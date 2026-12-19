import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location('generate_version', Path(__file__).parents[1] / 'generate-version.py')
version = importlib.util.module_from_spec(spec)
spec.loader.exec_module(version)


class VersionTest(unittest.TestCase):
    def generate(self, initial='1.2.3\n', tag='', git_tag='', git_status=128):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'appversion'
            path.write_text(initial)
            env = {'GITHUB_REF_TYPE': 'tag', 'GITHUB_REF_NAME': tag} if tag else {}
            result = subprocess.CompletedProcess([], git_status, git_tag, '')
            with patch.object(version, 'VERSION_FILE', path), patch.dict(version.os.environ, env, clear=True), \
                    patch.object(version.subprocess, 'run', return_value=result):
                version.main()
            return path.read_text()

    def test_no_tags_preserves_version(self):
        self.assertEqual(self.generate(), '1.2.3\n')

    def test_nearest_tag(self):
        self.assertEqual(self.generate(git_tag='v2.4.6\n', git_status=0), '2.4.6\n')

    def test_release_tag_takes_precedence(self):
        self.assertEqual(self.generate(tag='v3.2.1', git_tag='v2.4.6', git_status=0), '3.2.1\n')

    def test_prerelease_has_numeric_cmake_version(self):
        self.assertEqual(self.generate(tag='v3.2.1-rc.1'), '3.2.1\n')

    def test_invalid_release_tag_fails_without_writing(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'appversion'
            path.write_text('1.2.3\n')
            with patch.object(version, 'VERSION_FILE', path), \
                    patch.dict(version.os.environ, {'GITHUB_REF_TYPE': 'tag', 'GITHUB_REF_NAME': 'vbroken'}, clear=True):
                with self.assertRaises(SystemExit):
                    version.main()
            self.assertEqual(path.read_text(), '1.2.3\n')

    def test_empty_fallback_rejected(self):
        with self.assertRaises(SystemExit):
            self.generate(initial='')


if __name__ == '__main__':
    unittest.main()
