import contextlib
import io
import shutil
import subprocess
import sys
import tempfile
import unittest
import urllib.error
from pathlib import Path, PurePosixPath, PureWindowsPath
from unittest import mock

import update_packages

FIXTURES = Path(__file__).resolve().parent / "fixtures"
SCRIPT = Path(__file__).resolve().parents[2] / "scripts" / "update_packages.py"

DARWIN_DIGEST = "566e947fedade7e847d4e58d8fa1ba2119c9fda8767ebbeedd0c548fb0dc218b"
LINUX_DIGEST = "950cd0185c903fc5553c5f16ccce47326de7591698385106c4d3da7926efde0a"
WINDOWS_DIGEST = "966f41356235b20a0c3c2359eb45396b335d6b1cea9ecb9acf4f767ce5822796"
SUMS_LINES = {
    "brace-0.2.0-Darwin-arm64.tar.gz": f"{DARWIN_DIGEST}  brace-0.2.0-Darwin-arm64.tar.gz\n",
    "brace-0.2.0-Darwin-arm64.zip": (
        "4312e759c507bfffd04d694d424e97dc8ea580ce9b956bef1d83706c972dfe4c"
        "  brace-0.2.0-Darwin-arm64.zip\n"
    ),
    "brace-0.2.0-Linux-x86_64.tar.gz": f"{LINUX_DIGEST}  brace-0.2.0-Linux-x86_64.tar.gz\n",
    "brace-0.2.0-Linux-x86_64.zip": (
        "3154c23d7cfc2a6ec9582c37b1465d21530e03f97470b26a366d79849da6402d"
        "  brace-0.2.0-Linux-x86_64.zip\n"
    ),
    "brace-0.2.0-Windows-AMD64.zip": f"{WINDOWS_DIGEST}  brace-0.2.0-Windows-AMD64.zip\n",
}
SUMS_0_2_0 = "".join(SUMS_LINES.values())
DIGESTS_0_2_0 = {
    "brace-0.2.0-Darwin-arm64.tar.gz": DARWIN_DIGEST,
    "brace-0.2.0-Linux-x86_64.tar.gz": LINUX_DIGEST,
    "brace-0.2.0-Windows-AMD64.zip": WINDOWS_DIGEST,
}

FORMULA_0_2_0 = """\
class Brace < Formula
  desc "Cargo-style command-line front end for CMake projects"
  homepage "https://github.com/KrzysztofDomanski/brace"
  url "https://github.com/KrzysztofDomanski/brace/releases/download/v0.2.0/brace-0.2.0-Darwin-arm64.tar.gz"
  sha256 "566e947fedade7e847d4e58d8fa1ba2119c9fda8767ebbeedd0c548fb0dc218b"
  license "MIT"

  # brace has one build per OS. `depends_on arch:` stops any other CPU with
  # Homebrew's "architecture is required" message before anything is downloaded.
  on_macos do
    depends_on arch: :arm64
    # The release is built with macOS 13 as its minimum, so older Macs get
    # Homebrew's version message instead of a binary that will not start.
    depends_on macos: :ventura
  end

  on_linux do
    depends_on arch: :x86_64

    # brew style refuses `url` directly inside `on_linux`; one level deeper is allowed.
    on_intel do
      url "https://github.com/KrzysztofDomanski/brace/releases/download/v0.2.0/brace-0.2.0-Linux-x86_64.tar.gz"
      sha256 "950cd0185c903fc5553c5f16ccce47326de7591698385106c4d3da7926efde0a"
    end
  end

  def install
    bin.install "bin/brace"
    doc.install "share/doc/brace/README.md"
  end

  test do
    assert_equal "brace #{version}", shell_output("#{bin}/brace --version").strip
  end
end
"""

