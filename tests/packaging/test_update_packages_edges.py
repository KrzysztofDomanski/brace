"""Edge cases for update_packages.py: line endings, SHA256SUMS variants, odd
package files, symlinks, write and download failures, and the no-git rule."""

import contextlib
import io
import os
import re
import shlex
import shutil
import socket
import stat
import tempfile
import unittest
import urllib.error
from pathlib import Path
from unittest import mock

import release_assets
import update_packages

FIXTURES = Path(__file__).resolve().parent / "fixtures"

DARWIN = "brace-0.3.0-Darwin-arm64.tar.gz"
LINUX = "brace-0.3.0-Linux-x86_64.tar.gz"
WINDOWS = "brace-0.3.0-Windows-AMD64.zip"
DIGESTS = {
    DARWIN: "1" * 64,
    "brace-0.3.0-Darwin-arm64.zip": "2" * 64,
    LINUX: "3" * 64,
    "brace-0.3.0-Linux-x86_64.zip": "4" * 64,
    WINDOWS: "5" * 64,
}
SUMS = "".join(f"{digest}  {name}\n" for name, digest in DIGESTS.items())
OLD_DIGESTS = (
    "923b7e3846378dec16442662f79d2769c5e949ccd698cb56ab58f223f1068322",
    "e5bae851711f7a9f973e01f0aa1460dc3d8b8f18eadc58e5686c1d8dc678b10f",
    "067a94c357ea7446a9a7ac25fa24407777a1fa1f2678f345cf6d71378f9a4dc0",
)


def fixture(name):
    return (FIXTURES / name).read_bytes().decode("utf-8")


class Workspace(unittest.TestCase):
    """A tap and a bucket copied from the fixtures, plus a SHA256SUMS for 0.3.0."""

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.work = Path(temporary.name)
        self.tap = self.work / "tap"
        self.bucket = self.work / "bucket-clone"
        self.formula = self.tap / "Formula" / "brace.rb"
        self.manifest = self.bucket / "bucket" / "brace.json"
        self.formula.parent.mkdir(parents=True)
        self.manifest.parent.mkdir(parents=True)
        shutil.copyfile(FIXTURES / "brace.rb", self.formula)
        shutil.copyfile(FIXTURES / "brace.json", self.manifest)
        self.sums = self.write_sums(SUMS)

    def write_sums(self, text, name="SHA256SUMS"):
        path = self.work / name
        path.write_bytes(text.encode("utf-8"))
        return path

    def run_main(self, *targets, sums=None, version="0.3.0"):
        argv = ["--version", version, *[str(t) for t in targets], "--sums", str(sums or self.sums)]
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = update_packages.main(argv)
        return code, out.getvalue(), err.getvalue()

    def both(self):
        return ("--tap", self.tap, "--bucket", self.bucket)

    def assert_untouched(self):
        self.assertEqual(self.formula.read_bytes(), (FIXTURES / "brace.rb").read_bytes())
        self.assertEqual(self.manifest.read_bytes(), (FIXTURES / "brace.json").read_bytes())


