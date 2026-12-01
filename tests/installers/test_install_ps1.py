"""End-to-end tests of install.ps1 against a fake release on a local server.

Each test runs the installer in a fresh PowerShell process with an
environment built from scratch: TEMP, TMP and LOCALAPPDATA point into the
test's folder, and BRACE_TEST_ENVIRONMENT_KEY points the PATH change at a
scratch key under HKCU\\Software\\brace-installer-tests. The module checks
that the real HKCU\\Environment Path is unchanged when it finishes.

Reads BRACE_TEST_POWERSHELL (set by scripts/run_tests.py): powershell or pwsh.
"""

import hashlib
import io
import os
import re
import shutil
import socket
import ssl
import subprocess
import tempfile
import unittest
import uuid
import winreg
import zipfile
from pathlib import Path

import release_assets
from fake_release import URL_PREFIX, FakeReleaseServer, make_release, sums_text, zip_archive
from windows_stub import StubBuilder

ROOT = Path(__file__).resolve().parent.parent.parent
SCRIPT = ROOT / "install.ps1"
POWERSHELL = os.environ.get("BRACE_TEST_POWERSHELL", "powershell")
OLD_VERSION = "0.1.0"
NEW_VERSION = "0.2.0"
NEW_ASSET = "brace-0.2.0-Windows-AMD64.zip"
SCRATCH_PARENT = r"Software\brace-installer-tests"
SCRATCH_PATH = r"%USERPROFILE%\bin;C:\Tools"
RUN_TIMEOUT_SECONDS = 120
# Every test serves over http, so each run that reaches the download base warns about it on stderr.
HTTP_WARNING = re.compile(r"warning: http://\S+ is plain http; use it only for tests")
# PowerShell 7.4 and later map a Temp: drive to TMP as they start, and print this before the
# first line of any script when TMP is not a folder. The installer cannot prevent it.
PWSH_TEMP_DRIVE_ERROR = re.compile(
    r'The specified drive root ".+\\" either does not exist, or it is not a folder\.'
)
CATCH_AND_EXIT_3 = (
    "try { {iex} } catch { [Console]::Error.WriteLine($_.Exception.Message); exit 3 }"
)
# Windows PowerShell's GetTempPath throws for these; PowerShell 7 fails later, at New-Item.
# TMP is set inside the session: Windows PowerShell started with such a TMP falls back to
# ConstrainedLanguage, where the test's own method calls are refused.
TMP_WITH_ILLEGAL_CHARACTERS = (r"C:\brace|tmp", r"C:\brace<tmp", r"C:\brace>tmp", r'C:\brace"tmp')
SET_PROBE_TMP = "$env:TMP = $env:BRACE_PROBE_TMP; $env:TEMP = $env:BRACE_PROBE_TMP; "
ILLEGAL_TMP_MESSAGE = re.compile(
    r"\Aerror: could not create the temporary folder.*: .+[^.]; set TMP to a writable folder\Z"
)
# Variables PowerShell and the .NET runtime need to start; everything else is left out.
PASSED_THROUGH = (
    "SystemRoot", "SystemDrive", "WINDIR", "ComSpec", "PATHEXT", "OS",
    "PROCESSOR_ARCHITECTURE", "NUMBER_OF_PROCESSORS", "USERNAME", "USERDOMAIN",
    "USERPROFILE", "HOMEDRIVE", "HOMEPATH", "APPDATA", "ProgramData",
    "ProgramFiles", "ProgramFiles(x86)", "ProgramW6432",
    "CommonProgramFiles", "CommonProgramFiles(x86)", "CommonProgramW6432",
)

_stub_dir = None
_stubs = None
_real_user_path = None


def read_real_user_path():
    """The raw value and registry type of HKCU\\Environment Path, or None when it is missing."""
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, "Environment") as key:
        try:
            return winreg.QueryValueEx(key, "Path")
        except FileNotFoundError:
            return None


def setUpModule():
    global _stub_dir, _stubs, _real_user_path
    _real_user_path = read_real_user_path()
    _stub_dir = tempfile.TemporaryDirectory()
    _stubs = StubBuilder(_stub_dir.name)


def tearDownModule():
    _stub_dir.cleanup()
    after = read_real_user_path()
    if after != _real_user_path:
        raise AssertionError(
            "the install.ps1 tests changed HKCU\\Environment Path "
            f"from {_real_user_path!r} to {after!r}"
        )


def release(version):
    return make_release(version, windows_binary=_stubs.binary(version))


def serve_releases(*versions):
    """A fake release server with the given versions and NEW_VERSION as the latest."""
    return FakeReleaseServer([release(version) for version in versions], latest=NEW_VERSION)


def ps_quote(text):
    return "'" + text.replace("'", "''") + "'"


def unused_port():
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def missing_drive():
    """A drive letter with no drive behind it, such as Q:."""
    for letter in "QRSTUVWXYZ":
        if not os.path.exists(f"{letter}:\\"):
            return f"{letter}:"
    raise unittest.SkipTest("every drive letter from Q: to Z: is in use")


class InstallPs1Test(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.temp = self.root / "tmp"
        self.temp.mkdir()
        self.local_app_data = self.root / "localappdata"
        self.local_app_data.mkdir()
        self.install_dir = self.root / "install" / "bin"
        self.installed = self.install_dir / "brace.exe"
        self.scratch_key = rf"{SCRATCH_PARENT}\{uuid.uuid4()}"
        self.write_scratch_path(SCRATCH_PATH)
        self.addCleanup(self.delete_scratch_key)

    def write_scratch_path(self, value):
        with winreg.CreateKey(winreg.HKEY_CURRENT_USER, self.scratch_key) as key:
            winreg.SetValueEx(key, "Path", 0, winreg.REG_EXPAND_SZ, value)

    def scratch_path(self):
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, self.scratch_key) as key:
            return winreg.QueryValueEx(key, "Path")

    def delete_scratch_key(self):
        winreg.DeleteKey(winreg.HKEY_CURRENT_USER, self.scratch_key)
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, SCRATCH_PARENT) as parent:
            subkeys, values, _ = winreg.QueryInfoKey(parent)
        if subkeys == 0 and values == 0:
            winreg.DeleteKey(winreg.HKEY_CURRENT_USER, SCRATCH_PARENT)

    def environment(self, base_url, **variables):
        env = {name: os.environ[name] for name in PASSED_THROUGH if name in os.environ}
        system_root = env.get("SystemRoot", r"C:\Windows")
        system_folders = [
            rf"{system_root}\System32",
            system_root,
            rf"{system_root}\System32\WindowsPowerShell\v1.0",
            str(Path(shutil.which(POWERSHELL)).parent),
        ]
        env.update(
            PATH=";".join(system_folders),
            TEMP=str(self.temp),
            TMP=str(self.temp),
            LOCALAPPDATA=str(self.local_app_data),
            BRACE_DOWNLOAD_BASE=base_url,
            BRACE_INSTALL_DIR=str(self.install_dir),
            BRACE_TEST_ENVIRONMENT_KEY=self.scratch_key,
        )
        env.update(variables)
        return {name: value for name, value in env.items() if value is not None}

    def run_powershell(self, arguments, env):
        command = [POWERSHELL, "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass"]
        command += arguments
        return subprocess.run(
            command,
            env=env,
            cwd=self.root,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=RUN_TIMEOUT_SECONDS,
            check=False,
        )

    def run_file(self, server, **variables):
        env = self.environment(server.base_url, **variables)
        return self.run_powershell(["-File", str(SCRIPT)], env)

    def run_iex(self, server, command="{iex}", **variables):
        """Runs `command` with `{iex}` replaced by the irm-like pipe of the script into iex."""
        iex = f"Get-Content -Raw -LiteralPath {ps_quote(str(SCRIPT))} | Invoke-Expression"
        arguments = ["-Command", command.replace("{iex}", iex)]
        return self.run_powershell(arguments, self.environment(server.base_url, **variables))

    def run_installed(self, executable=None):
        result = subprocess.run(
            [str(executable or self.installed), "--version"],
            capture_output=True,
            text=True,
            check=True,
        )
        return result.stdout.strip()

    def leftover_install_folders(self):
        return [path.name for path in self.temp.iterdir() if path.name.startswith("brace-install-")]

    def assert_succeeded(self, result):
        output = f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        self.assertEqual(result.returncode, 0, msg=output)

    def error_lines(self, result):
        """The installer's stderr lines, without the http warning or pwsh's startup error."""
        lines = result.stderr.strip().splitlines()
        if lines and PWSH_TEMP_DRIVE_ERROR.fullmatch(lines[0]):
            lines = lines[1:]
        return [line for line in lines if not HTTP_WARNING.fullmatch(line)]

    def assert_failed_with(self, result, message):
        self.assertEqual(result.returncode, 1, msg=result.stdout)
        self.assertEqual(self.error_lines(result), [message])

    def assert_same_absolute_path(self, printed, expected):
        # The test folder may be an 8.3 short path such as C:\Users\RUNNER~1. Windows
        # PowerShell resolves a relative folder against it as given, PowerShell 7 in long
        # form, so both sides are compared in long form.
        self.assertTrue(Path(printed).is_absolute(), msg=printed)
        self.assertEqual(os.path.realpath(printed), os.path.realpath(expected))

    def assert_nothing_installed(self):
        self.assertFalse(self.install_dir.exists())
        self.assertEqual(self.scratch_path(), (SCRATCH_PATH, winreg.REG_EXPAND_SZ))
        self.assertEqual(self.leftover_install_folders(), [])