MANIFEST_0_2_0 = """\
{
  "version": "0.2.0",
  "description": "Cargo-style command-line front end for CMake projects",
  "homepage": "https://github.com/KrzysztofDomanski/brace",
  "license": "MIT",
  "architecture": {
    "64bit": {
      "url": "https://github.com/KrzysztofDomanski/brace/releases/download/v0.2.0/brace-0.2.0-Windows-AMD64.zip",
      "hash": "966f41356235b20a0c3c2359eb45396b335d6b1cea9ecb9acf4f767ce5822796",
      "extract_dir": "brace-0.2.0-Windows-AMD64"
    }
  },
  "bin": "bin\\\\brace.exe",
  "checkver": {
    "github": "https://github.com/KrzysztofDomanski/brace"
  },
  "autoupdate": {
    "architecture": {
      "64bit": {
        "url": "https://github.com/KrzysztofDomanski/brace/releases/download/v$version/brace-$version-Windows-AMD64.zip",
        "extract_dir": "brace-$version-Windows-AMD64"
      }
    },
    "hash": {
      "url": "$baseurl/SHA256SUMS",
      "regex": "$sha256\\\\s+$basename"
    }
  }
}
"""


def fixture_text(name):
    return (FIXTURES / name).read_bytes().decode("utf-8")


FORMULA_0_0_1 = fixture_text("brace.rb")
MANIFEST_0_0_1 = fixture_text("brace.json")


def changed_line_numbers(before, after):
    pairs = zip(before.splitlines(keepends=True), after.splitlines(keepends=True))
    return [number for number, (old, new) in enumerate(pairs, start=1) if old != new]


def rewrite_formula(text, digests=DIGESTS_0_2_0):
    return update_packages.rewrite_formula(text, "0.2.0", digests)


def rewrite_manifest(text, digests=DIGESTS_0_2_0):
    return update_packages.rewrite_manifest(text, "0.2.0", digests)


class FixtureTest(unittest.TestCase):
    def test_fixture_files_already_match_the_fixture_sums(self):
        sums = update_packages.release_assets.parse_sums(fixture_text("SHA256SUMS"))

        formula = update_packages.rewrite_formula(FORMULA_0_0_1, "0.0.1", sums)
        manifest = update_packages.rewrite_manifest(MANIFEST_0_0_1, "0.0.1", sums)

        self.assertEqual(formula, FORMULA_0_0_1)
        self.assertEqual(manifest, MANIFEST_0_0_1)


class RewriteFormulaTest(unittest.TestCase):
    def test_points_both_targets_at_the_new_release(self):
        formula = rewrite_formula(FORMULA_0_0_1)

        self.assertEqual(formula, FORMULA_0_2_0)

    def test_changes_only_the_url_and_sha256_lines(self):
        formula = rewrite_formula(FORMULA_0_0_1)

        self.assertEqual(len(formula.splitlines()), len(FORMULA_0_0_1.splitlines()))
        self.assertEqual(changed_line_numbers(FORMULA_0_0_1, formula), [4, 5, 22, 23])

    def test_keeps_windows_line_endings_on_untouched_lines(self):
        formula = rewrite_formula(FORMULA_0_0_1.replace("\n", "\r\n"))

        self.assertEqual(formula, FORMULA_0_2_0.replace("\n", "\r\n"))

    def test_rewrites_a_version_line_when_the_formula_has_one(self):
        license_line = '  license "MIT"\n'
        original = FORMULA_0_0_1.replace(license_line, '  version "0.0.1"\n' + license_line)

        formula = rewrite_formula(original)

        self.assertIn('  version "0.2.0"\n' + license_line, formula)
        self.assertNotIn("0.0.1", formula)

    def test_refuses_a_formula_without_a_url_line_for_a_target(self):
        lines = FORMULA_0_0_1.split("\n")
        original = "\n".join(line for line in lines if "Linux-x86_64" not in line)

        with self.assertRaisesRegex(
            update_packages.PackageError,
            "Formula/brace.rb: expected one Linux-x86_64 url line followed by a sha256 line",
        ):
            rewrite_formula(original)

    def test_refuses_a_url_line_whose_stanza_has_no_sha256(self):
        linux_sha256 = (
            '      sha256 "e5bae851711f7a9f973e01f0aa1460dc3d8b8f18eadc58e5686c1d8dc678b10f"\n'
        )
        original = FORMULA_0_0_1.replace(linux_sha256, "")

        with self.assertRaisesRegex(update_packages.PackageError, "one Linux-x86_64 url line"):
            rewrite_formula(original)

    def test_refuses_a_target_listed_twice(self):
        darwin_url = (
            '  url "https://github.com/KrzysztofDomanski/brace/releases/download/v0.0.1/'
            'brace-0.0.1-Darwin-arm64.tar.gz"\n'
        )
        original = FORMULA_0_0_1.replace(darwin_url, darwin_url + darwin_url)

        with self.assertRaisesRegex(update_packages.PackageError, "one Darwin-arm64 url line"):
            rewrite_formula(original)

    def test_refuses_sums_without_a_needed_archive(self):
        digests = {name: digest for name, digest in DIGESTS_0_2_0.items() if "Darwin" not in name}

        with self.assertRaisesRegex(
            update_packages.PackageError,
            "SHA256SUMS has no line for brace-0.2.0-Darwin-arm64.tar.gz",
        ):
            rewrite_formula(FORMULA_0_0_1, digests)

    def test_refuses_a_digest_that_is_not_sha256_hex(self):
        digests = dict(DIGESTS_0_2_0)
        digests["brace-0.2.0-Linux-x86_64.tar.gz"] = '0" do system "rm"'

        with self.assertRaisesRegex(
            update_packages.PackageError,
            "no valid SHA-256 digest for brace-0.2.0-Linux-x86_64.tar.gz",
        ):
            rewrite_formula(FORMULA_0_0_1, digests)