class FixtureShapeTest(unittest.TestCase):
    def test_fixtures_are_lf_with_a_final_newline(self):
        for name in ("brace.rb", "brace.json", "SHA256SUMS"):
            with self.subTest(name=name):
                data = (FIXTURES / name).read_bytes()
                self.assertNotIn(b"\r", data)
                self.assertTrue(data.endswith(b"\n"))
                self.assertFalse(data.endswith(b"\n\n"))

    def test_formula_declares_what_r3_asks_for(self):
        formula = fixture("brace.rb")
        for line in (
            '  desc "Cargo-style command-line front end for CMake projects"\n',
            '  homepage "https://github.com/KrzysztofDomanski/brace"\n',
            '  license "MIT"\n',
            "    depends_on arch: :arm64\n",
            "    depends_on macos: :ventura\n",
            "    depends_on arch: :x86_64\n",
            '    bin.install "bin/brace"\n',
            '    doc.install "share/doc/brace/README.md"\n',
            '    assert_equal "brace #{version}", shell_output("#{bin}/brace --version").strip\n',
        ):
            with self.subTest(line=line):
                self.assertIn(line, formula)

    def test_formula_puts_the_darwin_url_at_the_top_and_the_linux_url_in_on_linux_on_intel(self):
        formula = fixture("brace.rb")
        on_linux = formula.index("  on_linux do\n")
        on_intel = formula.index("    on_intel do\n")
        darwin = formula.index("brace-0.0.1-Darwin-arm64.tar.gz")
        linux = formula.index("brace-0.0.1-Linux-x86_64.tar.gz")
        self.assertLess(darwin, formula.index("  on_macos do\n"))
        self.assertLess(on_linux, on_intel)
        self.assertLess(on_intel, linux)
        self.assertLess(linux, formula.index("  def install\n"))
        # Darwin url and sha256 sit directly under the class, not inside a block.
        self.assertRegex(formula, r'\n  url "[^"]+Darwin-arm64\.tar\.gz"\n  sha256 "[0-9a-f]{64}"\n')

    def test_manifest_has_the_scoop_fields_r4_asks_for(self):
        import json

        manifest = json.loads(fixture("brace.json"))
        self.assertEqual(
            list(manifest),
            ["version", "description", "homepage", "license", "architecture", "bin", "checkver",
             "autoupdate"],
        )
        self.assertEqual(manifest["license"], "MIT")
        self.assertEqual(manifest["bin"], "bin\\brace.exe")
        self.assertEqual(manifest["checkver"], {"github": "https://github.com/KrzysztofDomanski/brace"})
        self.assertEqual(manifest["autoupdate"]["hash"]["url"], "$baseurl/SHA256SUMS")
        self.assertEqual(
            sorted(manifest["architecture"]["64bit"]), ["extract_dir", "hash", "url"]
        )


class LineEndingTest(Workspace):
    def test_a_crlf_formula_and_manifest_keep_crlf_after_a_full_run(self):
        self.formula.write_bytes(self.formula.read_bytes().replace(b"\n", b"\r\n"))
        self.manifest.write_bytes(self.manifest.read_bytes().replace(b"\n", b"\r\n"))

        code, _, err = self.run_main(*self.both())

        self.assertEqual(code, 0, err)
        for path in (self.formula, self.manifest):
            data = path.read_bytes()
            self.assertNotIn(b"0.0.1", data)
            self.assertEqual(data.count(b"\n"), data.count(b"\r\n"), path)
        self.assertIn(("1" * 64).encode() + b'"\r\n', self.formula.read_bytes())

    def test_a_crlf_sums_file_is_read(self):
        sums = self.write_sums(SUMS.replace("\n", "\r\n"))

        code, _, err = self.run_main(*self.both(), sums=sums)

        self.assertEqual(code, 0, err)
        self.assertIn("5" * 64, self.manifest.read_text(encoding="utf-8"))

    def test_a_sums_file_without_a_final_newline_is_read(self):
        sums = self.write_sums(SUMS.rstrip("\n"))

        code, _, err = self.run_main("--bucket", self.bucket, sums=sums)

        self.assertEqual(code, 0, err)

    def test_a_second_run_on_crlf_files_changes_nothing(self):
        self.formula.write_bytes(self.formula.read_bytes().replace(b"\n", b"\r\n"))
        self.run_main(*self.both())
        before = self.formula.read_bytes(), self.manifest.read_bytes()

        code, out, _ = self.run_main(*self.both())

        self.assertEqual(code, 0)
        self.assertEqual((self.formula.read_bytes(), self.manifest.read_bytes()), before)
        self.assertNotIn("Updated", out)
        self.assertNotIn("git -C", out)