class FreshInstallTest(InstallPs1Test):
    def test_file_run_installs_the_latest_release(self):
        with serve_releases(OLD_VERSION, NEW_VERSION) as server:
            result = self.run_file(server)

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(), "brace 0.2.0")
        self.assertIn(f"Installed brace 0.2.0 to {self.installed}", result.stdout)
        last_line = result.stdout.strip().splitlines()[-1]
        self.assertEqual(last_line, "Open a new terminal to use brace.")
        self.assertEqual(self.leftover_install_folders(), [])

    def test_downloads_only_the_redirect_the_sums_and_the_windows_zip(self):
        with serve_releases(NEW_VERSION) as server:
            self.run_file(server)

        prefix = "/KrzysztofDomanski/brace/releases"
        asset = release_assets.asset_name(NEW_VERSION, "Windows", "AMD64", ".zip")
        self.assertEqual(
            server.requests,
            [
                f"{prefix}/latest",
                f"{prefix}/download/v0.2.0/SHA256SUMS",
                f"{prefix}/download/v0.2.0/{asset}",
            ],
        )

    def test_iex_run_installs_and_puts_brace_on_the_session_path(self):
        with serve_releases(NEW_VERSION) as server:
            result = self.run_iex(server, command="{iex}; brace --version")

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(), "brace 0.2.0")
        self.assertEqual(
            result.stdout.strip().splitlines()[-2:],
            [
                "brace works in this window now; reopen any other terminals to use it there.",
                "brace 0.2.0",
            ],
        )
        self.assertNotIn("Open a new terminal", result.stdout)

    def test_http_base_warning_goes_to_stderr(self):
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server)

        self.assert_succeeded(result)
        expected = f"warning: {server.base_url} is plain http; use it only for tests"
        self.assertEqual(result.stderr.strip(), expected)
        self.assertNotIn("warning", result.stdout)

    def test_default_folder_is_under_local_app_data(self):
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server, BRACE_INSTALL_DIR=None)

        self.assert_succeeded(result)
        installed = self.local_app_data / "Programs" / "brace" / "bin" / "brace.exe"
        self.assertEqual(self.run_installed(installed), "brace 0.2.0")

    def test_reinstall_replaces_an_older_copy(self):
        with serve_releases(OLD_VERSION, NEW_VERSION) as server:
            self.assert_succeeded(self.run_file(server, BRACE_VERSION=OLD_VERSION))
            result = self.run_file(server)

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(), "brace 0.2.0")
        self.assertEqual(sorted(entry.name for entry in self.install_dir.iterdir()), ["brace.exe"])

    def test_pinned_version_is_installed_with_or_without_v(self):
        for pinned in ("0.1.0", "v0.1.0"):
            with self.subTest(pinned=pinned):
                with serve_releases(OLD_VERSION, NEW_VERSION) as server:
                    result = self.run_file(server, BRACE_VERSION=pinned)

                self.assert_succeeded(result)
                self.assertEqual(self.run_installed(), "brace 0.1.0")
                self.assertNotIn("/KrzysztofDomanski/brace/releases/latest", server.requests)