class RewriteManifestTest(unittest.TestCase):
    def test_points_the_windows_archive_at_the_new_release(self):
        manifest = rewrite_manifest(MANIFEST_0_0_1)

        self.assertEqual(manifest, MANIFEST_0_2_0)

    def test_changes_only_the_version_url_hash_and_extract_dir_lines(self):
        manifest = rewrite_manifest(MANIFEST_0_0_1)

        self.assertEqual(len(manifest.splitlines()), len(MANIFEST_0_0_1.splitlines()))
        self.assertEqual(changed_line_numbers(MANIFEST_0_0_1, manifest), [2, 8, 9, 10])

    def test_refuses_sums_without_the_windows_archive(self):
        digests = {name: digest for name, digest in DIGESTS_0_2_0.items() if "Windows" not in name}

        with self.assertRaisesRegex(
            update_packages.PackageError,
            "SHA256SUMS has no line for brace-0.2.0-Windows-AMD64.zip",
        ):
            rewrite_manifest(MANIFEST_0_0_1, digests)

    def test_refuses_a_manifest_with_two_concrete_urls(self):
        homepage = '"homepage": "https://github.com/KrzysztofDomanski/brace"'
        second_url = (
            '"url": "https://github.com/KrzysztofDomanski/brace/releases/download/v0.0.1/'
            'brace-0.0.1-Windows-AMD64.zip"'
        )
        original = MANIFEST_0_0_1.replace(homepage, f"{homepage},\n  {second_url}")

        with self.assertRaisesRegex(
            update_packages.PackageError,
            'expected one "url" field holding a release value, found 2',
        ):
            rewrite_manifest(original)

    def test_refuses_release_fields_outside_the_64bit_architecture(self):
        original = MANIFEST_0_0_1.replace(
            '"architecture": {\n    "64bit": {',
            '"architecture": {\n'
            '    "64bit": {"url": "https://example.com/b.zip", "hash": "sha512:0",'
            ' "extract_dir": "b"},\n'
            '    "32bit": {',
        )

        with self.assertRaisesRegex(update_packages.PackageError, "not where Scoop reads it"):
            rewrite_manifest(original)

    def test_refuses_a_manifest_without_a_64bit_architecture(self):
        original = MANIFEST_0_0_1.replace('"64bit": {\n      "url"', '"32bit": {\n      "url"')

        with self.assertRaisesRegex(
            update_packages.PackageError,
            "bucket/brace.json needs version and architecture.64bit url, hash and extract_dir",
        ):
            rewrite_manifest(original)

    def test_refuses_a_manifest_that_is_not_json(self):
        original = MANIFEST_0_0_1.replace('"license": "MIT",', '"license": "MIT"')

        with self.assertRaisesRegex(update_packages.PackageError, "brace.json is not valid JSON"):
            rewrite_manifest(original)


class UpdatePackagesTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.work = Path(temporary.name)
        self.tap = self.work / "homebrew-brace"
        self.bucket = self.work / "scoop-brace"
        self.formula = self.tap / "Formula" / "brace.rb"
        self.manifest = self.bucket / "bucket" / "brace.json"
        self.formula.parent.mkdir(parents=True)
        self.manifest.parent.mkdir(parents=True)
        shutil.copyfile(FIXTURES / "brace.rb", self.formula)
        shutil.copyfile(FIXTURES / "brace.json", self.manifest)
        self.sums = self.write_sums(SUMS_0_2_0)
        self.both = ("--tap", self.tap, "--bucket", self.bucket)

    def write_sums(self, text):
        path = self.work / "SHA256SUMS"
        path.write_bytes(text.encode("utf-8"))
        return path

    def update(self, *targets, version="0.2.0", sums=None):
        """Runs main with --sums and returns (exit code, stdout, stderr)."""
        argv = ["--version", version, *targets, "--sums", sums or self.sums]
        stdout = io.StringIO()
        stderr = io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            code = update_packages.main([str(arg) for arg in argv])
        return code, stdout.getvalue(), stderr.getvalue()

    def assert_formula_is(self, text):
        self.assertEqual(self.formula.read_bytes(), text.encode("utf-8"))

    def assert_manifest_is(self, text):
        self.assertEqual(self.manifest.read_bytes(), text.encode("utf-8"))

    def test_rewrites_the_formula_and_the_manifest(self):
        code, _, _ = self.update(*self.both)

        self.assertEqual(code, 0)
        self.assert_formula_is(FORMULA_0_2_0)
        self.assert_manifest_is(MANIFEST_0_2_0)

    def test_prints_the_changed_files_and_the_commands_to_review_and_push(self):
        code, stdout, _ = self.update(*self.both)

        self.assertEqual(code, 0)
        # Temporary folders hold no character that needs quoting.
        tap = self.tap.as_posix()
        bucket = self.bucket.as_posix()
        self.assertEqual(
            stdout,
            f"Updated Formula/brace.rb in {self.tap}\n"
            f"Updated bucket/brace.json in {self.bucket}\n"
            "Review and push:\n"
            f"  git -C {tap} diff\n"
            f'  git -C {tap} commit -am "brace 0.2.0"\n'
            f"  git -C {tap} push\n"
            f"  git -C {bucket} diff\n"
            f'  git -C {bucket} commit -am "brace 0.2.0"\n'
            f"  git -C {bucket} push\n",
        )

    def test_updates_only_the_tap_when_no_bucket_is_given(self):
        code, stdout, _ = self.update("--tap", self.tap)

        self.assertEqual(code, 0)
        self.assert_formula_is(FORMULA_0_2_0)
        self.assert_manifest_is(MANIFEST_0_0_1)
        self.assertNotIn("bucket", stdout)

    def test_updates_only_the_bucket_when_no_tap_is_given(self):
        code, stdout, _ = self.update("--bucket", self.bucket)

        self.assertEqual(code, 0)
        self.assert_manifest_is(MANIFEST_0_2_0)
        self.assert_formula_is(FORMULA_0_0_1)
        self.assertNotIn("Formula", stdout)

    def test_a_second_run_changes_nothing(self):
        self.update(*self.both)

        code, stdout, _ = self.update(*self.both)

        self.assertEqual(code, 0)
        self.assert_formula_is(FORMULA_0_2_0)
        self.assert_manifest_is(MANIFEST_0_2_0)
        self.assertEqual(
            stdout,
            "Formula/brace.rb is already at 0.2.0\nbucket/brace.json is already at 0.2.0\n",
        )

    def test_refuses_a_version_that_is_not_three_numbers(self):
        for version in ("v0.2.0", "0.2", "0.2.0-rc1", "0.2.0/../x"):
            with self.subTest(version=version):
                code, stdout, stderr = self.update(*self.both, version=version)

                self.assertEqual(code, 1)
                self.assertEqual(stderr, f"error: --version must look like 1.2.3, got {version}\n")
                self.assertEqual(stdout, "")
                self.assert_formula_is(FORMULA_0_0_1)
                self.assert_manifest_is(MANIFEST_0_0_1)

    def test_refuses_sums_without_a_needed_asset_and_writes_nothing(self):
        linux_line = SUMS_LINES["brace-0.2.0-Linux-x86_64.tar.gz"]
        sums = self.write_sums(SUMS_0_2_0.replace(linux_line, ""))

        code, _, stderr = self.update(*self.both, sums=sums)

        self.assertEqual(code, 1)
        self.assertEqual(
            stderr, "error: SHA256SUMS has no line for brace-0.2.0-Linux-x86_64.tar.gz\n"
        )
        self.assert_formula_is(FORMULA_0_0_1)
        self.assert_manifest_is(MANIFEST_0_0_1)

    def test_refuses_a_sums_file_in_another_format(self):
        sums = self.write_sums(SUMS_0_2_0.replace("  brace-0.2.0-Windows", " *brace-0.2.0-Windows"))

        code, _, stderr = self.update("--bucket", self.bucket, sums=sums)

        self.assertEqual(code, 1)
        self.assertEqual(stderr, "error: line 5 of SHA256SUMS is not `<sha256>  <file name>`\n")
        self.assert_manifest_is(MANIFEST_0_0_1)

    def test_refuses_a_sums_file_that_does_not_exist(self):
        missing = self.work / "missing" / "SHA256SUMS"

        code, _, stderr = self.update("--tap", self.tap, sums=missing)

        self.assertEqual(code, 1)
        self.assertTrue(stderr.startswith(f"error: could not read {missing}: "), stderr)
        self.assert_formula_is(FORMULA_0_0_1)

    def test_refuses_a_folder_given_as_the_sums_file(self):
        folder = self.work / "sums-folder"
        folder.mkdir()

        code, _, stderr = self.update("--tap", self.tap, sums=folder)

        self.assertEqual(code, 1)
        self.assertEqual(
            stderr, f"error: {folder} is a folder; --sums must name a SHA256SUMS file\n"
        )
        self.assert_formula_is(FORMULA_0_0_1)

    def test_names_a_formula_that_is_not_utf8_and_writes_nothing(self):
        latin1_formula = FORMULA_0_0_1.replace("front end", "front\xa0end").encode("latin-1")
        self.formula.write_bytes(latin1_formula)

        code, _, stderr = self.update(*self.both)

        self.assertEqual(code, 1)
        self.assertEqual(stderr, f"error: {self.formula} is not UTF-8 text\n")
        self.assertEqual(self.formula.read_bytes(), latin1_formula)
        self.assert_manifest_is(MANIFEST_0_0_1)

    def test_refuses_a_tap_without_the_formula(self):
        self.formula.unlink()

        code, _, stderr = self.update(*self.both)

        self.assertEqual(code, 1)
        self.assertEqual(
            stderr,
            f"error: {self.formula} not found; --tap must be a clone of homebrew-brace\n",
        )
        self.assert_manifest_is(MANIFEST_0_0_1)

    def test_refuses_a_bucket_without_the_manifest(self):
        self.manifest.unlink()

        code, _, stderr = self.update(*self.both)

        self.assertEqual(code, 1)
        self.assertEqual(
            stderr,
            f"error: {self.manifest} not found; --bucket must be a clone of scoop-brace\n",
        )
        self.assert_formula_is(FORMULA_0_0_1)

    def test_needs_a_tap_or_a_bucket(self):
        with contextlib.redirect_stderr(io.StringIO()) as stderr:
            with self.assertRaises(SystemExit) as raised:
                update_packages.main(["--version", "0.2.0", "--sums", str(self.sums)])

        self.assertEqual(raised.exception.code, 2)
        self.assertIn("give --tap, --bucket or both", stderr.getvalue())