class SumsVariantsTest(Workspace):
    def refused(self, text):
        code, out, err = self.run_main(*self.both(), sums=self.write_sums(text))
        self.assertEqual(code, 1)
        self.assertTrue(err.startswith("error: "), err)
        self.assertEqual(out, "")
        self.assert_untouched()
        return err

    def test_a_binary_mode_marker_on_a_needed_asset_is_refused(self):
        err = self.refused(SUMS.replace(f"  {DARWIN}", f" *{DARWIN}"))
        self.assertIn("line 1 of SHA256SUMS", err)

    def test_uppercase_hex_is_refused(self):
        self.refused(SUMS.replace("3" * 64, "A" * 64))

    def test_a_line_listed_twice_is_refused_even_when_identical(self):
        err = self.refused(SUMS + f"{'3' * 64}  {LINUX}\n")
        self.assertIn(f"lists {LINUX} twice", err)

    def test_a_short_digest_is_refused(self):
        self.refused(SUMS.replace("5" * 64, "5" * 63))

    def test_an_empty_sums_file_names_the_first_missing_asset(self):
        err = self.refused("")
        self.assertEqual(err, f"error: SHA256SUMS has no line for {DARWIN}\n")

    def test_sums_for_another_version_name_the_missing_asset(self):
        err = self.refused(SUMS.replace("0.3.0", "0.2.9"))
        self.assertIn(f"has no line for {DARWIN}", err)

    def test_a_sums_file_that_is_not_utf8_is_refused(self):
        path = self.work / "SHA256SUMS.bin"
        path.write_bytes(b"\xff\xfe\x00garbage")

        code, _, err = self.run_main(*self.both(), sums=path)

        self.assertEqual(code, 1)
        self.assertIn("is not UTF-8 text", err)
        self.assert_untouched()

    def test_extra_assets_and_blank_lines_are_ignored(self):
        text = SUMS + "\n" + f"{'9' * 64}  brace-0.3.0-source.tar.gz\n{'8' * 64}  extra.txt\n"

        code, _, err = self.run_main(*self.both(), sums=self.write_sums(text))

        self.assertEqual(code, 0, err)
        self.assertNotIn("9" * 64, self.formula.read_text(encoding="utf-8"))
        self.assertNotIn("8" * 64, self.manifest.read_text(encoding="utf-8"))

    def test_digests_land_on_the_matching_targets(self):
        code, _, err = self.run_main(*self.both())

        self.assertEqual(code, 0, err)
        formula = self.formula.read_text(encoding="utf-8")
        darwin_at = formula.index(DARWIN)
        linux_at = formula.index(LINUX)
        self.assertLess(darwin_at, formula.index("1" * 64))
        self.assertLess(formula.index("1" * 64), linux_at)
        self.assertLess(linux_at, formula.index("3" * 64))
        for digest in ("2" * 64, "4" * 64, "5" * 64, *OLD_DIGESTS):
            self.assertNotIn(digest, formula)
        manifest = self.manifest.read_text(encoding="utf-8")
        self.assertIn(f'"hash": "{"5" * 64}"', manifest)
        self.assertIn(f'"extract_dir": "brace-0.3.0-Windows-AMD64"', manifest)
        self.assertIn("brace-$version-Windows-AMD64.zip", manifest)