class FailedInstallTest(InstallPs1Test):
    def test_checksum_mismatch_installs_nothing(self):
        original = release(NEW_VERSION)
        tampered = original.with_file(NEW_ASSET, b"tampered")
        expected = sha256(original.files[NEW_ASSET])
        with FakeReleaseServer([tampered], latest=NEW_VERSION) as server:
            result = self.run_file(server)

        self.assert_failed_with(
            result,
            f"error: checksum mismatch for {NEW_ASSET}: "
            f"expected {expected}, got {sha256(b'tampered')}; nothing was installed. "
            "Run the installer again, and report it at "
            "https://github.com/KrzysztofDomanski/brace/issues if it fails the same way",
        )
        self.assert_nothing_installed()

    def test_missing_sums_line_installs_nothing(self):
        without_line = release(NEW_VERSION).without_sums_line(NEW_ASSET)
        with FakeReleaseServer([without_line], latest=NEW_VERSION) as server:
            result = self.run_file(server)

        self.assert_failed_with(
            result, f"error: SHA256SUMS has no valid SHA-256 digest for {NEW_ASSET}"
        )
        self.assert_nothing_installed()

    def test_unknown_pinned_version_is_reported_as_not_found(self):
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server, BRACE_VERSION="9.9.9")

        self.assert_failed_with(
            result, f"error: brace 9.9.9 not found; see {server.base_url} for the released versions"
        )
        self.assert_nothing_installed()

    def test_malformed_pinned_version_is_refused_before_any_download(self):
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server, BRACE_VERSION="1.2")

        self.assert_failed_with(
            result, "error: BRACE_VERSION must look like 1.2.3 or v1.2.3, not '1.2'"
        )
        self.assertEqual(server.requests, [])

    def test_missing_latest_release_asks_for_a_version(self):
        with FakeReleaseServer([], latest=None) as server:
            result = self.run_file(server)

        self.assertEqual(result.returncode, 1)
        self.assertIn(
            f"error: could not find the latest brace release at {server.base_url}/latest; "
            "set BRACE_VERSION to pick one",
            result.stderr,
        )
        self.assert_nothing_installed()

    def test_network_failure_installs_nothing(self):
        base_url = f"http://127.0.0.1:{unused_port()}/KrzysztofDomanski/brace/releases"
        env = self.environment(base_url, BRACE_VERSION=NEW_VERSION)

        result = self.run_powershell(["-File", str(SCRIPT)], env)

        self.assertEqual(result.returncode, 1)
        errors = self.error_lines(result)
        self.assertEqual(len(errors), 1, msg=result.stderr)
        expected_start = f"error: could not download {base_url}/download/v0.2.0/SHA256SUMS: "
        self.assertTrue(errors[0].startswith(expected_start), msg=errors[0])
        self.assertTrue(
            errors[0].endswith("; check the network connection and run the installer again"),
            msg=errors[0],
        )
        self.assertNotIn(".;", errors[0])
        self.assert_nothing_installed()

    def test_server_error_message_has_no_full_stop_before_the_next_step(self):
        # On Windows PowerShell 5.1 a 500 gives a .NET message that ends in a full stop, so
        # this proves the stop is trimmed before "; check the network ...". PowerShell 7
        # builds its own "HTTP status 500" message, which has no stop to trim.
        with ServerErrorServer([release(NEW_VERSION)], latest=NEW_VERSION) as server:
            result = self.run_file(server, BRACE_VERSION=NEW_VERSION)

        self.assertEqual(result.returncode, 1, msg=result.stdout)
        errors = self.error_lines(result)
        self.assertEqual(len(errors), 1, msg=result.stderr)
        self.assertRegex(
            errors[0],
            r"\Aerror: could not download "
            + re.escape(f"{server.base_url}/download/v{NEW_VERSION}/SHA256SUMS")
            + r": .*500.*[^.]; check the network connection and run the installer again\Z",
        )
        self.assertEqual(server.requests, [f"{URL_PREFIX}/download/v{NEW_VERSION}/SHA256SUMS"])
        self.assert_nothing_installed()

    def test_unwritable_temp_folder_asks_for_another_tmp(self):
        blocker = self.root / "not-a-folder"
        blocker.write_bytes(b"")
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server, TMP=str(blocker))

        self.assertEqual(result.returncode, 1, msg=result.stdout)
        errors = self.error_lines(result)
        self.assertEqual(len(errors), 1, msg=result.stderr)
        self.assertRegex(
            errors[0],
            r"\Aerror: could not create the temporary folder "
            + re.escape(str(blocker))
            + r"\\brace-install-[0-9a-f-]+: .+[^.]; set TMP to a writable folder\Z",
        )
        self.assertEqual(server.requests, [])
        self.assert_nothing_installed()

    def test_unset_tmp_falls_back_to_temp(self):
        # The README says install.ps1 works under TMP, or TEMP when TMP is not set.
        # The error names the folder it tried, which proves TEMP was the one used.
        blocker = self.root / "temp-not-a-folder"
        blocker.write_bytes(b"")
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server, TMP=None, TEMP=str(blocker))

        self.assertEqual(result.returncode, 1, msg=result.stdout)
        errors = self.error_lines(result)
        self.assertEqual(len(errors), 1, msg=result.stderr)
        self.assertRegex(
            errors[0],
            r"\Aerror: could not create the temporary folder "
            + re.escape(str(blocker))
            + r"\\brace-install-[0-9a-f-]+: .+[^.]; set TMP to a writable folder\Z",
        )
        self.assertEqual(server.requests, [])
        self.assert_nothing_installed()

    def test_unset_tmp_installs_under_temp_and_removes_the_folder(self):
        temp = self.root / "temp-only"
        temp.mkdir()
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server, TMP=None, TEMP=str(temp))

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(), "brace 0.2.0")
        self.assertEqual(list(temp.iterdir()), [])

    def test_temp_folder_on_a_missing_drive_asks_for_another_tmp_and_restores_tls(self):
        temp = rf"{missing_drive()}\no-such-drive"
        command = (
            "[Net.ServicePointManager]::SecurityProtocol = 'Tls11'; "
            "try { {iex} } catch { Write-Output ('caught: ' + $_.Exception.Message) }; "
            "Write-Output ('tls: ' + [Net.ServicePointManager]::SecurityProtocol)"
        )
        with serve_releases(NEW_VERSION) as server:
            result = self.run_iex(server, command=command, TMP=temp)

        self.assert_succeeded(result)
        caught, tls = result.stdout.strip().splitlines()[-2:]
        self.assertRegex(
            caught,
            r"\Acaught: error: could not create the temporary folder "
            + re.escape(temp)
            + r"\\brace-install-[0-9a-f-]+: .+[^.]; set TMP to a writable folder\Z",
        )
        self.assertEqual(tls, "tls: Tls11")
        self.assertEqual(server.requests, [])
        self.assert_nothing_installed()

    def test_temp_folder_on_a_missing_network_host_asks_for_another_tmp(self):
        temp = rf"\\brace-no-such-host-{uuid.uuid4().hex[:8]}\share\tmp"
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server, TMP=temp)

        self.assertEqual(result.returncode, 1, msg=result.stdout)
        errors = self.error_lines(result)
        self.assertEqual(len(errors), 1, msg=result.stderr)
        self.assertRegex(
            errors[0],
            r"\Aerror: could not create the temporary folder "
            + re.escape(temp)
            + r"\\brace-install-[0-9a-f-]+: .+[^.]; set TMP to a writable folder\Z",
        )
        self.assertEqual(server.requests, [])
        self.assert_nothing_installed()

    def test_tmp_named_like_the_pwsh_startup_error_still_gives_one_installer_error(self):
        # The folder name holds the text of pwsh's startup line, so the filter in error_lines
        # would also drop the installer's own line if it matched on that text alone.
        blocker = self.root / "The specified drive root either does not exist, or it is not a folder x"
        blocker.write_bytes(b"")
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server, TMP=str(blocker), TEMP=str(blocker))

        self.assertEqual(result.returncode, 1, msg=result.stdout)
        errors = self.error_lines(result)
        self.assertEqual(len(errors), 1, msg=result.stderr)
        self.assertRegex(
            errors[0],
            r"\Aerror: could not create the temporary folder "
            + re.escape(str(blocker))
            + r"\\brace-install-[0-9a-f-]+: .+[^.]; set TMP to a writable folder\Z",
        )
        self.assertEqual(server.requests, [])
        self.assert_nothing_installed()

    def test_iex_with_characters_windows_refuses_in_tmp_throws_the_tmp_message_and_keeps_tls(self):
        command = (
            SET_PROBE_TMP
            + "[Net.ServicePointManager]::SecurityProtocol = 'Tls11'; "
            "try { {iex}; Write-Output 'no error' } "
            "catch { Write-Output ('caught: ' + $_.Exception.Message) }; "
            "Write-Output ('tls: ' + [Net.ServicePointManager]::SecurityProtocol)"
        )
        for temp in TMP_WITH_ILLEGAL_CHARACTERS:
            with self.subTest(temp=temp):
                with serve_releases(NEW_VERSION) as server:
                    result = self.run_iex(server, command=command, BRACE_PROBE_TMP=temp)

                self.assert_succeeded(result)
                caught, tls = result.stdout.strip().splitlines()[-2:]
                self.assertTrue(caught.startswith("caught: "), msg=result.stdout)
                self.assertRegex(caught.removeprefix("caught: "), ILLEGAL_TMP_MESSAGE)
                self.assertEqual(tls, "tls: Tls11")
                self.assertEqual(server.requests, [])
                self.assert_nothing_installed()

    def test_file_run_with_characters_windows_refuses_in_tmp_exits_1_with_the_tmp_message(self):
        command = SET_PROBE_TMP + f"& {ps_quote(str(SCRIPT))}; exit $LASTEXITCODE"
        for temp in TMP_WITH_ILLEGAL_CHARACTERS:
            with self.subTest(temp=temp):
                with serve_releases(NEW_VERSION) as server:
                    env = self.environment(server.base_url, BRACE_PROBE_TMP=temp)
                    result = self.run_powershell(["-Command", command], env)

                self.assertEqual(result.returncode, 1, msg=result.stdout)
                errors = self.error_lines(result)
                self.assertEqual(len(errors), 1, msg=result.stderr)
                self.assertRegex(errors[0], ILLEGAL_TMP_MESSAGE)
                self.assertEqual(server.requests, [])
                self.assert_nothing_installed()

    def test_temp_folder_with_brackets_installs_and_is_removed(self):
        temp = self.root / "tmp [1] x"
        temp.mkdir()
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server, TMP=str(temp), TEMP=str(temp))

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(), "brace 0.2.0")
        self.assertEqual(list(temp.iterdir()), [])

    def test_install_folder_with_brackets_installs(self):
        # A Windows user name may contain [ and ], and it is part of the default install folder.
        local_app_data = self.root / "user [1]" / "AppData" / "Local"
        local_app_data.mkdir(parents=True)
        installed = local_app_data / "Programs" / "brace" / "bin" / "brace.exe"
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server, LOCALAPPDATA=str(local_app_data), BRACE_INSTALL_DIR=None)

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(installed), "brace 0.2.0")

    def test_brace_install_dir_with_brackets_installs_and_goes_on_path(self):
        install_dir = self.root / "tools [x64]" / "bin"
        with serve_releases(OLD_VERSION, NEW_VERSION) as server:
            first = self.run_file(
                server, BRACE_INSTALL_DIR=str(install_dir), BRACE_VERSION=OLD_VERSION
            )
            result = self.run_file(server, BRACE_INSTALL_DIR=str(install_dir))

        self.assert_succeeded(first)
        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(install_dir / "brace.exe"), "brace 0.2.0")
        self.assertEqual(sorted(entry.name for entry in install_dir.iterdir()), ["brace.exe"])
        expected_path = f"{SCRATCH_PATH};{install_dir}"
        self.assertEqual(self.scratch_path(), (expected_path, winreg.REG_EXPAND_SZ))

    def test_relative_brace_install_dir_is_resolved_against_the_current_folder(self):
        # The README says install.ps1 resolves a relative BRACE_INSTALL_DIR against the
        # current folder, and the user PATH must get the full path, not the relative one.
        install_dir = self.root / "relative" / "bin"
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server, BRACE_INSTALL_DIR=r"relative\bin")

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(install_dir / "brace.exe"), "brace 0.2.0")
        installed = re.search(r"^Installed brace 0\.2\.0 to (.+)$", result.stdout, re.MULTILINE)
        self.assertIsNotNone(installed, msg=result.stdout)
        self.assert_same_absolute_path(installed[1], install_dir / "brace.exe")
        path_value, kind = self.scratch_path()
        kept, _, added = path_value.rpartition(";")
        self.assertEqual((kept, kind), (SCRATCH_PATH, winreg.REG_EXPAND_SZ))
        self.assert_same_absolute_path(added, install_dir)

    def test_missing_archive_of_a_released_version_is_an_http_error_not_a_missing_version(self):
        archive_url_path = f"{URL_PREFIX}/download/v{NEW_VERSION}/{NEW_ASSET}"
        for pinned in (None, NEW_VERSION):
            with self.subTest(pinned=pinned):
                with MissingFileServer([release(NEW_VERSION)], NEW_VERSION, archive_url_path) as server:
                    result = self.run_file(server, BRACE_VERSION=pinned)

                self.assert_failed_with(
                    result,
                    f"error: could not download {server.base_url}/download/v{NEW_VERSION}/{NEW_ASSET}: "
                    "the server answered with an HTTP error; "
                    "check the network connection and run the installer again",
                )
                self.assert_nothing_installed()

    def test_missing_sums_of_the_latest_release_is_an_http_error_not_a_missing_version(self):
        sums_path = f"{URL_PREFIX}/download/v{NEW_VERSION}/SHA256SUMS"
        with MissingFileServer([release(NEW_VERSION)], NEW_VERSION, sums_path) as server:
            result = self.run_file(server)

        self.assert_failed_with(
            result,
            f"error: could not download {server.base_url}/download/v{NEW_VERSION}/SHA256SUMS: "
            "the server answered with an HTTP error; "
            "check the network connection and run the installer again",
        )
        self.assert_nothing_installed()

    def test_binary_in_use_gives_a_clear_message_and_keeps_the_old_copy(self):
        with serve_releases(OLD_VERSION, NEW_VERSION) as server:
            self.assert_succeeded(self.run_file(server, BRACE_VERSION=OLD_VERSION))
            running = subprocess.Popen([str(self.installed), "--wait"])
            self.addCleanup(running.wait)
            self.addCleanup(running.kill)
            result = self.run_file(server)
            running.kill()
            running.wait()

        self.assert_failed_with(
            result,
            f"error: brace.exe in {self.install_dir} is in use; "
            "close running brace processes and run the installer again",
        )
        self.assertEqual(self.run_installed(), "brace 0.1.0")
        self.assertEqual(sorted(entry.name for entry in self.install_dir.iterdir()), ["brace.exe"])

    def test_iex_run_throws_instead_of_exiting(self):
        with serve_releases(NEW_VERSION) as server:
            result = self.run_iex(server, command=CATCH_AND_EXIT_3, BRACE_VERSION="9.9.9")

        self.assertEqual(result.returncode, 3)
        self.assertEqual(
            self.error_lines(result),
            [f"error: brace 9.9.9 not found; see {server.base_url} for the released versions"],
        )

    def test_iex_inside_a_script_file_throws_and_the_script_keeps_running(self):
        caller = self.root / "caller.ps1"
        caller.write_text(
            f"try {{ Get-Content -Raw -LiteralPath {ps_quote(str(SCRIPT))} | Invoke-Expression }}\n"
            "catch { Write-Output ('caught: ' + $_.Exception.Message) }\n"
            "Write-Output 'caller still running'\n",
            encoding="ascii",
            newline="\n",
        )
        with serve_releases(NEW_VERSION) as server:
            env = self.environment(server.base_url, BRACE_VERSION="9.9.9")
            result = self.run_powershell(["-File", str(caller)], env)

        self.assert_succeeded(result)
        self.assertEqual(
            result.stdout.strip().splitlines()[-2:],
            [
                f"caught: error: brace 9.9.9 not found; see {server.base_url} "
                "for the released versions",
                "caller still running",
            ],
        )
        self.assert_nothing_installed()