class ShellPathTest(unittest.TestCase):
    def test_prints_a_plain_windows_path_with_forward_slashes_and_no_quotes(self):
        path = PureWindowsPath("C:\\dev\\homebrew-brace")

        self.assertEqual(update_packages.shell_path(path), "C:/dev/homebrew-brace")

    def test_single_quotes_a_path_that_a_shell_would_split_or_expand(self):
        cases = {
            "C:\\my clones\\tap": "'C:/my clones/tap'",
            "C:\\$HOME\\tap": "'C:/$HOME/tap'",
            "C:\\a`b\\tap": "'C:/a`b/tap'",
            'C:\\say "hi"\\tap': "'C:/say \"hi\"/tap'",
        }
        for raw, expected in cases.items():
            with self.subTest(raw=raw):
                self.assertEqual(update_packages.shell_path(PureWindowsPath(raw)), expected)

    def test_keeps_a_backslash_in_a_posix_file_name_literal(self):
        path = PurePosixPath("/srv/odd\\name/tap")

        self.assertEqual(update_packages.shell_path(path), "'/srv/odd\\name/tap'")

    def test_escapes_a_single_quote_the_posix_way(self):
        path = PurePosixPath("/home/o'brien/tap")

        self.assertEqual(update_packages.shell_path(path), "'/home/o'\\''brien/tap'")