class OddPackageFileTest(Workspace):
    def refuse_formula(self, text, message):
        self.formula.write_bytes(text.encode("utf-8"))
        code, out, err = self.run_main(*self.both())
        self.assertEqual(code, 1)
        self.assertIn(message, err)
        self.assertEqual(self.formula.read_bytes(), text.encode("utf-8"))
        self.assertEqual(self.manifest.read_bytes(), (FIXTURES / "brace.json").read_bytes())

    def test_a_formula_with_two_version_lines_is_refused(self):
        text = fixture("brace.rb").replace(
            '  license "MIT"\n', '  version "0.0.1"\n  version "0.0.1"\n  license "MIT"\n'
        )
        self.refuse_formula(text, "expected at most one version line, found 2")

    def test_a_formula_with_the_linux_url_twice_is_refused(self):
        formula = fixture("brace.rb")
        stanza = re.search(r'      url "[^"]+Linux[^"]+"\n      sha256 "[0-9a-f]+"\n', formula).group(0)
        self.refuse_formula(formula.replace(stanza, stanza + stanza), "one Linux-x86_64 url line")

    def test_a_commented_out_url_is_not_rewritten(self):
        comment = "  # url \"https://github.com/KrzysztofDomanski/brace/releases/download/v0.0.1/brace-0.0.1-Darwin-arm64.tar.gz\"\n"
        text = fixture("brace.rb").replace("  license", comment + "  license")
        self.formula.write_bytes(text.encode("utf-8"))

        code, _, err = self.run_main("--tap", self.tap)

        self.assertEqual(code, 0, err)
        self.assertIn(comment, self.formula.read_text(encoding="utf-8"))

    def test_a_url_for_another_repository_is_not_taken_for_the_release_url(self):
        text = fixture("brace.rb").replace(
            "github.com/KrzysztofDomanski/brace/releases/download/v0.0.1/brace-0.0.1-Darwin",
            "github.com/someone/brace/releases/download/v0.0.1/brace-0.0.1-Darwin",
        )
        self.refuse_formula(text, "one Darwin-arm64 url line")

    def test_a_manifest_with_two_hash_fields_is_refused(self):
        text = fixture("brace.json").replace(
            '  "license": "MIT",\n', f'  "license": "MIT",\n  "hash": "{"0" * 64}",\n'
        )
        self.manifest.write_bytes(text.encode("utf-8"))

        code, _, err = self.run_main(*self.both())

        self.assertEqual(code, 1)
        self.assertIn('expected one "hash" field holding a release value, found 2', err)
        self.assertEqual(self.manifest.read_bytes(), text.encode("utf-8"))
        self.assertEqual(self.formula.read_bytes(), (FIXTURES / "brace.rb").read_bytes())

    def test_a_manifest_without_a_version_field_is_refused(self):
        text = fixture("brace.json").replace('  "version": "0.0.1",\n', "")
        self.manifest.write_bytes(text.encode("utf-8"))

        code, _, err = self.run_main("--bucket", self.bucket)

        self.assertEqual(code, 1)
        self.assertIn('expected one "version" field', err)

    def test_a_package_file_that_is_not_utf8_is_refused(self):
        broken = b"\xff" + (FIXTURES / "brace.rb").read_bytes()
        self.formula.write_bytes(broken)

        code, out, err = self.run_main(*self.both())

        self.assertEqual(code, 1)
        self.assertEqual(out, "")
        self.assertEqual(err, f"error: {self.formula} is not UTF-8 text\n")
        self.assertEqual(self.formula.read_bytes(), broken)
        self.assertEqual(self.manifest.read_bytes(), (FIXTURES / "brace.json").read_bytes())

    def test_a_manifest_that_is_not_utf8_is_refused_before_the_formula_is_written(self):
        broken = b"\xff" + (FIXTURES / "brace.json").read_bytes()
        self.manifest.write_bytes(broken)

        code, _, err = self.run_main(*self.both())

        self.assertEqual(code, 1)
        self.assertEqual(err, f"error: {self.manifest} is not UTF-8 text\n")
        self.assertEqual(self.formula.read_bytes(), (FIXTURES / "brace.rb").read_bytes())
        self.assertEqual(self.manifest.read_bytes(), broken)

    def test_a_package_file_that_cannot_be_read_is_an_error_not_a_traceback(self):
        real_open = open
        manifest = str(self.manifest)

        def locked_open(file, *args, **kwargs):
            if str(file) == manifest:
                raise PermissionError(13, "Permission denied", manifest)
            return real_open(file, *args, **kwargs)

        with mock.patch("builtins.open", locked_open):
            code, _, err = self.run_main(*self.both())

        self.assertEqual(code, 1)
        self.assertEqual(err, f"error: could not read {self.manifest}: Permission denied\n")
        self.assert_untouched()

    def test_a_target_path_that_is_a_folder_is_refused(self):
        self.manifest.unlink()
        self.manifest.mkdir()

        code, _, err = self.run_main(*self.both())

        self.assertEqual(code, 1)
        self.assertIn("not found; --bucket must be a clone of scoop-brace", err)
        self.assertEqual(self.formula.read_bytes(), (FIXTURES / "brace.rb").read_bytes())


class SymlinkTest(Workspace):
    def symlink(self, link, target):
        try:
            os.symlink(target, link)
        except (OSError, NotImplementedError) as error:
            self.skipTest(f"cannot create symlinks here: {error}")

    def test_a_formula_symlinked_outside_the_clone_is_refused(self):
        outside = self.work / "outside.rb"
        shutil.copyfile(FIXTURES / "brace.rb", outside)
        self.formula.unlink()
        self.symlink(self.formula, outside)

        code, _, err = self.run_main(*self.both())

        self.assertEqual(code, 1)
        self.assertIn("leads outside", err)
        self.assertEqual(outside.read_bytes(), (FIXTURES / "brace.rb").read_bytes())
        self.assertEqual(self.manifest.read_bytes(), (FIXTURES / "brace.json").read_bytes())

    def test_a_formula_symlinked_inside_the_clone_is_updated_through_the_link(self):
        real = self.tap / "brace-real.rb"
        shutil.copyfile(FIXTURES / "brace.rb", real)
        self.formula.unlink()
        self.symlink(self.formula, real)

        code, _, err = self.run_main("--tap", self.tap)

        self.assertEqual(code, 0, err)
        self.assertTrue(self.formula.is_symlink())
        self.assertIn(DARWIN, real.read_text(encoding="utf-8"))