class PlatformTest(InstallPs1Test):
    def test_arm64_installs_the_x64_build_with_a_note(self):
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server, BRACE_TEST_PLATFORM="Windows-ARM64")

        self.assert_succeeded(result)
        self.assertIn(
            "brace has no Windows ARM64 build; "
            "installing the x64 build, which runs under emulation",
            result.stdout,
        )
        self.assertEqual(self.run_installed(), "brace 0.2.0")

    def test_unsupported_platforms_are_refused_before_any_download(self):
        cases = {
            "Windows-x86": "error: brace needs 64-bit Windows; there is no 32-bit build",
            "Linux-x86_64": "error: install.ps1 is for Windows; on Linux and macOS use install.sh: "
            "curl -fsSL "
            "https://raw.githubusercontent.com/KrzysztofDomanski/brace/main/install.sh | sh",
            "Windows-IA64": "error: no brace build for Windows IA64. "
            "Builds exist for Windows x64, which also runs on ARM64; "
            "see https://github.com/KrzysztofDomanski/brace#from-source to build from source",
        }
        for platform, message in cases.items():
            with self.subTest(platform=platform):
                with serve_releases(NEW_VERSION) as server:
                    result = self.run_file(server, BRACE_TEST_PLATFORM=platform)

                self.assert_failed_with(result, message)
                self.assertEqual(server.requests, [])
                self.assert_nothing_installed()


class UserPathTest(InstallPs1Test):
    def test_folder_is_added_once_and_the_value_stays_expandable(self):
        with serve_releases(NEW_VERSION) as server:
            first = self.run_file(server)
            second = self.run_file(server)

        self.assert_succeeded(first)
        self.assert_succeeded(second)
        self.assertIn(f"Added {self.install_dir} to the user PATH", first.stdout)
        self.assertIn(f"{self.install_dir} is already on the user PATH", second.stdout)
        self.assertEqual(
            self.scratch_path(),
            (rf"%USERPROFILE%\bin;C:\Tools;{self.install_dir}", winreg.REG_EXPAND_SZ),
        )

    def test_entry_that_expands_to_the_folder_counts_as_present(self):
        self.write_scratch_path(r"%BRACE_TESTS_BIN%\;C:\Tools")
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server, BRACE_TESTS_BIN=str(self.install_dir))

        self.assert_succeeded(result)
        self.assertEqual(
            self.scratch_path(), (r"%BRACE_TESTS_BIN%\;C:\Tools", winreg.REG_EXPAND_SZ)
        )

    def test_no_modify_path_leaves_the_user_path_alone(self):
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server, BRACE_NO_MODIFY_PATH="1")

        self.assert_succeeded(result)
        self.assertIn(
            "BRACE_NO_MODIFY_PATH is set, so PATH was not changed. "
            f"To use brace, add {self.install_dir} to your user PATH.",
            result.stdout,
        )
        self.assertEqual(self.scratch_path(), (SCRATCH_PATH, winreg.REG_EXPAND_SZ))


class LatestRedirectServer(FakeReleaseServer):
    """A fake release whose `<base>/latest` answers `status` with `location`, {base} filled in."""

    def __init__(self, releases, location, status=302):
        super().__init__(releases, latest=None)
        self.location = location
        self.status = status

    def respond(self, path):
        if path == f"{URL_PREFIX}/latest":
            headers = {}
            if self.location is not None:
                headers["Location"] = self.location.format(base=self.base_url)
            return self.status, headers, b""
        return super().respond(path)


class ServerErrorServer(FakeReleaseServer):
    """A fake release that answers every download with 500 Internal Server Error."""

    def respond(self, path):
        if path.startswith(f"{URL_PREFIX}/download/"):
            return 500, {}, b""
        return super().respond(path)


class MissingFileServer(FakeReleaseServer):
    """A fake release that answers 404 for one path and serves everything else."""

    def __init__(self, releases, latest, missing_path):
        super().__init__(releases, latest)
        self.missing_path = missing_path

    def respond(self, path):
        if path == self.missing_path:
            return 404, {}, b""
        return super().respond(path)


def with_sums(fake, sums):
    return fake.with_file(release_assets.SUMS_NAME, sums)


class StdinIexTest(InstallPs1Test):
    """`irm | iex` at a prompt, emulated by piping the script text into `powershell -Command -`."""

    def run_stdin(self, server, **variables):
        script = SCRIPT.read_text(encoding="ascii") + '\nWrite-Output "shell-still-open"\n'
        return subprocess.run(
            [POWERSHELL, "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass"]
            + ["-Command", "-"],
            input=script,
            env=self.environment(server.base_url, **variables),
            cwd=self.root,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=RUN_TIMEOUT_SECONDS,
            check=False,
        )

    def test_error_keeps_the_shell_open_and_names_the_problem(self):
        with serve_releases(NEW_VERSION) as server:
            result = self.run_stdin(server, BRACE_VERSION="9.9.9")

        self.assertEqual(result.stdout.strip().splitlines()[-1], "shell-still-open")
        self.assertIn(
            f"error: brace 9.9.9 not found; see {server.base_url} for the released versions",
            result.stderr,
        )
        self.assert_nothing_installed()

    def test_success_installs_and_keeps_the_shell_open(self):
        with serve_releases(NEW_VERSION) as server:
            result = self.run_stdin(server)

        self.assertEqual(self.error_lines(result), [])
        self.assertEqual(result.stdout.strip().splitlines()[-1], "shell-still-open")
        self.assertEqual(self.run_installed(), "brace 0.2.0")
        self.assertEqual(self.leftover_install_folders(), [])


class LatestRedirectTest(InstallPs1Test):
    def test_relative_location_is_accepted(self):
        location = f"{URL_PREFIX}/tag/v{NEW_VERSION}"
        with LatestRedirectServer([release(NEW_VERSION)], location) as server:
            result = self.run_file(server)

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(), "brace 0.2.0")

    def test_unexpected_locations_are_refused_before_any_download(self):
        locations = {
            "prerelease tag": "{base}/tag/v0.2.0-rc1",
            "tag that is not a version": "{base}/tag/nightly",
            "query after the version": "{base}/tag/v0.2.0?x=1",
            "path after the version": "{base}/tag/v0.2.0/extra",
            "no tag at all": "https://example.invalid/somewhere/else",
            "two-part version": "{base}/tag/v0.2",
            "missing Location header": None,
        }
        for label, location in locations.items():
            with self.subTest(label):
                with LatestRedirectServer([release(NEW_VERSION)], location) as server:
                    result = self.run_file(server)

                self.assert_failed_with(
                    result,
                    f"error: could not find the latest brace release at {server.base_url}/latest; "
                    "set BRACE_VERSION to pick one",
                )
                self.assertEqual(server.requests, [f"{URL_PREFIX}/latest"])
                self.assert_nothing_installed()

    def test_ok_answer_instead_of_a_redirect_is_refused(self):
        with LatestRedirectServer([release(NEW_VERSION)], None, status=200) as server:
            result = self.run_file(server)

        self.assertEqual(result.returncode, 1)
        self.assertIn("could not find the latest brace release", result.stderr)
        self.assert_nothing_installed()


class TlsReleaseServer(FakeReleaseServer):
    """The fake release over https. With `target`, each download whose name ends with
    `redirected_suffix` redirects to the same path under `target`. With `latest_location`,
    `<base>/latest` redirects there."""

    def __init__(
        self, releases, latest, certificate, target=None, redirected_suffix="", latest_location=None
    ):
        super().__init__(releases, latest)
        self.target = target
        self.redirected_suffix = redirected_suffix
        self.latest_location = latest_location
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(*certificate)
        # FakeReleaseServer has no TLS option, so wrap its listening socket here.
        self._server.socket = context.wrap_socket(self._server.socket, server_side=True)

    @property
    def base_url(self):
        return "https" + super().base_url.removeprefix("http")

    def respond(self, path):
        if self.latest_location is not None and path == f"{URL_PREFIX}/latest":
            return 302, {"Location": self.latest_location}, b""
        is_download = path.startswith(f"{URL_PREFIX}/download/")
        if self.target is not None and is_download and path.endswith(self.redirected_suffix):
            return 302, {"Location": self.target + path.removeprefix(URL_PREFIX)}, b""
        return super().respond(path)


def make_certificate(folder):
    """A self-signed certificate for 127.0.0.1, as (certificate, key) paths."""
    openssl = shutil.which("openssl")
    if openssl is None:
        raise AssertionError("install openssl, for example with Git for Windows, to run the https tests")
    certificate, key = folder / "cert.pem", folder / "key.pem"
    subprocess.run(
        [
            openssl, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
            "-subj", "/CN=127.0.0.1", "-addext", "subjectAltName=IP:127.0.0.1",
            "-keyout", str(key), "-out", str(certificate),
        ],
        capture_output=True,
        check=True,
    )
    return certificate, key