class FakeResponse:
    """Stands in for the HTTP response urllib.request.urlopen returns."""

    def __init__(self, body, final_url):
        self.body = body
        self.final_url = final_url

    def __enter__(self):
        return self

    def __exit__(self, *exc_info):
        return False

    def geturl(self):
        return self.final_url

    def read(self, size):
        return self.body[:size]


class DownloadSumsTest(unittest.TestCase):
    URL = "https://github.com/KrzysztofDomanski/brace/releases/download/v0.2.0/SHA256SUMS"
    RELEASE_STORAGE = "https://release-assets.githubusercontent.com/SHA256SUMS"

    def test_downloads_the_sums_of_the_tagged_release(self):
        response = FakeResponse(SUMS_0_2_0.encode("utf-8"), self.RELEASE_STORAGE)
        with mock.patch("urllib.request.urlopen", return_value=response) as urlopen:
            sums = update_packages.load_sums("0.2.0", None)

        urlopen.assert_called_once_with(self.URL, timeout=30)
        self.assertEqual(sums["brace-0.2.0-Windows-AMD64.zip"], WINDOWS_DIGEST)
        self.assertEqual(len(sums), 5)

    def test_reports_a_release_that_does_not_exist(self):
        not_found = urllib.error.HTTPError(self.URL, 404, "Not Found", {}, None)
        with mock.patch("urllib.request.urlopen", side_effect=not_found):
            with self.assertRaises(update_packages.PackageError) as raised:
                update_packages.load_sums("0.2.0", None)

        self.assertEqual(
            str(raised.exception),
            f"could not download {self.URL}: HTTP Error 404: Not Found; "
            "check that v0.2.0 is released, or pass --sums",
        )

    def test_reports_a_network_failure(self):
        failure = urllib.error.URLError("no route to host")
        with mock.patch("urllib.request.urlopen", side_effect=failure):
            with self.assertRaises(update_packages.PackageError) as raised:
                update_packages.load_sums("0.2.0", None)

        self.assertEqual(str(raised.exception), f"could not download {self.URL}: no route to host")

    def test_refuses_sums_that_arrive_over_plain_http(self):
        response = FakeResponse(SUMS_0_2_0.encode("utf-8"), "http://example.com/SHA256SUMS")
        with mock.patch("urllib.request.urlopen", return_value=response):
            with self.assertRaisesRegex(update_packages.PackageError, "which is not HTTPS"):
                update_packages.load_sums("0.2.0", None)

    def test_refuses_a_body_too_large_to_be_sums(self):
        response = FakeResponse(b"0" * (64 * 1024 + 1), self.RELEASE_STORAGE)
        with mock.patch("urllib.request.urlopen", return_value=response):
            with self.assertRaisesRegex(update_packages.PackageError, "larger than 65536 bytes"):
                update_packages.load_sums("0.2.0", None)


class CommandLineTest(unittest.TestCase):
    def test_runs_as_a_script_from_any_folder(self):
        with tempfile.TemporaryDirectory() as temporary:
            bucket = Path(temporary) / "scoop-brace"
            (bucket / "bucket").mkdir(parents=True)
            shutil.copyfile(FIXTURES / "brace.json", bucket / "bucket" / "brace.json")
            sums = FIXTURES / "SHA256SUMS"
            command = [sys.executable, SCRIPT, "--version", "0.0.1", "--bucket", bucket]

            result = subprocess.run(
                [str(part) for part in command] + ["--sums", str(sums)],
                cwd=temporary,
                capture_output=True,
                text=True,
                check=False,
            )

        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "bucket/brace.json is already at 0.0.1\n")


if __name__ == "__main__":
    unittest.main()