class WriteFailureTest(Workspace):
    def test_a_read_only_formula_gives_an_error_not_a_traceback(self):
        os.chmod(self.formula, stat.S_IREAD)
        self.addCleanup(os.chmod, self.formula, stat.S_IREAD | stat.S_IWRITE)

        code, _, err = self.run_main("--tap", self.tap)

        self.assertEqual(code, 1)
        self.assertTrue(err.startswith("error: could not write "), err)
        self.assertEqual(self.formula.read_bytes(), (FIXTURES / "brace.rb").read_bytes())


class PrintedCommandsTest(Workspace):
    """The printed review commands must survive a paste into a POSIX shell."""

    NAMES = ("my tap", "tap $HOME", "tap `id`", "o'brien tap")
    POSIX_ONLY_NAMES = ('say "hi"', "back\\slash")

    def clone_at(self, name):
        # resolve() turns a Windows 8.3 name such as RUNNER~1 into the long name.
        tap = self.work.resolve() / name
        (tap / "Formula").mkdir(parents=True)
        shutil.copyfile(FIXTURES / "brace.rb", tap / "Formula" / "brace.rb")
        return tap

    def test_each_command_splits_back_to_the_clone_path_by_posix_rules(self):
        names = self.NAMES + (() if os.name == "nt" else self.POSIX_ONLY_NAMES)
        for name in names:
            with self.subTest(name=name):
                tap = self.clone_at(name)

                code, out, _ = self.run_main("--tap", tap)

                self.assertEqual(code, 0)
                commands = [line.strip() for line in out.splitlines() if line.startswith("  git ")]
                self.assertEqual(len(commands), 3)
                for command, action in zip(commands, ("diff", "commit", "push")):
                    words = shlex.split(command, posix=True)
                    self.assertEqual(words[:4], ["git", "-C", tap.as_posix(), action])

    def test_a_plain_clone_path_is_printed_bare_with_forward_slashes(self):
        tap = self.clone_at("plain-tap")
        if re.fullmatch(r"[A-Za-z0-9_./:-]+", tap.as_posix()) is None:
            self.skipTest(f"the temporary folder {tap} itself needs quoting")

        _, out, _ = self.run_main("--tap", tap)

        self.assertIn(f"  git -C {tap.as_posix()} diff\n", out)
        self.assertNotIn("\\", out.split("Review and push:")[1])


class SharedPatternTest(unittest.TestCase):
    def test_release_assets_patterns_agree_with_its_own_checks(self):
        for text in ("0.0.1", "10.200.3000", "1.2", "1.2.3.4", "v1.2.3", "1.2.3\n", ""):
            with self.subTest(version=text):
                self.assertEqual(
                    release_assets.is_version(text),
                    re.fullmatch(release_assets.VERSION_PATTERN, text) is not None,
                )
        self.assertIsNotNone(re.fullmatch(release_assets.DIGEST_PATTERN, "a" * 64))
        self.assertIsNone(re.fullmatch(release_assets.DIGEST_PATTERN, "A" * 64))
        self.assertIsNone(re.fullmatch(release_assets.DIGEST_PATTERN, "a" * 63))


class NoGitTest(Workspace):
    def test_a_full_run_starts_no_process(self):
        with mock.patch("subprocess.Popen", side_effect=AssertionError("started a process")), \
                mock.patch("os.system", side_effect=AssertionError("ran a shell command")):
            code, out, err = self.run_main(*self.both())

        self.assertEqual(code, 0, err)
        self.assertIn("git -C", out)

    def test_the_script_imports_nothing_that_runs_processes(self):
        source = Path(update_packages.__file__).read_text(encoding="utf-8")
        self.assertNotRegex(source, r"^\s*(import|from)\s+(subprocess|os)\b")
        self.assertNotIn("os.system", source)