class HttpsRedirectTest(InstallPs1Test):
    """An https mirror may redirect, but never to plain http.

    Windows PowerShell 5.1 follows an https-to-http redirect on its own, so the installer has
    to check where each answer came from. Trusting the throw-away certificate takes session
    settings, so these tests run the installer through iex.
    """

    # The callback is compiled C#, because Windows PowerShell may call it on a thread with no
    # runspace, where a script block cannot run. PowerShell 7's Invoke-WebRequest ignores it,
    # and its compiler warns that ServicePointManager is obsolete, which Add-Type would treat
    # as an error.
    TRUST_TEST_CERTIFICATE = (
        "Add-Type -IgnoreWarnings -WarningAction SilentlyContinue -TypeDefinition "
        "'public static class BraceTestTrust { public static void Accept() { "
        "System.Net.ServicePointManager.ServerCertificateValidationCallback = delegate { return true; }; "
        "} }'; "
        "[BraceTestTrust]::Accept(); "
        "if ($PSVersionTable.PSVersion.Major -ge 6) { "
        "$PSDefaultParameterValues['Invoke-WebRequest:SkipCertificateCheck'] = $true }; "
    )

    @classmethod
    def setUpClass(cls):
        cls.certificates = tempfile.TemporaryDirectory()
        cls.certificate = make_certificate(Path(cls.certificates.name))

    @classmethod
    def tearDownClass(cls):
        cls.certificates.cleanup()

    def tls_server(self, **options):
        return TlsReleaseServer([release(NEW_VERSION)], NEW_VERSION, self.certificate, **options)

    def run_trusting(self, server, **variables):
        command = self.TRUST_TEST_CERTIFICATE + CATCH_AND_EXIT_3
        return self.run_iex(server, command=command, **variables)

    def assert_refused(self, result, url):
        self.assertEqual(result.returncode, 3, msg=result.stdout)
        self.assertEqual(
            self.error_lines(result),
            [f"error: {url} redirected to an address that is not https, so the download was refused"],
        )
        self.assert_nothing_installed()

    def test_follows_a_redirect_to_another_https_server(self):
        with self.tls_server() as target, self.tls_server(target=target.base_url) as mirror:
            result = self.run_iex(mirror, command=self.TRUST_TEST_CERTIFICATE + "{iex}")

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(), "brace 0.2.0")
        self.assertEqual(target.requests[-1], f"{URL_PREFIX}/download/v{NEW_VERSION}/{NEW_ASSET}")

    def test_refuses_a_download_redirected_to_plain_http(self):
        for pinned in (None, NEW_VERSION):
            with self.subTest(pinned=pinned):
                with (
                    serve_releases(NEW_VERSION) as plain,
                    self.tls_server(target=plain.base_url) as mirror,
                ):
                    result = self.run_trusting(mirror, BRACE_VERSION=pinned)

                self.assert_refused(result, f"{mirror.base_url}/download/v{NEW_VERSION}/SHA256SUMS")
                self.assertNotIn(f"{URL_PREFIX}/download/v{NEW_VERSION}/{NEW_ASSET}", plain.requests)

    def test_refuses_an_archive_redirected_to_plain_http(self):
        with (
            serve_releases(NEW_VERSION) as plain,
            self.tls_server(target=plain.base_url, redirected_suffix=".zip") as mirror,
        ):
            result = self.run_trusting(mirror, BRACE_VERSION=NEW_VERSION)

        self.assert_refused(result, f"{mirror.base_url}/download/v{NEW_VERSION}/{NEW_ASSET}")

    def test_refuses_a_latest_release_redirected_to_plain_http(self):
        with serve_releases(NEW_VERSION) as plain:
            location = f"{plain.base_url}/tag/v{NEW_VERSION}"
            with self.tls_server(latest_location=location) as mirror:
                result = self.run_trusting(mirror)

        self.assert_refused(result, f"{mirror.base_url}/latest")
        self.assertEqual(mirror.requests, [f"{URL_PREFIX}/latest"])
        self.assertEqual(plain.requests, [])

    def test_follows_a_chain_of_https_redirects(self):
        with (
            self.tls_server() as target,
            self.tls_server(target=target.base_url) as middle,
            self.tls_server(target=middle.base_url) as mirror,
        ):
            result = self.run_iex(mirror, command=self.TRUST_TEST_CERTIFICATE + "{iex}")

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(), "brace 0.2.0")
        archive = f"{URL_PREFIX}/download/v{NEW_VERSION}/{NEW_ASSET}"
        self.assertIn(archive, middle.requests)
        self.assertEqual(target.requests[-1], archive)

    def test_refuses_sums_sent_back_to_https_through_a_plain_http_hop(self):
        # The plain http hop is where a network attacker sits; the server it sends the
        # installer on to has a valid certificate and its own SHA256SUMS.
        with (
            self.tls_server() as attacker,
            PlainHopServer(attacker.base_url) as hop,
            self.tls_server(target=hop.base_url) as mirror,
        ):
            result = self.run_trusting(mirror, BRACE_VERSION=NEW_VERSION)

        self.assert_refused(result, f"{mirror.base_url}/download/v{NEW_VERSION}/SHA256SUMS")
        self.assertEqual(hop.requests, [])
        self.assertEqual(attacker.requests, [])

    def test_refuses_an_archive_sent_back_to_https_through_a_plain_http_hop(self):
        with (
            self.tls_server() as attacker,
            PlainHopServer(attacker.base_url) as hop,
            self.tls_server(target=hop.base_url, redirected_suffix=".zip") as mirror,
        ):
            result = self.run_trusting(mirror, BRACE_VERSION=NEW_VERSION)

        self.assert_refused(result, f"{mirror.base_url}/download/v{NEW_VERSION}/{NEW_ASSET}")
        self.assertEqual(hop.requests, [])
        self.assertEqual(attacker.requests, [])

    def test_upper_case_https_base_is_refused_as_install_sh_refuses_it(self):
        with serve_releases(NEW_VERSION) as plain, self.tls_server(target=plain.base_url) as mirror:
            base = "HTTPS" + mirror.base_url.removeprefix("https")
            iex = f"Get-Content -Raw -LiteralPath {ps_quote(str(SCRIPT))} | Invoke-Expression"
            command = (self.TRUST_TEST_CERTIFICATE + CATCH_AND_EXIT_3).replace("{iex}", iex)
            env = self.environment(base, BRACE_VERSION=NEW_VERSION)
            result = self.run_powershell(["-Command", command], env)

        self.assertEqual(result.returncode, 3, msg=result.stdout)
        self.assertEqual(
            self.error_lines(result),
            [f"error: BRACE_DOWNLOAD_BASE must start with https:// or http://, not '{base}'"],
        )
        self.assertEqual(mirror.requests, [])
        self.assertEqual(plain.requests, [])
        self.assert_nothing_installed()


class PlainHopServer(FakeReleaseServer):
    """A plain http server that redirects every download to the same path under `target`."""

    def __init__(self, target):
        super().__init__([], latest=None)
        self.target = target

    def respond(self, path):
        if path.startswith(f"{URL_PREFIX}/download/"):
            return 302, {"Location": self.target + path.removeprefix(URL_PREFIX)}, b""
        return super().respond(path)


class RepeatedRedirectServer(FakeReleaseServer):
    """A fake release that answers each download `redirects` times with a relative redirect to
    the same path plus `?hop=<n>`, then serves the file. With `send_location` false the
    redirects have no Location header."""

    def __init__(self, releases, latest, redirects, send_location=True):
        super().__init__(releases, latest)
        self.redirects = redirects
        self.send_location = send_location

    def respond(self, path):
        file_path, _, query = path.partition("?")
        hop = int(query.removeprefix("hop=")) if query else 0
        if file_path.startswith(f"{URL_PREFIX}/download/") and hop < self.redirects:
            headers = {"Location": f"{file_path}?hop={hop + 1}"} if self.send_location else {}
            return 302, headers, b""
        return super().respond(file_path)


class RedirectLimitTest(InstallPs1Test):
    MAX_REDIRECTS = 10

    def test_ten_redirects_per_download_are_followed(self):
        with RepeatedRedirectServer([release(NEW_VERSION)], NEW_VERSION, self.MAX_REDIRECTS) as server:
            result = self.run_file(server, BRACE_VERSION=NEW_VERSION)

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(), "brace 0.2.0")
        archive = f"{URL_PREFIX}/download/v{NEW_VERSION}/{NEW_ASSET}"
        self.assertEqual(server.requests[-1], f"{archive}?hop={self.MAX_REDIRECTS}")

    def test_more_than_ten_redirects_are_refused(self):
        redirects = self.MAX_REDIRECTS + 1
        with RepeatedRedirectServer([release(NEW_VERSION)], NEW_VERSION, redirects) as server:
            result = self.run_file(server, BRACE_VERSION=NEW_VERSION)

        sums = f"{URL_PREFIX}/download/v{NEW_VERSION}/SHA256SUMS"
        self.assert_failed_with(
            result,
            f"error: could not download {server.base_url}/download/v{NEW_VERSION}/SHA256SUMS: "
            f"it redirected more than {self.MAX_REDIRECTS} times; "
            "check the network connection and run the installer again",
        )
        self.assertEqual(server.requests[-1], f"{sums}?hop={self.MAX_REDIRECTS}")
        self.assert_nothing_installed()

    def test_redirect_without_a_location_is_refused(self):
        fake = RepeatedRedirectServer([release(NEW_VERSION)], NEW_VERSION, redirects=1, send_location=False)
        with fake as server:
            result = self.run_file(server, BRACE_VERSION=NEW_VERSION)

        sums_url = f"{server.base_url}/download/v{NEW_VERSION}/SHA256SUMS"
        self.assert_failed_with(
            result,
            f"error: could not download {sums_url}: {sums_url} redirected without a valid Location; "
            "check the network connection and run the installer again",
        )
        self.assert_nothing_installed()


class SumsFileTest(InstallPs1Test):
    def test_crlf_line_endings_are_accepted(self):
        fake = release(NEW_VERSION)
        crlf = fake.files[release_assets.SUMS_NAME].replace(b"\n", b"\r\n")
        with FakeReleaseServer([with_sums(fake, crlf)], latest=NEW_VERSION) as server:
            result = self.run_file(server)

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(), "brace 0.2.0")

    def test_duplicate_line_installs_nothing(self):
        fake = release(NEW_VERSION)
        sums = fake.files[release_assets.SUMS_NAME]
        suffix = f"  {NEW_ASSET}\n".encode()
        line = next(item for item in sums.splitlines(keepends=True) if item.endswith(suffix))
        for label, extra in (("identical", line), ("different digest", b"0" * 64 + suffix)):
            with self.subTest(label):
                doubled = with_sums(fake, sums + extra)
                with FakeReleaseServer([doubled], latest=NEW_VERSION) as server:
                    result = self.run_file(server)

                self.assert_failed_with(
                    result, f"error: SHA256SUMS has more than one line for {NEW_ASSET}"
                )
                self.assert_nothing_installed()

    def test_uppercase_or_short_digest_installs_nothing(self):
        fake = release(NEW_VERSION)
        digest = sha256(fake.files[NEW_ASSET])
        for label, bad in (("uppercase", digest.upper()), ("short", digest[:63])):
            with self.subTest(label):
                sums = f"{bad}  {NEW_ASSET}\n".encode()
                with FakeReleaseServer([with_sums(fake, sums)], latest=NEW_VERSION) as server:
                    result = self.run_file(server)

                self.assert_failed_with(
                    result, f"error: SHA256SUMS has no valid SHA-256 digest for {NEW_ASSET}"
                )
                self.assert_nothing_installed()

    def test_line_for_a_similar_name_does_not_count(self):
        fake = release(NEW_VERSION)
        digest = sha256(fake.files[NEW_ASSET])
        sums = f"{digest}  {NEW_ASSET}.old\n{digest}  x{NEW_ASSET}\n".encode()
        with FakeReleaseServer([with_sums(fake, sums)], latest=NEW_VERSION) as server:
            result = self.run_file(server)

        self.assert_failed_with(
            result, f"error: SHA256SUMS has no valid SHA-256 digest for {NEW_ASSET}"
        )
        self.assert_nothing_installed()


class ExtractedBinaryTest(InstallPs1Test):
    def install_old_copy(self):
        with serve_releases(OLD_VERSION) as server:
            self.assert_succeeded(self.run_file(server, BRACE_VERSION=OLD_VERSION))

    def serve_with_zip(self, zip_bytes):
        fake = release(NEW_VERSION).with_file(NEW_ASSET, zip_bytes)
        files = dict(fake.files)
        del files[release_assets.SUMS_NAME]
        return FakeReleaseServer([with_sums(fake, sums_text(files))], latest=NEW_VERSION)

    def test_binary_printing_the_wrong_version_leaves_the_old_copy(self):
        self.install_old_copy()
        top = release_assets.top_folder(NEW_VERSION, "Windows", "AMD64")
        wrong = zip_archive(top, "brace.exe", _stubs.binary("0.3.0"))
        with self.serve_with_zip(wrong) as server:
            result = self.run_file(server)

        self.assertEqual(result.returncode, 1)
        self.assertIn("printed 'brace 0.3.0'", result.stderr)
        self.assertIn("expected 'brace 0.2.0'", result.stderr)
        self.assertEqual(self.run_installed(), "brace 0.1.0")
        self.assertEqual(sorted(entry.name for entry in self.install_dir.iterdir()), ["brace.exe"])
        self.assertEqual(self.leftover_install_folders(), [])

    def test_binary_that_cannot_run_leaves_the_old_copy(self):
        self.install_old_copy()
        top = release_assets.top_folder(NEW_VERSION, "Windows", "AMD64")
        broken = zip_archive(top, "brace.exe", b"MZ not really a program")
        with self.serve_with_zip(broken) as server:
            result = self.run_file(server)

        self.assertEqual(result.returncode, 1)
        errors = self.error_lines(result)
        self.assertEqual(len(errors), 1, msg=result.stderr)
        self.assertTrue(errors[0].startswith("error: "), msg=result.stderr)
        self.assertEqual(self.run_installed(), "brace 0.1.0")
        self.assertEqual(self.leftover_install_folders(), [])

    def test_zip_without_the_binary_installs_nothing(self):
        top = release_assets.top_folder(NEW_VERSION, "Windows", "AMD64")
        for label, inner in (("wrong folder", f"other-{NEW_VERSION}"), ("wrong name", top)):
            with self.subTest(label):
                name = "brace.exe" if label == "wrong folder" else "brace2.exe"
                archive = zip_archive(inner, name, _stubs.binary(NEW_VERSION))
                with self.serve_with_zip(archive) as server:
                    result = self.run_file(server)

                self.assert_failed_with(
                    result, f"error: {NEW_ASSET} does not contain {top}/bin/brace.exe"
                )
                self.assert_nothing_installed()


class InstallFolderTest(InstallPs1Test):
    def test_folder_with_spaces_installs_and_goes_on_path(self):
        folder = self.root / "Program Files x" / "my brace" / "bin"
        with serve_releases(NEW_VERSION) as server:
            result = self.run_iex(
                server, command="{iex}; brace --version", BRACE_INSTALL_DIR=str(folder)
            )

        self.assert_succeeded(result)
        self.assertEqual(result.stdout.strip().splitlines()[-1], "brace 0.2.0")
        self.assertEqual(self.run_installed(folder / "brace.exe"), "brace 0.2.0")
        self.assertEqual(
            self.scratch_path(), (rf"{SCRATCH_PATH};{folder}", winreg.REG_EXPAND_SZ)
        )

    def test_in_use_failure_leaves_path_and_temp_alone(self):
        with serve_releases(OLD_VERSION, NEW_VERSION) as server:
            self.assert_succeeded(
                self.run_file(server, BRACE_VERSION=OLD_VERSION, BRACE_NO_MODIFY_PATH="1")
            )
            running = subprocess.Popen([str(self.installed), "--wait"])
            self.addCleanup(running.wait)
            self.addCleanup(running.kill)
            result = self.run_iex(server, command=CATCH_AND_EXIT_3)
            running.kill()
            running.wait()

        self.assertEqual(result.returncode, 3)
        self.assertIn("close running brace processes", result.stderr)
        self.assertEqual(self.scratch_path(), (SCRATCH_PATH, winreg.REG_EXPAND_SZ))
        self.assertEqual(self.leftover_install_folders(), [])

    def test_download_base_with_another_scheme_is_refused(self):
        with serve_releases(NEW_VERSION) as server:
            env = self.environment("ftp://example.invalid/releases")
            result = self.run_powershell(["-File", str(SCRIPT)], env)

        self.assert_failed_with(
            result,
            "error: BRACE_DOWNLOAD_BASE must start with https:// or http://, "
            "not 'ftp://example.invalid/releases'",
        )
        self.assertEqual(server.requests, [])
        self.assert_nothing_installed()

    def test_folder_that_path_would_split_or_expand_is_refused_before_any_download(self):
        for name in ("a;b", "%TEMP%"):
            with self.subTest(name=name):
                folder = self.root / name / "bin"
                with serve_releases(NEW_VERSION) as server:
                    result = self.run_file(server, BRACE_INSTALL_DIR=str(folder))

                self.assert_failed_with(
                    result,
                    f"error: the install folder '{folder}' contains ';' or '%', "
                    "which PATH cannot hold; pick another BRACE_INSTALL_DIR",
                )
                self.assertEqual(server.requests, [])
                self.assertFalse(folder.exists())
                self.assert_nothing_installed()

    def test_environment_key_outside_the_test_parent_is_refused_before_any_download(self):
        keys = ("Environment", rf"{SCRATCH_PARENT}\..\x", r"Software\Other\x", SCRATCH_PARENT)
        for key in keys:
            with self.subTest(key=key):
                with serve_releases(NEW_VERSION) as server:
                    result = self.run_file(server, BRACE_TEST_ENVIRONMENT_KEY=key)

                self.assert_failed_with(
                    result,
                    r"error: BRACE_TEST_ENVIRONMENT_KEY must be a key under "
                    rf"Software\brace-installer-tests, not '{key}'",
                )
                self.assertEqual(server.requests, [])
                self.assert_nothing_installed()


class UserPathEdgeTest(InstallPs1Test):
    def set_scratch_value(self, value, kind):
        with winreg.CreateKey(winreg.HKEY_CURRENT_USER, self.scratch_key) as key:
            winreg.SetValueEx(key, "Path", 0, kind, value)

    def install(self, **variables):
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server, **variables)
        self.assert_succeeded(result)
        return result

    def test_many_unexpanded_entries_stay_byte_for_byte(self):
        original = (
            r"%USERPROFILE%\bin;%USERPROFILE%\.cargo\bin; %LOCALAPPDATA%\Tools ;"
            r"%SystemRoot%\system32;C:\Tools\;%UNDEFINED_BRACE_VAR%\x"
        )
        self.set_scratch_value(original, winreg.REG_EXPAND_SZ)

        self.install()

        self.assertEqual(
            self.scratch_path(), (f"{original};{self.install_dir}", winreg.REG_EXPAND_SZ)
        )

    def test_trailing_separator_is_not_doubled(self):
        self.set_scratch_value(SCRATCH_PATH + ";", winreg.REG_EXPAND_SZ)

        self.install()

        self.assertEqual(
            self.scratch_path(), (f"{SCRATCH_PATH};{self.install_dir}", winreg.REG_EXPAND_SZ)
        )

    def test_plain_string_value_stays_plain(self):
        self.set_scratch_value(r"C:\Tools", winreg.REG_SZ)

        self.install()

        self.assertEqual(self.scratch_path(), (rf"C:\Tools;{self.install_dir}", winreg.REG_SZ))

    def test_empty_value_gets_just_the_folder(self):
        for kind in (winreg.REG_EXPAND_SZ, winreg.REG_SZ):
            with self.subTest(kind=kind):
                self.set_scratch_value("", kind)

                self.install()

                self.assertEqual(self.scratch_path(), (str(self.install_dir), kind))

    def test_missing_value_is_created_expandable(self):
        access = winreg.KEY_SET_VALUE
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, self.scratch_key, 0, access) as key:
            winreg.DeleteValue(key, "Path")

        self.install()

        self.assertEqual(self.scratch_path(), (str(self.install_dir), winreg.REG_EXPAND_SZ))

    def test_missing_key_is_created(self):
        winreg.DeleteKey(winreg.HKEY_CURRENT_USER, self.scratch_key)

        self.install()

        self.assertEqual(self.scratch_path(), (str(self.install_dir), winreg.REG_EXPAND_SZ))

    def test_folder_already_present_in_another_spelling_is_not_added(self):
        spellings = {
            "trailing backslash": f"{self.install_dir}\\",
            "upper case": str(self.install_dir).upper(),
            "lower case with backslash": f"{str(self.install_dir).lower()}\\",
            "padded with spaces": f"  {self.install_dir}  ",
        }
        for label, entry in spellings.items():
            with self.subTest(label):
                value = f"{SCRATCH_PATH};{entry};C:\\Other"
                self.set_scratch_value(value, winreg.REG_EXPAND_SZ)

                result = self.install()

                self.assertIn(f"{self.install_dir} is already on the user PATH", result.stdout)
                self.assertEqual(self.scratch_path(), (value, winreg.REG_EXPAND_SZ))

    def test_folder_that_only_contains_the_entry_as_a_prefix_is_added(self):
        value = f"{self.install_dir}-old;{self.install_dir.parent}"
        self.set_scratch_value(value, winreg.REG_EXPAND_SZ)

        self.install()

        self.assertEqual(
            self.scratch_path(), (f"{value};{self.install_dir}", winreg.REG_EXPAND_SZ)
        )

    def test_non_string_value_is_left_alone_with_a_clear_message(self):
        self.set_scratch_value(7, winreg.REG_DWORD)
        with serve_releases(NEW_VERSION) as server:
            result = self.run_file(server)

        self.assert_failed_with(
            result,
            f"error: the user PATH has registry type DWord; add {self.install_dir} to it by hand",
        )
        self.assertEqual(self.scratch_path(), (7, winreg.REG_DWORD))
        self.assertEqual(self.leftover_install_folders(), [])