class DownloadEdgeTest(Workspace):
    URL = "https://github.com/KrzysztofDomanski/brace/releases/download/v0.3.0/SHA256SUMS"

    def run_download(self, **patch):
        out, err = io.StringIO(), io.StringIO()
        with mock.patch("urllib.request.urlopen", **patch) as urlopen:
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                code = update_packages.main(
                    ["--version", "0.3.0", "--tap", str(self.tap), "--bucket", str(self.bucket)]
                )
        return code, out.getvalue(), err.getvalue(), urlopen

    def response(self, body, final_url="https://objects.githubusercontent.com/x"):
        response = mock.MagicMock()
        response.__enter__.return_value = response
        response.__exit__.return_value = False
        response.geturl.return_value = final_url
        response.read.side_effect = lambda size=-1: body if size < 0 else body[:size]
        return response

    def test_a_timeout_is_an_error_and_writes_nothing(self):
        code, _, err, urlopen = self.run_download(side_effect=socket.timeout("timed out"))

        self.assertEqual(code, 1)
        self.assertEqual(err, f"error: could not download {self.URL}: timed out\n")
        urlopen.assert_called_once_with(self.URL, timeout=30)
        self.assert_untouched()

    def test_a_404_is_an_error_and_writes_nothing(self):
        error = urllib.error.HTTPError(self.URL, 404, "Not Found", {}, None)

        code, _, err, _ = self.run_download(side_effect=error)

        self.assertEqual(code, 1)
        self.assertIn("check that v0.3.0 is released, or pass --sums", err)
        self.assert_untouched()

    def test_a_connection_refused_is_an_error(self):
        error = urllib.error.URLError(ConnectionRefusedError(10061, "refused"))

        code, _, err, _ = self.run_download(side_effect=error)

        self.assertEqual(code, 1)
        self.assertTrue(err.startswith(f"error: could not download {self.URL}: "), err)
        self.assert_untouched()

    def test_a_body_that_is_not_utf8_is_refused(self):
        code, _, err, _ = self.run_download(return_value=self.response(b"\xff\xfe\xfd"))

        self.assertEqual(code, 1)
        self.assertIn("is not UTF-8 text", err)
        self.assert_untouched()

    def test_an_html_page_instead_of_sums_is_refused(self):
        code, _, err, _ = self.run_download(return_value=self.response(b"<html>login</html>\n"))

        self.assertEqual(code, 1)
        self.assertIn("line 1 of SHA256SUMS", err)
        self.assert_untouched()

    def test_a_redirect_to_plain_http_is_refused(self):
        response = self.response(SUMS.encode(), final_url="http://evil.example/SHA256SUMS")

        code, _, err, _ = self.run_download(return_value=response)

        self.assertEqual(code, 1)
        self.assertIn("which is not HTTPS", err)
        self.assert_untouched()

    def test_a_body_of_exactly_the_limit_is_accepted_by_the_size_check(self):
        body = SUMS.encode().ljust(update_packages.MAX_SUMS_BYTES, b"\n")

        code, _, err, _ = self.run_download(return_value=self.response(body))

        self.assertEqual(code, 0, err)

    def test_a_good_download_updates_both_files(self):
        code, out, err, _ = self.run_download(return_value=self.response(SUMS.encode()))

        self.assertEqual(code, 0, err)
        self.assertIn("Updated Formula/brace.rb", out)
        self.assertIn("Updated bucket/brace.json", out)


class VersionEdgeTest(Workspace):
    def test_versions_that_are_not_x_y_z_are_refused_before_anything_is_read(self):
        missing_sums = self.work / "no-such-sums"
        for version in ("", "1.2.3 ", " 1.2.3", "1.2.3\n", "1.2.3.4", "1..3", "a.b.c",
                        "١.2.3", "1.2.-3"):
            with self.subTest(version=repr(version)):
                code, out, err = self.run_main(*self.both(), version=version, sums=missing_sums)
                self.assertEqual(code, 1)
                self.assertTrue(err.startswith("error: --version must look like 1.2.3"), err)
                self.assertEqual(out, "")
                self.assert_untouched()

    def test_a_large_version_number_works(self):
        sums = self.write_sums(SUMS.replace("0.3.0", "10.200.3000"))

        code, _, err = self.run_main(*self.both(), version="10.200.3000", sums=sums)

        self.assertEqual(code, 0, err)
        self.assertIn("v10.200.3000/brace-10.200.3000-Darwin-arm64.tar.gz",
                      self.formula.read_text(encoding="utf-8"))
        self.assertIn('"version": "10.200.3000"', self.manifest.read_text(encoding="utf-8"))

    def test_going_back_to_an_older_version_rewrites_again(self):
        self.run_main(*self.both())

        code, _, err = self.run_main(*self.both(), version="0.0.1", sums=FIXTURES / "SHA256SUMS")

        self.assertEqual(code, 0, err)
        self.assert_untouched()


if __name__ == "__main__":
    unittest.main()