class SessionScopeTest(InstallPs1Test):
    def test_iex_does_not_leak_strict_mode_or_preferences_into_the_session(self):
        command = (
            "$ErrorActionPreference = 'Continue'; $ProgressPreference = 'Continue'; "
            "try { {iex} } catch { Write-Output 'thrown' }; "
            "Write-Output $ErrorActionPreference; Write-Output $ProgressPreference; "
            "Write-Output ($null -eq $undefinedBraceVariable)"
        )
        with serve_releases(NEW_VERSION) as server:
            result = self.run_iex(server, command=command, BRACE_TEST_PLATFORM="Windows-x86")

        self.assertEqual(
            result.stdout.split(), ["thrown", "Continue", "Continue", "True"], msg=result.stderr
        )

    def test_iex_adds_only_the_entry_function_and_restores_the_tls_setting(self):
        # Module functions are left out: the installer's cmdlets auto-load their modules.
        session_functions = (
            "@(Get-ChildItem -Path Function: | Where-Object { -not $_.ModuleName } "
            "| ForEach-Object { $_.Name })"
        )
        command = (
            "[Net.ServicePointManager]::SecurityProtocol = 'Tls11'; "
            f"$before = {session_functions}; "
            "{iex}; "
            f"$after = {session_functions}; "
            "Write-Output ('added: ' + ($after | Where-Object { $before -notcontains $_ })); "
            "Write-Output ('tls: ' + [Net.ServicePointManager]::SecurityProtocol)"
        )
        with serve_releases(NEW_VERSION) as server:
            result = self.run_iex(server, command=command)

        self.assert_succeeded(result)
        self.assertEqual(
            result.stdout.strip().splitlines()[-2:], ["added: Install-Brace", "tls: Tls11"]
        )

    def test_downloads_run_with_tls12_and_no_progress_bar(self):
        # A session function named Invoke-WebRequest wins over the cmdlet, so it sees the
        # settings in force at the moment of each download, then hands the call on.
        command = (
            "[Net.ServicePointManager]::SecurityProtocol = 'Tls11'; "
            "$global:seen = @(); "
            "function Invoke-WebRequest { "
            "$global:seen += ('' + [Net.ServicePointManager]::SecurityProtocol + '/' + $ProgressPreference); "
            "Microsoft.PowerShell.Utility\\Invoke-WebRequest @args }; "
            "{iex}; "
            "Write-Output ('seen: ' + ($global:seen -join ' ')); "
            "Write-Output ('tls: ' + [Net.ServicePointManager]::SecurityProtocol)"
        )
        with serve_releases(NEW_VERSION) as server:
            result = self.run_iex(server, command=command)

        self.assert_succeeded(result)
        self.assertEqual(
            result.stdout.strip().splitlines()[-2:],
            ["seen: Tls11, Tls12/SilentlyContinue Tls11, Tls12/SilentlyContinue", "tls: Tls11"],
        )

    def test_failed_iex_run_restores_the_tls_setting(self):
        command = (
            "[Net.ServicePointManager]::SecurityProtocol = 'Tls11'; "
            "try { {iex} } catch { Write-Output ('caught: ' + $_.Exception.Message) }; "
            "Write-Output ('tls: ' + [Net.ServicePointManager]::SecurityProtocol)"
        )
        with serve_releases(NEW_VERSION) as server:
            result = self.run_iex(server, command=command, BRACE_VERSION="9.9.9")

        self.assert_succeeded(result)
        self.assertEqual(
            result.stdout.strip().splitlines()[-2:],
            [
                f"caught: error: brace 9.9.9 not found; see {server.base_url} "
                "for the released versions",
                "tls: Tls11",
            ],
        )
        self.assertEqual(self.leftover_install_folders(), [])


class StdinSessionStateTest(InstallPs1Test):
    """After `irm | iex` at a prompt, the user's own session is as it was, plus brace on PATH."""

    def test_session_keeps_its_state_and_runs_brace(self):
        session_functions = (
            "@(Get-ChildItem -Path Function: | Where-Object { -not $_.ModuleName } "
            "| ForEach-Object { $_.Name })"
        )
        before = "\n".join(
            [
                "$ErrorActionPreference = 'Continue'",
                "$ProgressPreference = 'Continue'",
                "[Net.ServicePointManager]::SecurityProtocol = 'Tls11'",
                f"$before = {session_functions}",
            ]
        )
        after = "\n".join(
            [
                f"$after = {session_functions}",
                "Write-Output ('added: ' + "
                "(($after | Where-Object { $before -notcontains $_ }) -join ','))",
                "Write-Output ('tls: ' + [Net.ServicePointManager]::SecurityProtocol)",
                "Write-Output ('eap: ' + $ErrorActionPreference)",
                "Write-Output ('progress: ' + $ProgressPreference)",
                "Write-Output ('strict off: ' + ($null -eq $undefinedBraceVariable))",
                "Write-Output ('helper gone: ' + "
                "($null -eq (Get-Command Add-UserPath -ErrorAction SilentlyContinue)))",
                "Write-Output ('session: ' + (brace --version))",
            ]
        )
        script = before + "\n" + SCRIPT.read_text(encoding="ascii") + "\n" + after + "\n"
        with serve_releases(NEW_VERSION) as server:
            result = subprocess.run(
                [POWERSHELL, "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass"]
                + ["-Command", "-"],
                input=script,
                env=self.environment(server.base_url),
                cwd=self.root,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=RUN_TIMEOUT_SECONDS,
                check=False,
            )

        self.assertEqual(self.error_lines(result), [], msg=result.stdout)
        lines = result.stdout.strip().splitlines()
        self.assertIn(
            "brace works in this window now; reopen any other terminals to use it there.", lines
        )
        self.assertEqual(
            lines[-7:],
            [
                "added: Install-Brace",
                "tls: Tls11",
                "eap: Continue",
                "progress: Continue",
                "strict off: True",
                "helper gone: True",
                "session: brace 0.2.0",
            ],
        )


class TempFolderHeldServer(FakeReleaseServer):
    """Opens the installer's downloaded SHA256SUMS when the zip is requested and keeps it open,
    so the installer cannot delete its temporary folder."""

    def __init__(self, releases, latest, temp):
        super().__init__(releases, latest)
        self.temp = temp
        self.held = []

    def respond(self, path):
        if path.endswith(".zip"):
            for sums in self.temp.glob("brace-install-*/SHA256SUMS"):
                # Python opens files without FILE_SHARE_DELETE, so Remove-Item fails on it.
                self.held.append(open(sums, "rb"))
        return super().respond(path)

    def __exit__(self, *exc_info):
        super().__exit__(*exc_info)
        for handle in self.held:
            handle.close()


class TempCleanupFailureTest(InstallPs1Test):
    CLEANUP_WARNING = re.compile(
        r"warning: could not remove .*\\brace-install-[0-9a-f-]+; delete it by hand"
    )

    def held_server(self, releases):
        return TempFolderHeldServer(releases, NEW_VERSION, self.temp)

    def test_file_run_still_succeeds_with_a_warning(self):
        with self.held_server([release(NEW_VERSION)]) as server:
            result = self.run_file(server)
            self.assertEqual(len(server.held), 1, msg="the test did not hold the temp folder")

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(), "brace 0.2.0")
        lines = self.error_lines(result)
        self.assertEqual(len(lines), 1, msg=result.stderr)
        self.assertRegex(lines[0], self.CLEANUP_WARNING)
        self.assertNotIn("Exception", result.stderr)
        self.assertIn(f"Installed brace 0.2.0 to {self.installed}", result.stdout)

    def test_iex_run_still_succeeds_with_a_warning(self):
        with self.held_server([release(NEW_VERSION)]) as server:
            result = self.run_iex(server, command=CATCH_AND_EXIT_3)

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(), "brace 0.2.0")
        lines = self.error_lines(result)
        self.assertEqual(len(lines), 1, msg=result.stderr)
        self.assertRegex(lines[0], self.CLEANUP_WARNING)

    def test_failure_keeps_the_real_error_after_the_warning(self):
        tampered = release(NEW_VERSION).with_file(NEW_ASSET, b"tampered")
        with self.held_server([tampered]) as server:
            result = self.run_file(server)

        self.assertEqual(result.returncode, 1, msg=result.stdout)
        lines = self.error_lines(result)
        self.assertEqual(len(lines), 2, msg=result.stderr)
        self.assertTrue(lines[0].startswith(f"error: checksum mismatch for {NEW_ASSET}"), lines)
        self.assertRegex(lines[1], self.CLEANUP_WARNING)
        self.assertFalse(self.install_dir.exists())
        self.assertEqual(self.scratch_path(), (SCRATCH_PATH, winreg.REG_EXPAND_SZ))


class BracketPathMatrixTest(InstallPs1Test):
    """Brackets in TMP, BRACE_INSTALL_DIR and LOCALAPPDATA, run as a file and through iex.

    One test method per mode and place is generated below the class.
    """

    def bracket_setup(self, place):
        """The extra variables for `place`, the expected brace.exe and the temp folder in use."""
        temp = self.temp
        variables = {}
        installed = self.installed
        if place == "TMP":
            temp = self.root / "tmp [1] x"
            temp.mkdir()
            variables.update(TMP=str(temp), TEMP=str(temp))
        elif place == "BRACE_INSTALL_DIR":
            directory = self.root / "tools [x64]" / "bin"
            variables.update(BRACE_INSTALL_DIR=str(directory))
            installed = directory / "brace.exe"
        else:
            local_app_data = self.root / "user [1]" / "AppData" / "Local"
            local_app_data.mkdir(parents=True)
            variables.update(LOCALAPPDATA=str(local_app_data), BRACE_INSTALL_DIR=None)
            installed = local_app_data / "Programs" / "brace" / "bin" / "brace.exe"
        return variables, installed, temp

    def run_mode(self, mode, server, **variables):
        if mode == "file":
            return self.run_file(server, **variables)
        command = "try { {iex} } catch { [Console]::Error.WriteLine($_.Exception.Message); exit 1 }"
        return self.run_iex(server, command=command, **variables)

    def check_reinstall(self, mode, place):
        variables, installed, temp = self.bracket_setup(place)
        with serve_releases(OLD_VERSION, NEW_VERSION) as server:
            first = self.run_mode(mode, server, BRACE_VERSION=OLD_VERSION, **variables)
            self.assert_succeeded(first)
            self.assertEqual(self.run_installed(installed), "brace 0.1.0")
            second = self.run_mode(mode, server, **variables)

        self.assert_succeeded(second)
        self.assertEqual(self.run_installed(installed), "brace 0.2.0")
        self.assertEqual(sorted(entry.name for entry in installed.parent.iterdir()), ["brace.exe"])
        self.assertEqual(list(temp.iterdir()), [])
        expected_path = f"{SCRATCH_PATH};{installed.parent}"
        self.assertEqual(self.scratch_path(), (expected_path, winreg.REG_EXPAND_SZ))

    def check_checksum_mismatch(self, mode, place):
        tampered = release(NEW_VERSION).with_file(NEW_ASSET, b"tampered")
        variables, installed, temp = self.bracket_setup(place)
        with FakeReleaseServer([tampered], latest=NEW_VERSION) as server:
            result = self.run_mode(mode, server, **variables)

        self.assertEqual(result.returncode, 1, msg=result.stdout + result.stderr)
        errors = self.error_lines(result)
        self.assertEqual(len(errors), 1, msg=result.stderr)
        self.assertTrue(
            errors[0].startswith(f"error: checksum mismatch for {NEW_ASSET}: "), msg=result.stderr
        )
        self.assertFalse(installed.parent.exists())
        self.assertEqual(list(temp.iterdir()), [])
        self.assertEqual(self.scratch_path(), (SCRATCH_PATH, winreg.REG_EXPAND_SZ))


def _add_bracket_tests():
    for mode in ("file", "iex"):
        for place in ("TMP", "BRACE_INSTALL_DIR", "LOCALAPPDATA"):
            suffix = f"{place.lower()}_{mode}"
            setattr(
                BracketPathMatrixTest,
                f"test_reinstall_with_brackets_in_{suffix}",
                lambda self, mode=mode, place=place: self.check_reinstall(mode, place),
            )
            setattr(
                BracketPathMatrixTest,
                f"test_checksum_mismatch_with_brackets_in_{suffix}",
                lambda self, mode=mode, place=place: self.check_checksum_mismatch(mode, place),
            )


_add_bracket_tests()


class LargeArchiveTest(InstallPs1Test):
    """The download is held in memory before it is written, so a realistic size must work."""

    def large_release(self):
        # Stored, not deflated, so the zip is over 8 MB on the wire.
        top = release_assets.top_folder(NEW_VERSION, "Windows", "AMD64")
        buffer = io.BytesIO()
        with zipfile.ZipFile(buffer, "w", zipfile.ZIP_STORED) as archive:
            archive.writestr(f"{top}/bin/brace.exe", _stubs.binary(NEW_VERSION))
            archive.writestr(f"{top}/share/doc/brace/padding.bin", os.urandom(8 * 1024 * 1024))
        big = buffer.getvalue()
        self.assertGreater(len(big), 8 * 1024 * 1024)
        fake = release(NEW_VERSION).with_file(NEW_ASSET, big)
        files = dict(fake.files)
        del files[release_assets.SUMS_NAME]
        return with_sums(fake, sums_text(files))

    def test_file_run_installs_from_an_8_mb_archive(self):
        with FakeReleaseServer([self.large_release()], latest=NEW_VERSION) as server:
            result = self.run_file(server)

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(), "brace 0.2.0")
        self.assertEqual(self.leftover_install_folders(), [])

    def test_iex_run_installs_from_an_8_mb_archive(self):
        with FakeReleaseServer([self.large_release()], latest=NEW_VERSION) as server:
            result = self.run_iex(server)

        self.assert_succeeded(result)
        self.assertEqual(self.run_installed(), "brace 0.2.0")
        self.assertEqual(self.leftover_install_folders(), [])


class ErrorLinesFilterTest(unittest.TestCase):
    """error_lines drops pwsh's startup line only where pwsh prints it, so it hides no other line."""

    STARTUP = r'The specified drive root "C:\t\not-a-folder\" either does not exist, or it is not a folder.'
    INSTALLER = r"error: could not create the temporary folder C:\t\not-a-folder\brace-install-1: x"

    def error_lines(self, stderr):
        result = subprocess.CompletedProcess([], 1, stdout="", stderr=stderr)
        return InstallPs1Test.error_lines(self, result)

    def test_drops_the_startup_line_when_it_comes_first(self):
        self.assertEqual(self.error_lines(f"{self.STARTUP}\n{self.INSTALLER}\n"), [self.INSTALLER])

    def test_keeps_the_startup_text_when_it_comes_after_another_line(self):
        stderr = f"{self.INSTALLER}\n{self.STARTUP}\n"

        self.assertEqual(self.error_lines(stderr), [self.INSTALLER, self.STARTUP])

    def test_drops_only_one_of_two_startup_lines(self):
        stderr = f"{self.STARTUP}\n{self.STARTUP}\n{self.INSTALLER}\n"

        self.assertEqual(self.error_lines(stderr), [self.STARTUP, self.INSTALLER])

    def test_keeps_a_first_line_that_only_contains_the_startup_text(self):
        for line in (
            "New-Item: " + self.STARTUP,
            self.STARTUP + " Extra",
            'The specified drive root "C:\\t\\not-a-folder" either does not exist, or it is not a folder.',
        ):
            with self.subTest(line=line):
                self.assertEqual(self.error_lines(f"{line}\n{self.INSTALLER}\n"), [line, self.INSTALLER])

    def test_an_empty_stderr_gives_no_lines(self):
        self.assertEqual(self.error_lines(""), [])


class ScriptFileTest(unittest.TestCase):
    def test_sets_tls12_and_hides_progress_inside_the_entry_function(self):
        text = SCRIPT.read_text(encoding="ascii")
        entry = text[text.index("function Install-Brace {") :]

        self.assertIn("$callerProtocols -bor [Net.SecurityProtocolType]::Tls12", entry)
        self.assertIn("$ProgressPreference = 'SilentlyContinue'", entry)
        self.assertIn("Set-StrictMode -Version 3.0", entry)
        self.assertIn("Get-FileHash", text)

    def test_is_ascii_with_lf_line_endings(self):
        data = SCRIPT.read_bytes()

        self.assertTrue(data.isascii())
        self.assertNotIn(b"\r", data)

    def test_parses_and_holds_only_functions_and_the_final_call(self):
        command = (
            "$errors = $null; "
            "$ast = [System.Management.Automation.Language.Parser]::ParseFile("
            f"{ps_quote(str(SCRIPT))}, [ref]$null, [ref]$errors); "
            "$errors | ForEach-Object { 'parse error: ' + $_.Message }; "
            "$ast.EndBlock.Statements | ForEach-Object { "
            "$_.GetType().Name + ' ' + $_.Extent.Text.Split([char]10)[0] }"
        )

        result = subprocess.run(
            [POWERSHELL, "-NoProfile", "-NonInteractive", "-Command", command],
            capture_output=True,
            text=True,
            check=True,
        )

        statements = result.stdout.strip().splitlines()
        parse_errors = [line for line in statements if line.startswith("parse error")]
        self.assertEqual(parse_errors, [])
        self.assertEqual(statements[-1], "PipelineAst Install-Brace")
        for line in statements[:-1]:
            self.assertTrue(line.startswith("FunctionDefinitionAst function "), msg=line)

    def test_never_calls_invoke_expression(self):
        text = SCRIPT.read_text(encoding="ascii").lower()

        self.assertNotIn("invoke-expression", text)
        self.assertNotIn("| iex", text.replace("install.ps1 | iex", ""))


if __name__ == "__main__":
    unittest.main()
