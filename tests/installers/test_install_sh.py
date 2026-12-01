"""End-to-end tests of install.sh against a fake release on a local HTTP server.

Every run gets a throw-away HOME, TMPDIR and environment, so the caller's home,
PATH and startup files are never read or touched.

BRACE_TEST_SHELLS lists the shells to run the installer under, separated by
spaces. The default is `dash bash` on Linux, plus `zsh` when it is installed,
and `sh bash zsh` on macOS. zsh runs under the name `sh`, so it emulates sh.
"""

import contextlib
import hashlib
import io
import os
import platform
import shutil
import shlex
import signal
import socket
import ssl
import subprocess
import tarfile
import tempfile
import threading
import time
import unittest
from dataclasses import dataclass
from pathlib import Path
from types import MappingProxyType

import release_assets
from fake_release import (
    FakeRelease,
    FakeReleaseServer,
    make_release,
    sums_text,
    tar_gz_archive,
    unix_stub,
)

ROOT = Path(__file__).resolve().parent.parent.parent
SCRIPT_PATH = ROOT / "install.sh"
SCRIPT = SCRIPT_PATH.read_bytes()
SYSTEM_PATH = "/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin"
URL_PREFIX = "/KrzysztofDomanski/brace/releases"
OLD = "0.1.0"
LATEST = "0.2.0"
RELEASES = (make_release(OLD), make_release(LATEST))
HOST_SYSTEM = platform.system()
HOST_CPU = platform.machine()
# Linux detection with a supported glibc, so a scenario behaves the same on a macOS host.
LINUX = {"BRACE_TEST_PLATFORM": "Linux-x86_64", "BRACE_TEST_GLIBC": "2.39"}
HOME_LINE = 'export PATH="$HOME/.local/bin:$PATH" # added by the brace installer'
FISH_LINE = 'fish_add_path --path "$HOME/.local/bin" # added by the brace installer'
FROM_SOURCE = "https://github.com/KrzysztofDomanski/brace#from-source"
NO_DOWNLOADER = "error: install.sh needs curl or wget; install one and run it again"
RETRY = "check the network connection and run the installer again"
SHELLS = []


@dataclass(frozen=True)
class Shell:
    name: str
    path: str

    def argv(self, *args):
        # zsh emulates sh only when started under that name, as `curl | sh` does on macOS.
        return ["sh" if self.name == "zsh" else self.name, *args]


@dataclass(frozen=True)
class Result:
    returncode: int
    stdout: str
    stderr: str

    @property
    def last_error(self):
        lines = self.stderr.splitlines()
        return lines[-1] if lines else ""


def default_shell_names():
    if HOST_SYSTEM == "Darwin":
        return ["sh", "bash", "zsh"]
    names = ["dash", "bash"]
    if shutil.which("zsh", path=SYSTEM_PATH):
        names.append("zsh")
    return names


def setUpModule():
    names = os.environ.get("BRACE_TEST_SHELLS", "").split() or default_shell_names()
    for name in names:
        path = shutil.which(name, path=SYSTEM_PATH)
        if path is None:
            raise RuntimeError(
                f"{name} not found in {SYSTEM_PATH}; install {name} or change BRACE_TEST_SHELLS"
            )
        SHELLS.append(Shell(name, path))


def host_asset(version):
    return release_assets.asset_name(version, HOST_SYSTEM, HOST_CPU, ".tar.gz")


def download_path(version, name):
    return f"{URL_PREFIX}/download/v{version}/{name}"


def closed_port_url():
    """A base URL on a port nothing listens on, so connecting to it fails."""
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    return f"http://127.0.0.1:{port}{URL_PREFIX}"


def installed_version(binary):
    completed = subprocess.run(
        [str(binary), "--version"],
        capture_output=True,
        text=True,
        env={"PATH": SYSTEM_PATH},
        check=False,
    )
    return completed.stdout.strip()


def fake_uname(system, cpu):
    return f'#!/bin/sh\ncase "$1" in -s) echo {system} ;; -m) echo {cpu} ;; *) exit 1 ;; esac\n'


def fake_sysctl(arm64):
    return f'#!/bin/sh\n[ "$*" = "-n hw.optional.arm64" ] && echo {arm64}\n'


def bsd_chmod():
    """A chmod that reads its arguments as macOS chmod does, then runs the real one.

    BSD chmod reads options only up to the mode, so a later -- is a file name that
    does not exist. GNU chmod skips it, which hid the difference on Linux.
    """
    real_chmod = shutil.which("chmod", path=SYSTEM_PATH)
    return (
        "#!/bin/sh\n"
        "mode_seen=\n"
        'for arg in "$@"; do\n'
        '    if [ -n "$mode_seen" ] && [ "$arg" = -- ]; then\n'
        "        echo 'chmod: --: No such file or directory' >&2\n"
        "        exit 1\n"
        "    fi\n"
        "    case $arg in -*) ;; *) mode_seen=1 ;; esac\n"
        "done\n"
        f'exec {shlex.quote(real_chmod)} "$@"\n'
    )


def release_with_binary(version, binary):
    """The release for `version` whose host archive holds `binary`, with SHA256SUMS to match."""
    files = {n: d for n, d in make_release(version).files.items() if n != release_assets.SUMS_NAME}
    files[host_asset(version)] = tar_gz_archive(host_top(version), binary)
    files[release_assets.SUMS_NAME] = sums_text(files)
    return FakeRelease(version=version, files=MappingProxyType(files))


def release_with_archive(version, archive=None, sums=None):
    """The release for `version` with `archive` as the host archive and SHA256SUMS to match.

    `sums` replaces the SHA256SUMS text when given.
    """
    release = next(release for release in RELEASES if release.version == version)
    files = {n: d for n, d in release.files.items() if n != release_assets.SUMS_NAME}
    if archive is not None:
        files[host_asset(version)] = archive
    files[release_assets.SUMS_NAME] = sums if sums is not None else sums_text(files)
    return FakeRelease(version=version, files=MappingProxyType(files))


def host_top(version):
    return release_assets.top_folder(version, HOST_SYSTEM, HOST_CPU)


def tar_gz(entries):
    """A .tar.gz from (name, kind, data) entries; kind is file, dir or symlink."""
    buffer = io.BytesIO()
    with tarfile.open(fileobj=buffer, mode="w:gz") as archive:
        for name, kind, data in entries:
            entry = tarfile.TarInfo(name)
            entry.mode = 0o755
            if kind == "dir":
                entry.type = tarfile.DIRTYPE
                archive.addfile(entry)
            elif kind == "symlink":
                entry.type = tarfile.SYMTYPE
                entry.linkname = data
                archive.addfile(entry)
            else:
                entry.size = len(data)
                archive.addfile(entry, io.BytesIO(data))
    return buffer.getvalue()


def wget_only_tools(box, leading=(), trailing=()):
    """A tool folder without curl. Its wget is the real one, or with `leading` or
    `trailing` given, a wrapper that adds them around the installer's arguments."""
    # macOS has no wget in the system folders; the runners get it from Homebrew.
    wget = shutil.which("wget", path=SYSTEM_PATH) or shutil.which("wget")
    if wget is None:
        raise AssertionError("install wget to run the install.sh tests")
    tools = box.tool_folder(without={"curl", "wget"})
    if not leading and not trailing:
        (tools / "wget").symlink_to(wget)
        return tools
    words = [shlex.quote(word) for word in (wget, *leading)]
    words += ['"$@"', *(shlex.quote(word) for word in trailing)]
    (tools / "wget").write_text(f"#!/bin/sh\nexec {' '.join(words)}\n", encoding="utf-8")
    (tools / "wget").chmod(0o755)
    return tools


def wait_for(condition, seconds=20):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if condition():
            return True
        time.sleep(0.05)
    return False


def make_certificate(folder):
    """A self-signed certificate for 127.0.0.1, as (certificate, key) paths."""
    openssl = shutil.which("openssl")
    if openssl is None:
        raise AssertionError("install openssl to run the install.sh https tests")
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


class RedirectServer(FakeReleaseServer):
    """Answers `<base>/latest` with `status` and `location`, which may hold `{base}`."""

    def __init__(self, releases, location, status=302):
        super().__init__(releases, latest=None)
        self.location = location
        self.status = status

    def respond(self, path):
        if path == f"{URL_PREFIX}/latest":
            location = self.location.format(base=self.base_url)
            return self.status, ({"Location": location} if location else {}), b""
        return super().respond(path)


class StallingServer(FakeReleaseServer):
    """Holds every archive request open until the server closes."""

    def __init__(self, releases, latest):
        super().__init__(releases, latest)
        self.closing = threading.Event()

    def respond(self, path):
        if path.endswith(".tar.gz"):
            self.closing.wait(30)
        return super().respond(path)

    def __exit__(self, *exc_info):
        self.closing.set()
        super().__exit__(*exc_info)


class TlsReleaseServer(FakeReleaseServer):
    """The fake release over https. With `target`, a mirror whose downloads all
    redirect to the same path under `target`.

    `location_name` and `value_prefix` spell the Location header of its
    redirects, so tests can send spellings that wget accepts.
    """

    def __init__(
        self,
        releases,
        latest,
        certificate,
        key,
        target=None,
        location_name="Location",
        value_prefix="",
    ):
        super().__init__(releases, latest)
        self.target = target
        self.location_name = location_name
        self.value_prefix = value_prefix
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(certificate, key)
        # FakeReleaseServer has no TLS option, so wrap its listening socket here.
        self._server.socket = context.wrap_socket(self._server.socket, server_side=True)

    @property
    def base_url(self):
        return "https" + super().base_url.removeprefix("http")

    def redirect(self, url):
        return 302, {self.location_name: self.value_prefix + url}, b""

    def respond(self, path):
        download_prefix = f"{URL_PREFIX}/download/"
        if self.target is not None and path.startswith(download_prefix):
            return self.redirect(self.target + path.removeprefix(URL_PREFIX))
        return super().respond(path)


class ArchiveOnlyRedirectServer(TlsReleaseServer):
    """Serves SHA256SUMS itself and redirects only the archives to `target`."""

    def respond(self, path):
        if path.endswith(".tar.gz"):
            return super().respond(path)
        return FakeReleaseServer.respond(self, path)


class LatestRedirectMirror(TlsReleaseServer):
    """Serves the downloads itself and redirects `<base>/latest` to OLD's tag under `target`."""

    def respond(self, path):
        if path == f"{URL_PREFIX}/latest":
            return self.redirect(f"{self.target}/tag/v{OLD}")
        return FakeReleaseServer.respond(self, path)


class Sandbox:
    """A throw-away home, temporary folder and environment for installer runs."""

    def __init__(self, root):
        self.root = root
        self.home = root / "home"
        self.tmp = root / "tmp"
        self.home.mkdir()
        self.tmp.mkdir()
        self.install_dir = self.home / ".local" / "bin"

    @property
    def binary(self):
        return self.install_dir / "brace"

    def environment(self, base_url, unset=(), **variables):
        environment = {
            "HOME": str(self.home),
            "TMPDIR": str(self.tmp),
            "SHELL": "/bin/bash",
            "PATH": SYSTEM_PATH,
            "BRACE_DOWNLOAD_BASE": base_url,
        }
        environment.update(variables)
        for name in unset:
            environment.pop(name, None)
        return environment

    def home_files(self):
        """Every file under HOME except the install folder, relative to HOME."""
        found = (path.relative_to(self.home) for path in self.home.rglob("*") if path.is_file())
        return sorted(str(path) for path in found if path.parts[:2] != (".local", "bin"))

    def tool_folder(self, without=(), fakes=None):
        """A folder of links to the system tools except `without`, plus fake tools."""
        folder = self.root / "tools"
        folder.mkdir()
        for directory in SYSTEM_PATH.split(":"):
            if not os.path.isdir(directory):
                continue
            for entry in sorted(os.scandir(directory), key=lambda e: e.name):
                link = folder / entry.name
                if entry.name not in without and not os.path.lexists(link):
                    link.symlink_to(entry.path)
        for name, text in (fakes or {}).items():
            tool = folder / name
            if os.path.lexists(tool):
                tool.unlink()
            tool.write_text(text, encoding="utf-8")
            tool.chmod(0o755)
        return folder

    def run(self, shell, base_url, script=SCRIPT, as_file=False, unset=(), **variables):
        if as_file:
            argv, stdin = shell.argv(str(SCRIPT_PATH)), b""
        else:
            argv, stdin = shell.argv("-s"), script
        completed = subprocess.run(
            argv,
            executable=shell.path,
            input=stdin,
            env=self.environment(base_url, unset, **variables),
            cwd=self.root,
            capture_output=True,
            timeout=120,
            check=False,
        )
        return Result(completed.returncode, completed.stdout.decode(), completed.stderr.decode())

    def start(self, shell, environment, output=subprocess.PIPE, **options):
        """Starts the installer reading the script from stdin, for tests that act while it runs."""
        return subprocess.Popen(
            shell.argv("-s"),
            executable=shell.path,
            stdin=subprocess.PIPE,
            stdout=output,
            stderr=output,
            env=environment,
            cwd=self.root,
            **options,
        )


class InstallerTestCase(unittest.TestCase):
    """Runs each scenario once per shell, in a fresh sandbox against a fresh server."""

    @contextlib.contextmanager
    def scenario(self, shell, releases=RELEASES, latest=LATEST, **labels):
        with (
            self.subTest(shell=shell.name, **labels),
            tempfile.TemporaryDirectory() as root,
            FakeReleaseServer(releases, latest=latest) as server,
        ):
            yield Sandbox(Path(root)), server

    def assert_installed(self, box, version):
        self.assertEqual(installed_version(box.binary), f"brace {version}")

    def assert_nothing_installed(self, box):
        self.assertFalse(box.binary.exists())
        self.assertEqual(list(box.tmp.iterdir()), [])


class HttpsTestCase(InstallerTestCase):
    """Runs against fake releases over TLS, with a throw-away certificate both downloaders trust."""

    @classmethod
    def setUpClass(cls):
        cls.certificates = tempfile.TemporaryDirectory()
        cls.certificate, cls.key = make_certificate(Path(cls.certificates.name))

    @classmethod
    def tearDownClass(cls):
        cls.certificates.cleanup()

    def trust(self, box, downloader, wget_trailing=()):
        """Variables that make the installer use `downloader` and trust the certificate."""
        if downloader == "curl":
            return {"CURL_CA_BUNDLE": str(self.certificate)}
        # install.sh runs wget with --no-config, so the certificate goes on its command line.
        leading = [f"--ca-certificate={self.certificate}"]
        return {"PATH": str(wget_only_tools(box, leading, wget_trailing))}


class InstallTest(InstallerTestCase):
    def test_installs_the_latest_release_into_the_default_folder(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_installed(box, LATEST)
                self.assertIn(f"Installed brace 0.2.0 to {box.binary}\n", result.stdout)
                self.assertEqual(list(box.tmp.iterdir()), [])
                expected_requests = [
                    f"{URL_PREFIX}/latest",
                    download_path(LATEST, "SHA256SUMS"),
                    download_path(LATEST, host_asset(LATEST)),
                ]
                self.assertEqual(server.requests, expected_requests)

    def test_runs_when_given_as_a_file(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                result = box.run(shell, server.base_url, as_file=True)

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_installed(box, LATEST)

    def test_names_the_download_base_and_warns_that_it_is_plain_http(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                result = box.run(shell, server.base_url + "/")

                self.assertIn(f"using downloads from {server.base_url}\n", result.stdout)
                expected = f"warning: {server.base_url} is plain http; use it only for tests\n"
                self.assertEqual(result.stderr, expected)

    def test_installs_into_brace_install_dir(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                install_dir = box.root / "opt dir" / "bin"

                result = box.run(shell, server.base_url, BRACE_INSTALL_DIR=str(install_dir))

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(installed_version(install_dir / "brace"), "brace 0.2.0")
                self.assertFalse(box.install_dir.exists())

    def test_replaces_an_older_copy_with_a_new_file(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                box.run(shell, server.base_url, BRACE_VERSION=OLD)
                old_inode = box.binary.stat().st_ino

                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_installed(box, LATEST)
                # A rename gives the path a new inode; copying over the old file would keep it.
                self.assertNotEqual(box.binary.stat().st_ino, old_inode)
                self.assertEqual(os.listdir(box.install_dir), ["brace"])

    def test_rejects_a_relative_install_dir(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                result = box.run(shell, server.base_url, BRACE_INSTALL_DIR="bin")

                self.assertEqual(result.returncode, 1)
                expected = "error: BRACE_INSTALL_DIR must be an absolute path, not 'bin'"
                self.assertEqual(result.last_error, expected)
                self.assertEqual(server.requests, [])


class VersionTest(InstallerTestCase):
    def test_installs_a_pinned_version_with_or_without_v(self):
        for requested in ("0.1.0", "v0.1.0"):
            for shell in SHELLS:
                with self.scenario(shell, version=requested) as (box, server):
                    result = box.run(shell, server.base_url, BRACE_VERSION=requested)

                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assert_installed(box, OLD)
                    self.assertNotIn(f"{URL_PREFIX}/latest", server.requests)

    def test_unknown_version_is_an_error(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                result = box.run(shell, server.base_url, BRACE_VERSION="9.9.9")

                self.assertEqual(result.returncode, 1)
                expected = (
                    f"error: brace 9.9.9 not found; see {server.base_url} for the released versions"
                )
                self.assertEqual(result.last_error, expected)
                self.assert_nothing_installed(box)

    def test_rejects_a_malformed_version_before_any_download(self):
        for requested in ("1.2", "v1.2.3.4", "1..2", "1.2.3; true", "vv1.2.3"):
            for shell in SHELLS:
                with self.scenario(shell, version=requested) as (box, server):
                    result = box.run(shell, server.base_url, BRACE_VERSION=requested)

                    self.assertEqual(result.returncode, 1)
                    expected = (
                        f"error: BRACE_VERSION must look like 1.2.3 or v1.2.3, not '{requested}'"
                    )
                    self.assertEqual(result.last_error, expected)
                    self.assertEqual(server.requests, [])

    def test_fails_when_there_is_no_latest_release(self):
        for shell in SHELLS:
            with self.scenario(shell, latest=None) as (box, server):
                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 1)
                expected = (
                    f"error: could not find the latest brace release at {server.base_url}/latest; "
                    "set BRACE_VERSION to pick one"
                )
                self.assertEqual(result.last_error, expected)
                self.assert_nothing_installed(box)


class VerificationTest(InstallerTestCase):
    def test_checksum_mismatch_installs_nothing(self):
        asset = host_asset(LATEST)
        release = RELEASES[1]
        tampered = release.with_file(asset, b"other bytes")
        expected_digest = hashlib.sha256(release.files[asset]).hexdigest()
        actual_digest = hashlib.sha256(b"other bytes").hexdigest()
        for shell in SHELLS:
            with self.scenario(shell, releases=[tampered]) as (box, server):
                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 1)
                expected = (
                    f"error: checksum mismatch for {asset}: "
                    f"expected {expected_digest}, got {actual_digest}; nothing was installed. "
                    "Run the installer again, and report it at "
                    "https://github.com/KrzysztofDomanski/brace/issues if it fails the same way"
                )
                self.assertEqual(result.last_error, expected)
                self.assert_nothing_installed(box)

    def test_missing_sums_line_installs_nothing(self):
        asset = host_asset(LATEST)
        release = RELEASES[1].without_sums_line(asset)
        for shell in SHELLS:
            with self.scenario(shell, releases=[release]) as (box, server):
                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 1)
                expected = f"error: SHA256SUMS has no valid SHA-256 digest for {asset}"
                self.assertEqual(result.last_error, expected)
                self.assert_nothing_installed(box)

    def test_network_failure_installs_nothing(self):
        # SYSTEM_PATH holds curl, which the installer prefers; wget has its own test.
        base_url = closed_port_url()
        for shell in SHELLS:
            with self.scenario(shell) as (box, _):
                result = box.run(shell, base_url, BRACE_VERSION=LATEST)

                self.assertEqual(result.returncode, 1)
                expected = (
                    f"error: could not download {base_url}/download/v0.2.0/SHA256SUMS "
                    f"(curl exit code 7); {RETRY}"
                )
                self.assertEqual(result.last_error, expected)
                self.assert_nothing_installed(box)


class PlatformTest(InstallerTestCase):
    def test_refuses_unsupported_machines_before_any_download(self):
        machines = {
            "Darwin-x86_64": "Darwin x86_64",
            "Linux-aarch64": "Linux arm64",
            "FreeBSD-amd64": "FreeBSD x86_64",
        }
        for platform_name, machine in machines.items():
            for shell in SHELLS:
                with self.scenario(shell, platform=platform_name) as (box, server):
                    result = box.run(shell, server.base_url, BRACE_TEST_PLATFORM=platform_name)

                    self.assertEqual(result.returncode, 1)
                    expected = (
                        f"error: no brace build for {machine}. Builds exist for Linux x86_64 "
                        f"(glibc 2.39+) and macOS arm64 (macOS 13+); see {FROM_SOURCE} "
                        "to build from source\n"
                    )
                    self.assertEqual(result.stderr, expected)
                    self.assertEqual(server.requests, [])

    def test_downloads_the_archive_named_for_each_target(self):
        targets = {"Linux": ("x86_64", LINUX), "Darwin": ("arm64", {})}
        for system, (cpu, variables) in targets.items():
            for shell in SHELLS:
                with self.scenario(shell, target=system) as (box, server):
                    platform_name = f"{system}-{cpu}"
                    environment = {**variables, "BRACE_TEST_PLATFORM": platform_name}

                    result = box.run(shell, server.base_url, **environment)

                    self.assertEqual(result.returncode, 0, result.stderr)
                    asset = release_assets.asset_name(LATEST, system, cpu, ".tar.gz")
                    self.assertEqual(server.requests[-1], download_path(LATEST, asset))

    def test_rosetta_shell_on_an_arm64_mac_gets_the_arm64_build(self):
        rosetta = {"uname": fake_uname("Darwin", "x86_64"), "sysctl": fake_sysctl(1)}
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                tools = box.tool_folder(fakes=rosetta)

                result = box.run(shell, server.base_url, PATH=str(tools))

                self.assertEqual(result.returncode, 0, result.stderr)
                asset = release_assets.asset_name(LATEST, "Darwin", "arm64", ".tar.gz")
                self.assertEqual(server.requests[-1], download_path(LATEST, asset))

    def test_refuses_an_intel_mac(self):
        intel_mac = {"uname": fake_uname("Darwin", "x86_64"), "sysctl": fake_sysctl(0)}
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                tools = box.tool_folder(fakes=intel_mac)

                result = box.run(shell, server.base_url, PATH=str(tools))

                self.assertEqual(result.returncode, 1)
                expected = "error: no brace build for Darwin x86_64. "
                self.assertTrue(result.last_error.startswith(expected), result.stderr)
                self.assertEqual(server.requests, [])

    def test_refuses_an_old_glibc_or_none_before_any_download(self):
        cases = {
            "2.35": "this system has glibc 2.35",
            "none": "this system has no glibc (musl?)",
        }
        for glibc, found in cases.items():
            for shell in SHELLS:
                with self.scenario(shell, glibc=glibc) as (box, server):
                    variables = {**LINUX, "BRACE_TEST_GLIBC": glibc}

                    result = box.run(shell, server.base_url, **variables)

                    self.assertEqual(result.returncode, 1)
                    expected = (
                        f"error: brace needs glibc 2.39 or newer, and {found}; "
                        f"see {FROM_SOURCE} to build from source\n"
                    )
                    self.assertEqual(result.stderr, expected)
                    self.assertEqual(server.requests, [])

    def test_accepts_glibc_2_39_and_newer(self):
        for glibc in ("2.39", "2.40", "3.0"):
            for shell in SHELLS:
                with self.scenario(shell, glibc=glibc) as (box, server):
                    variables = {**LINUX, "BRACE_TEST_GLIBC": glibc}

                    result = box.run(shell, server.base_url, **variables)

                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assert_installed(box, LATEST)


class PathTest(InstallerTestCase):
    def test_adds_one_line_to_the_login_shells_startup_file(self):
        cases = {
            "bash": ({"SHELL": "/bin/bash", **LINUX}, [".bashrc"], HOME_LINE),
            "bash on macOS": (
                {"SHELL": "/bin/bash", "BRACE_TEST_PLATFORM": "Darwin-arm64"},
                [".bash_profile", ".bashrc"],
                HOME_LINE,
            ),
            "zsh": (
                {"SHELL": "/usr/bin/zsh", "ZDOTDIR": "{home}/zdot"},
                ["zdot/.zshrc"],
                HOME_LINE,
            ),
            "fish": ({"SHELL": "/usr/bin/fish"}, [".config/fish/conf.d/brace.fish"], FISH_LINE),
            "other shell": ({"SHELL": "/bin/ksh"}, [".profile"], HOME_LINE),
        }
        for label, (variables, files, line) in cases.items():
            for shell in SHELLS:
                with self.scenario(shell, login_shell=label) as (box, server):
                    (box.home / "zdot").mkdir()
                    environment = {
                        name: value.format(home=box.home) for name, value in variables.items()
                    }

                    first = box.run(shell, server.base_url, **environment)
                    second = box.run(shell, server.base_url, **environment)

                    self.assertEqual(second.returncode, 0, second.stderr)
                    self.assertIn("Open a new terminal to use brace.\n", first.stdout)
                    self.assertEqual(box.home_files(), files)
                    for name in files:
                        self.assertEqual((box.home / name).read_text(encoding="utf-8"), line + "\n")

    def test_keeps_what_the_startup_file_already_holds(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                (box.home / ".bashrc").write_text("alias ll='ls -l'", encoding="utf-8")

                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 0, result.stderr)
                expected = f"alias ll='ls -l'\n{HOME_LINE}\n"
                self.assertEqual((box.home / ".bashrc").read_text(encoding="utf-8"), expected)

    def test_writes_a_folder_outside_home_as_an_absolute_path(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                install_dir = box.root / "opt dir"

                result = box.run(shell, server.base_url, BRACE_INSTALL_DIR=str(install_dir))

                self.assertEqual(result.returncode, 0, result.stderr)
                expected = f'export PATH="{install_dir}:$PATH" # added by the brace installer\n'
                self.assertEqual((box.home / ".bashrc").read_text(encoding="utf-8"), expected)

    def test_leaves_startup_files_alone_for_a_folder_a_shell_would_expand(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                install_dir = box.root / "price$HOME"

                result = box.run(shell, server.base_url, BRACE_INSTALL_DIR=str(install_dir))

                self.assertEqual(result.returncode, 0, result.stderr)
                expected = (
                    f"{install_dir} contains characters a shell would expand, so PATH was not "
                    "changed. Add it to PATH in your shell's startup file to use brace.\n"
                )
                self.assertIn(expected, result.stdout)
                self.assertEqual(box.home_files(), [])

    def test_touches_no_startup_file_when_the_folder_is_on_path(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                search_path = f"{box.install_dir}:{SYSTEM_PATH}"

                result = box.run(shell, server.base_url, PATH=search_path)

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn(f"{box.install_dir} is already on PATH\n", result.stdout)
                self.assertEqual(box.home_files(), [])

    def test_no_modify_path_prints_the_line_instead(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                result = box.run(shell, server.base_url, BRACE_NO_MODIFY_PATH="1")

                self.assertEqual(result.returncode, 0, result.stderr)
                expected = (
                    "BRACE_NO_MODIFY_PATH is set, so PATH was not changed. To use brace, add this "
                    f"line to your shell's startup file:\n    {HOME_LINE}\n"
                )
                self.assertIn(expected, result.stdout)
                self.assertEqual(box.home_files(), [])

    def test_fish_file_goes_under_xdg_config_home_when_it_is_set(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                config = box.home / "xdg"

                result = box.run(
                    shell, server.base_url, SHELL="/usr/bin/fish", XDG_CONFIG_HOME=str(config)
                )

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(box.home_files(), ["xdg/fish/conf.d/brace.fish"])
                fish_file = config / "fish" / "conf.d" / "brace.fish"
                self.assertEqual(fish_file.read_text(encoding="utf-8"), FISH_LINE + "\n")

    def test_names_the_startup_file_it_changed(self):
        cases = {
            "bash": ({"SHELL": "/bin/bash", **LINUX}, "{home}/.bashrc"),
            "bash on macOS": (
                {"SHELL": "/bin/bash", "BRACE_TEST_PLATFORM": "Darwin-arm64"},
                "{home}/.bashrc and {home}/.bash_profile",
            ),
            "other shell": ({"SHELL": "/bin/ksh"}, "{home}/.profile"),
        }
        for label, (variables, changed) in cases.items():
            for shell in SHELLS:
                with self.scenario(shell, login_shell=label) as (box, server):
                    result = box.run(shell, server.base_url, **variables)

                    self.assertEqual(result.returncode, 0, result.stderr)
                    files = changed.format(home=box.home)
                    self.assertIn(f"Added {box.install_dir} to PATH in {files}\n", result.stdout)


class ToolTest(InstallerTestCase):
    def test_uses_wget_when_curl_is_missing(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                tools = wget_only_tools(box)

                result = box.run(shell, server.base_url, PATH=str(tools))

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_installed(box, LATEST)
                self.assertEqual(server.requests[0], f"{URL_PREFIX}/latest")

    def test_fails_without_curl_or_wget(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                tools = box.tool_folder(without={"curl", "wget"})

                result = box.run(shell, server.base_url, PATH=str(tools))

                self.assertEqual(result.returncode, 1)
                self.assertEqual(result.last_error, NO_DOWNLOADER)
                self.assertEqual(server.requests, [])

    def test_uses_shasum_when_sha256sum_is_missing(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                tools = box.tool_folder(without={"sha256sum"})

                result = box.run(shell, server.base_url, PATH=str(tools))

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_installed(box, LATEST)

    def test_installs_with_a_chmod_that_reads_options_as_bsd_does(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                tools = box.tool_folder(fakes={"chmod": bsd_chmod()})

                result = box.run(shell, server.base_url, PATH=str(tools))

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_installed(box, LATEST)

    def test_installs_when_every_gnu_tool_stops_reading_options_at_the_first_operand(self):
        # POSIXLY_CORRECT makes GNU tools read options as BSD and busybox do, up to the first
        # operand only, so an option or -- after an operand fails on Linux as it would on macOS.
        # The startup file lacks a final newline, so the run reaches tail -c 1; the second run
        # reaches grep -Fqx on the line the first one wrote, and mv -f over the first binary.
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                (box.home / ".bashrc").write_text("alias ll='ls -l'", encoding="utf-8")

                first = box.run(shell, server.base_url, POSIXLY_CORRECT="1")
                second = box.run(shell, server.base_url, POSIXLY_CORRECT="1")

                # A tool that fails inside $(...) or a condition shows only on stderr.
                warning = f"warning: {server.base_url} is plain http; use it only for tests\n"
                self.assertEqual((first.returncode, first.stderr), (0, warning))
                self.assertEqual((second.returncode, second.stderr), (0, warning))
                self.assert_installed(box, LATEST)
                expected = f"alias ll='ls -l'\n{HOME_LINE}\n"
                self.assertEqual((box.home / ".bashrc").read_text(encoding="utf-8"), expected)


class NewBinaryCheckTest(InstallerTestCase):
    """The new binary runs before it replaces the old one, so a bad build keeps the old copy."""

    def check_old_copy_kept(self, binary, message):
        releases = [RELEASES[0], release_with_binary(LATEST, binary)]
        for shell in SHELLS:
            with self.scenario(shell, releases=releases) as (box, server):
                box.run(shell, server.base_url, BRACE_VERSION=OLD)
                old_inode = box.binary.stat().st_ino

                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 1)
                self.assertIn(message, result.last_error)
                self.assert_installed(box, OLD)
                self.assertEqual(box.binary.stat().st_ino, old_inode)
                self.assertEqual(os.listdir(box.install_dir), ["brace"])
                self.assertEqual(list(box.tmp.iterdir()), [])

    def test_binary_that_cannot_run_keeps_the_old_copy(self):
        broken = b"#!/bin/sh\necho 'cannot execute binary file' >&2\nexit 126\n"
        self.check_old_copy_kept(broken, "does not run on this machine")

    def test_binary_printing_the_wrong_version_keeps_the_old_copy(self):
        wrong = b"#!/bin/sh\necho 'brace 0.3.0'\n"
        self.check_old_copy_kept(wrong, "printed 'brace 0.3.0' instead of 'brace 0.2.0'")


class TruncatedDownloadTest(InstallerTestCase):
    def test_a_script_cut_short_runs_nothing(self):
        for fraction in (0.25, 0.5, 0.75, 0.99):
            cut = SCRIPT[: int(len(SCRIPT) * fraction)]
            for shell in SHELLS:
                with self.scenario(shell, fraction=fraction) as (box, server):
                    box.run(shell, server.base_url, script=cut)

                    self.assertEqual(server.requests, [])
                    self.assertFalse(box.binary.exists())
                    self.assertEqual(box.home_files(), [])


class StartupFileEdgeTest(InstallerTestCase):
    def test_adds_no_blank_line_after_a_file_that_ends_in_a_newline(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                (box.home / ".bashrc").write_text("alias ll='ls -l'\n", encoding="utf-8")

                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 0, result.stderr)
                expected = f"alias ll='ls -l'\n{HOME_LINE}\n"
                self.assertEqual((box.home / ".bashrc").read_text(encoding="utf-8"), expected)

    def test_writes_just_the_line_to_an_empty_startup_file(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                (box.home / ".bashrc").write_bytes(b"")

                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 0, result.stderr)
                written = (box.home / ".bashrc").read_text(encoding="utf-8")
                self.assertEqual(written, HOME_LINE + "\n")

    def test_keeps_a_file_that_already_holds_the_line_unchanged(self):
        # macOS terminals start bash as a login shell, which reads .bash_profile rather than
        # .bashrc, so there both files must hold the line.
        cases = {
            "Linux": (LINUX, [".bashrc"], "{home}/.bashrc"),
            "macOS": (
                {"BRACE_TEST_PLATFORM": "Darwin-arm64"},
                [".bash_profile", ".bashrc"],
                "{home}/.bashrc and {home}/.bash_profile",
            ),
        }
        text = f"# mine\n{HOME_LINE}\nalias ll='ls -l'".encode()
        for label, (variables, files, listed) in cases.items():
            for shell in SHELLS:
                with self.scenario(shell, platform=label) as (box, server):
                    for name in files:
                        (box.home / name).write_bytes(text)

                    result = box.run(shell, server.base_url, SHELL="/bin/bash", **variables)

                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(box.home_files(), files)
                    for name in files:
                        self.assertEqual((box.home / name).read_bytes(), text)
                    shown = listed.format(home=box.home)
                    self.assertIn(
                        f"{shown} already adds {box.install_dir} to PATH\n", result.stdout
                    )

    def test_on_macos_adds_the_line_only_to_the_bash_file_that_lacks_it(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                text = f"# mine\n{HOME_LINE}\nalias ll='ls -l'".encode()
                (box.home / ".bashrc").write_bytes(text)

                result = box.run(
                    shell, server.base_url, SHELL="/bin/bash", BRACE_TEST_PLATFORM="Darwin-arm64"
                )

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(box.home_files(), [".bash_profile", ".bashrc"])
                self.assertEqual((box.home / ".bashrc").read_bytes(), text)
                profile = (box.home / ".bash_profile").read_text(encoding="utf-8")
                self.assertEqual(profile, HOME_LINE + "\n")
                added = f"Added {box.install_dir} to PATH in {box.home}/.bash_profile\n"
                self.assertIn(added, result.stdout)

    def test_zsh_without_zdotdir_writes_the_zshrc_in_home(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                result = box.run(shell, server.base_url, SHELL="/bin/zsh")

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(box.home_files(), [".zshrc"])

    def test_fish_writes_under_xdg_config_home(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                config = box.root / "xdg"

                result = box.run(
                    shell, server.base_url, SHELL="/usr/bin/fish", XDG_CONFIG_HOME=str(config)
                )

                self.assertEqual(result.returncode, 0, result.stderr)
                written = (config / "fish" / "conf.d" / "brace.fish").read_text(encoding="utf-8")
                self.assertEqual(written, FISH_LINE + "\n")
                self.assertEqual(box.home_files(), [])

    def test_an_empty_shell_writes_the_profile(self):
        # Empty rather than unset, because bash fills in an unset SHELL from the user database.
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                result = box.run(shell, server.base_url, SHELL="")

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(box.home_files(), [".profile"])


class InstallFolderEdgeTest(InstallerTestCase):
    def test_a_read_only_install_folder_fails_and_keeps_the_old_copy(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                box.run(shell, server.base_url, BRACE_VERSION=OLD)
                startup = (box.home / ".bashrc").read_bytes()
                box.install_dir.chmod(0o555)
                try:
                    result = box.run(shell, server.base_url)
                finally:
                    box.install_dir.chmod(0o755)

                self.assertEqual(result.returncode, 1)
                expected = f"error: could not create a file in {box.install_dir}"
                self.assertEqual(result.last_error, expected)
                self.assert_installed(box, OLD)
                self.assertEqual(os.listdir(box.install_dir), ["brace"])
                self.assertEqual(list(box.tmp.iterdir()), [])
                self.assertEqual((box.home / ".bashrc").read_bytes(), startup)

    def test_an_install_folder_that_is_a_file_is_an_error(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                blocker = box.root / "not-a-folder"
                blocker.write_text("x", encoding="utf-8")

                result = box.run(shell, server.base_url, BRACE_INSTALL_DIR=str(blocker))

                self.assertEqual(result.returncode, 1)
                self.assertEqual(result.last_error, f"error: could not create {blocker}")
                self.assertEqual(blocker.read_text(encoding="utf-8"), "x")
                self.assertEqual(list(box.tmp.iterdir()), [])

    def test_drops_a_trailing_slash_from_the_install_dir(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                install_dir = box.root / "opt dir"

                result = box.run(shell, server.base_url, BRACE_INSTALL_DIR=f"{install_dir}/")

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn(f"Installed brace 0.2.0 to {install_dir}/brace\n", result.stdout)
                expected = f'export PATH="{install_dir}:$PATH" # added by the brace installer\n'
                self.assertEqual((box.home / ".bashrc").read_text(encoding="utf-8"), expected)

    def test_rejects_relative_install_dirs_of_every_shape(self):
        for requested in ("./bin", "../bin", "~/bin", "bin dir"):
            for shell in SHELLS:
                with self.scenario(shell, install_dir=requested) as (box, server):
                    result = box.run(shell, server.base_url, BRACE_INSTALL_DIR=requested)

                    self.assertEqual(result.returncode, 1)
                    expected = (
                        f"error: BRACE_INSTALL_DIR must be an absolute path, not '{requested}'"
                    )
                    self.assertEqual(result.last_error, expected)
                    self.assertEqual(server.requests, [])
                    self.assertEqual(sorted(os.listdir(box.root)), ["home", "tmp"])

    def test_an_unset_home_with_an_install_dir_on_path_installs(self):
        # The unset-HOME error names BRACE_INSTALL_DIR as a way out, so it has to be one.
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                install_dir = box.root / "bin"

                result = box.run(
                    shell,
                    server.base_url,
                    unset=("HOME",),
                    BRACE_INSTALL_DIR=str(install_dir),
                    PATH=f"{install_dir}:{SYSTEM_PATH}",
                )

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(installed_version(install_dir / "brace"), "brace 0.2.0")

    def test_an_unset_home_prints_the_path_line_instead_of_writing_it(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                install_dir = box.root / "bin"

                result = box.run(
                    shell, server.base_url, unset=("HOME",), BRACE_INSTALL_DIR=str(install_dir)
                )

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(installed_version(install_dir / "brace"), "brace 0.2.0")
                expected = (
                    "HOME is not set, so PATH was not changed. To use brace, add this line to "
                    f"your shell's startup file:\n"
                    f'    export PATH="{install_dir}:$PATH" # added by the brace installer\n'
                )
                self.assertIn(expected, result.stdout)
                self.assertEqual(box.home_files(), [])

    def test_does_not_follow_a_link_planted_at_the_staging_name(self):
        # A staging name built from the pid could be planted, since the pid is known once
        # the script starts.
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                victim = box.root / "victim"
                victim.write_text("keep me\n", encoding="utf-8")
                victim.chmod(0o600)
                box.install_dir.mkdir(parents=True)
                run = box.start(shell, box.environment(server.base_url))
                (box.install_dir / f".brace.new.{run.pid}").symlink_to(victim)

                _, stderr = run.communicate(SCRIPT, timeout=120)

                self.assertEqual(run.returncode, 0, stderr)
                self.assert_installed(box, LATEST)
                self.assertFalse(box.binary.is_symlink())
                self.assertEqual(victim.read_text(encoding="utf-8"), "keep me\n")
                self.assertEqual(victim.stat().st_mode & 0o777, 0o600)

    def test_concurrent_installs_into_one_folder_all_succeed(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                environment = box.environment(server.base_url, BRACE_NO_MODIFY_PATH="1")
                runs = [box.start(shell, environment) for _ in range(4)]

                outcomes = [run.communicate(SCRIPT, timeout=120) for run in runs]

                for run, (_, stderr) in zip(runs, outcomes):
                    self.assertEqual(run.returncode, 0, stderr)
                self.assert_installed(box, LATEST)
                self.assertEqual(os.listdir(box.install_dir), ["brace"])
                self.assertEqual(list(box.tmp.iterdir()), [])

    def test_leaves_a_brace_in_another_folder_on_path_alone(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                other = box.root / "other"
                other.mkdir()
                (other / "brace").write_text("#!/bin/sh\necho brace 0.0.1\n", encoding="utf-8")
                (other / "brace").chmod(0o755)
                search_path = f"{other}:{box.install_dir}:{SYSTEM_PATH}"

                result = box.run(shell, server.base_url, PATH=search_path)

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_installed(box, LATEST)
                self.assertEqual(installed_version(other / "brace"), "brace 0.0.1")
                self.assertIn(f"{box.install_dir} is already on PATH\n", result.stdout)
                self.assertEqual(box.home_files(), [])

    def test_puts_the_folder_before_a_brace_elsewhere_on_path(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                other = box.root / "other"
                other.mkdir()
                (other / "brace").write_text("#!/bin/sh\necho brace 0.0.1\n", encoding="utf-8")
                (other / "brace").chmod(0o755)

                result = box.run(shell, server.base_url, PATH=f"{other}:{SYSTEM_PATH}")

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_installed(box, LATEST)
                self.assertEqual(installed_version(other / "brace"), "brace 0.0.1")
                written = (box.home / ".bashrc").read_text(encoding="utf-8")
                self.assertEqual(written, HOME_LINE + "\n")

    def test_success_output_is_short_and_stderr_holds_only_the_http_warning(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertLessEqual(len(result.stdout.splitlines()), 5, result.stdout)
                expected = f"warning: {server.base_url} is plain http; use it only for tests\n"
                self.assertEqual(result.stderr, expected)


class DownloadBaseEdgeTest(InstallerTestCase):
    def test_rejects_bases_that_are_not_http_or_https(self):
        for base in ("ftp://example.com/releases", "file:///tmp/releases", "example.com/releases"):
            for shell in SHELLS:
                with self.scenario(shell, base=base) as (box, _):
                    result = box.run(shell, base)

                    self.assertEqual(result.returncode, 1)
                    expected = (
                        "error: BRACE_DOWNLOAD_BASE must start with https:// or http://, "
                        f"not '{base}'"
                    )
                    self.assertEqual(result.last_error, expected)
                    self.assert_nothing_installed(box)


class MissingArchiveTest(InstallerTestCase):
    def test_a_404_on_the_archive_installs_nothing(self):
        asset = host_asset(LATEST)
        files = {name: data for name, data in RELEASES[1].files.items() if name != asset}
        release = FakeRelease(version=LATEST, files=MappingProxyType(files))
        for shell in SHELLS:
            with self.scenario(shell, releases=[release]) as (box, server):
                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 1)
                expected = (
                    f"error: could not download {server.base_url}/download/v0.2.0/{asset}: "
                    f"the server answered with an HTTP error; {RETRY}"
                )
                self.assertEqual(result.last_error, expected)
                self.assert_nothing_installed(box)


class SumsFormatTest(InstallerTestCase):
    def release_with_sums(self, line_format):
        asset = host_asset(LATEST)
        digest = hashlib.sha256(RELEASES[1].files[asset]).hexdigest()
        text = line_format.format(
            digest=digest, upper=digest.upper(), short=digest[:63], asset=asset
        )
        return release_with_archive(LATEST, sums=text.encode())

    def test_refuses_sums_lines_not_in_the_release_format(self):
        asset = host_asset(LATEST)
        shapes = {
            "crlf": "{digest}  {asset}\r\n",
            "binary marker": "{digest} *{asset}\n",
            "upper-case digest": "{upper}  {asset}\n",
            "short digest": "{short}  {asset}\n",
            "longer name": "{digest}  x{asset}\n",
            "suffix": "{digest}  {asset}.sig\n",
        }
        for label, shape in shapes.items():
            release = self.release_with_sums(shape)
            for shell in SHELLS:
                with self.scenario(shell, releases=[release], shape=label) as (box, server):
                    result = box.run(shell, server.base_url)

                    self.assertEqual(result.returncode, 1)
                    expected = f"error: SHA256SUMS has no valid SHA-256 digest for {asset}"
                    self.assertEqual(result.last_error, expected)
                    self.assert_nothing_installed(box)
                    self.assertNotIn(download_path(LATEST, asset), server.requests)

    def test_refuses_two_lines_for_the_asset(self):
        asset = host_asset(LATEST)
        release = self.release_with_sums("{digest}  {asset}\n{digest}  {asset}\n")
        for shell in SHELLS:
            with self.scenario(shell, releases=[release]) as (box, server):
                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 1)
                expected = f"error: SHA256SUMS has more than one line for {asset}"
                self.assertEqual(result.last_error, expected)
                self.assert_nothing_installed(box)

    def test_finds_the_asset_line_among_others(self):
        release = self.release_with_sums("junk\n\n{digest}  {asset}\n" + "0" * 64 + "  other\n")
        for shell in SHELLS:
            with self.scenario(shell, releases=[release]) as (box, server):
                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_installed(box, LATEST)

    def test_fails_without_sha256sum_or_shasum(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                tools = box.tool_folder(without={"sha256sum", "shasum"})

                result = box.run(shell, server.base_url, PATH=str(tools))

                self.assertEqual(result.returncode, 1)
                expected = "error: install.sh needs sha256sum or shasum to check the download"
                self.assertEqual(result.last_error, expected)
                self.assert_nothing_installed(box)

    def test_wget_reports_a_mismatch_and_an_unknown_version(self):
        asset = host_asset(LATEST)
        tampered = RELEASES[1].with_file(asset, b"other bytes")
        for shell in SHELLS:
            with self.scenario(shell, releases=[tampered]) as (box, server):
                tools = wget_only_tools(box)

                mismatch = box.run(shell, server.base_url, PATH=str(tools))
                unknown = box.run(shell, server.base_url, PATH=str(tools), BRACE_VERSION="9.9.9")

                self.assertEqual(mismatch.returncode, 1)
                expected = f"error: checksum mismatch for {asset}: expected "
                self.assertTrue(mismatch.last_error.startswith(expected), mismatch.stderr)
                self.assertEqual(unknown.returncode, 1)
                expected = (
                    f"error: brace 9.9.9 not found; see {server.base_url} for the released versions"
                )
                self.assertEqual(unknown.last_error, expected)
                self.assert_nothing_installed(box)

    def test_wget_reports_a_network_failure(self):
        base_url = closed_port_url()
        for shell in SHELLS:
            with self.scenario(shell) as (box, _):
                tools = wget_only_tools(box)

                result = box.run(shell, base_url, PATH=str(tools), BRACE_VERSION=LATEST)

                self.assertEqual(result.returncode, 1)
                expected = (
                    f"error: could not download {base_url}/download/v0.2.0/SHA256SUMS "
                    f"(wget exit code 4); {RETRY}"
                )
                self.assertEqual(result.last_error, expected)
                self.assert_nothing_installed(box)

    def test_wget_shows_why_a_download_failed(self):
        base_url = closed_port_url()
        for shell in SHELLS:
            with self.scenario(shell) as (box, _):
                tools = wget_only_tools(box)

                result = box.run(shell, base_url, PATH=str(tools), BRACE_VERSION=LATEST)

                reason = result.stderr.splitlines()[-2]
                self.assertTrue(reason.startswith("wget: Connecting to 127.0.0.1:"), reason)
                self.assertTrue(reason.endswith("failed: Connection refused."), reason)

    # Text in the wget log can come from the server, so escape sequences in it
    # must not reach the terminal. This wget logs a valid request line, then an
    # error holding raw control characters, and fails as a DNS error does.
    def test_wget_error_reaches_the_terminal_without_control_characters(self):
        hostile_wget = (
            "#!/bin/sh\n"
            "log=\n"
            'for word; do [ "$previous" = -o ] && log=$word; previous=$word; done\n'
            "printf -- '--2026-01-01 00:00:00--  %s\\n' \"$previous\" > \"$log\"\n"
            "printf 'wget: unable to resolve host address "
            "\\033]0;pwned\\007evil\\033[2J\\r\\n' >> \"$log\"\n"
            "exit 4\n"
        )
        base_url = "https://127.0.0.1:9" + URL_PREFIX
        for shell in SHELLS:
            with self.scenario(shell) as (box, _):
                tools = box.tool_folder(without={"curl", "wget"}, fakes={"wget": hostile_wget})

                result = box.run(shell, base_url, PATH=str(tools), BRACE_VERSION=LATEST)

                self.assertEqual(result.returncode, 1)
                lines = result.stderr.splitlines()
                self.assertEqual(lines[-2], "wget: unable to resolve host address ]0;pwnedevil[2J")
                hidden = [c for c in result.stderr if ord(c) < 32 and c != "\n"]
                self.assertEqual(hidden, [], repr(result.stderr))
                expected = (
                    f"error: could not download {base_url}/download/v0.2.0/SHA256SUMS "
                    f"(wget exit code 4); {RETRY}"
                )
                self.assertEqual(result.last_error, expected)
                self.assert_nothing_installed(box)


class LatestRedirectTest(InstallerTestCase):
    @contextlib.contextmanager
    def redirect(self, shell, location, status=302, **labels):
        with (
            self.subTest(shell=shell.name, **labels),
            tempfile.TemporaryDirectory() as root,
            RedirectServer(RELEASES, location, status) as server,
        ):
            yield Sandbox(Path(root)), server

    def test_refuses_redirects_of_an_unexpected_shape(self):
        locations = {
            "no tag": "{base}/v0.2.0",
            "tag latest": "{base}/tag/latest",
            "query": "{base}/tag/v0.2.0?x=1",
            "trailing slash": "{base}/tag/v0.2.0/",
            "four parts": "{base}/tag/v0.2.0.1",
            "traversal": "{base}/tag/v0.2.0/../../x",
            "command": "{base}/tag/v$(touch${{IFS}}pwned)",
            "none": "",
            "huge": "{base}/tag/v" + "9" * 5000,
        }
        for label, location in locations.items():
            for shell in SHELLS:
                with self.redirect(shell, location, shape=label) as (box, server):
                    result = box.run(shell, server.base_url)

                    self.assertEqual(result.returncode, 1)
                    expected = (
                        f"error: could not find the latest brace release at {server.base_url}"
                        "/latest; set BRACE_VERSION to pick one"
                    )
                    self.assertEqual(result.last_error, expected)
                    self.assertEqual(server.requests, [f"{URL_PREFIX}/latest"])
                    self.assert_nothing_installed(box)
                    self.assertFalse((box.root / "pwned").exists())

    def test_refuses_a_200_instead_of_a_redirect(self):
        for shell in SHELLS:
            with self.redirect(shell, "", status=200) as (box, server):
                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 1)
                self.assertTrue(result.last_error.startswith("error: could not find the latest"))
                self.assert_nothing_installed(box)

    def test_accepts_a_relative_location(self):
        for shell in SHELLS:
            with self.redirect(shell, f"{URL_PREFIX}/tag/v{LATEST}") as (box, server):
                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_installed(box, LATEST)

    def test_takes_the_text_after_the_last_tag(self):
        for shell in SHELLS:
            with self.redirect(shell, "{base}/tag/x/tag/v" + OLD) as (box, server):
                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_installed(box, OLD)

    def test_wget_reads_and_checks_the_redirect(self):
        for shell in SHELLS:
            with self.redirect(shell, "{base}/tag/v" + OLD) as (box, server):
                tools = wget_only_tools(box)
                accepted = box.run(shell, server.base_url, PATH=str(tools))
                server.location = "{base}/tag/v" + OLD + "?x"

                refused = box.run(shell, server.base_url, PATH=str(tools))

                self.assertEqual(accepted.returncode, 0, accepted.stderr)
                self.assert_installed(box, OLD)
                self.assertEqual(refused.returncode, 1)
                self.assertTrue(refused.last_error.startswith("error: could not find the latest"))


class HostileVersionTest(InstallerTestCase):
    def test_rejects_hostile_pinned_versions_before_any_download(self):
        requested_versions = (
            "1.2.3\n",
            "../1.2.3",
            "1.2.3/../../x",
            "-1.2.3",
            " 1.2.3",
            "1.2.3 ",
            "$(touch pwned).1.2",
            "1.2.3`touch pwned`",
            "1.2.-3",
            "v",
        )
        for requested in requested_versions:
            for shell in SHELLS:
                with self.scenario(shell, version=requested) as (box, server):
                    result = box.run(shell, server.base_url, BRACE_VERSION=requested)

                    self.assertEqual(result.returncode, 1)
                    expected = "\nerror: BRACE_VERSION must look like 1.2.3 or v1.2.3, not '"
                    self.assertIn(expected, result.stderr)
                    self.assertEqual(server.requests, [])
                    self.assertFalse((box.root / "pwned").exists())

    def test_a_very_long_version_that_does_not_exist_is_a_clear_error(self):
        requested = "1" * 5000 + ".0.0"
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                result = box.run(shell, server.base_url, BRACE_VERSION=requested)

                self.assertEqual(result.returncode, 1)
                expected = f"error: brace {requested} not found"
                self.assertTrue(result.last_error.startswith(expected))
                self.assert_nothing_installed(box)


class ArchiveContentTest(InstallerTestCase):
    def assert_refused(self, archive, message):
        releases = [RELEASES[0], release_with_archive(LATEST, archive=archive)]
        for shell in SHELLS:
            with self.scenario(shell, releases=releases) as (box, server):
                box.run(shell, server.base_url, BRACE_VERSION=OLD)

                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 1)
                self.assertRegex(result.last_error, message)
                self.assert_installed(box, OLD)
                self.assertEqual(os.listdir(box.install_dir), ["brace"])
                self.assertEqual(list(box.tmp.iterdir()), [])

    def test_installs_only_bin_brace_from_an_archive_with_extra_files(self):
        top = host_top(LATEST)
        archive = tar_gz(
            [
                (top, "dir", None),
                (f"{top}/bin", "dir", None),
                (f"{top}/bin/brace", "file", unix_stub(LATEST)),
                (f"{top}/bin/brace-helper", "file", b"#!/bin/sh\n"),
                ("stray-file", "file", b"x"),
            ]
        )
        release = release_with_archive(LATEST, archive=archive)
        for shell in SHELLS:
            with self.scenario(shell, releases=[release]) as (box, server):
                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_installed(box, LATEST)
                self.assertEqual(os.listdir(box.install_dir), ["brace"])
                self.assertEqual(sorted(os.listdir(box.root)), ["home", "tmp"])

    def test_refuses_a_symlink_at_bin_brace(self):
        top = host_top(LATEST)
        archive = tar_gz(
            [
                (top, "dir", None),
                (f"{top}/bin", "dir", None),
                (f"{top}/bin/brace", "symlink", "/bin/sh"),
            ]
        )
        self.assert_refused(archive, rf"^error: \S+ does not contain {top}/bin/brace$")

    def test_refuses_a_folder_at_bin_brace(self):
        top = host_top(LATEST)
        archive = tar_gz([(top, "dir", None), (f"{top}/bin/brace", "dir", None)])
        self.assert_refused(archive, rf"^error: \S+ does not contain {top}/bin/brace$")

    def test_refuses_an_archive_with_another_top_folder(self):
        archive = tar_gz([(f"{host_top(OLD)}/bin/brace", "file", unix_stub(LATEST))])
        self.assert_refused(archive, rf"^error: \S+ does not contain {host_top(LATEST)}/bin/brace$")

    def test_refuses_an_archive_that_is_not_a_tar_gz(self):
        self.assert_refused(b"not an archive", r"^error: could not extract \S+\.tar\.gz$")


class RealDetectionTest(InstallerTestCase):
    def test_reads_the_glibc_version_from_getconf(self):
        cases = {
            "#!/bin/sh\necho 'glibc 2.35'\n": "this system has glibc 2.35;",
            "#!/bin/sh\nexit 1\n": "this system has no glibc (musl?);",
        }
        for getconf, found in cases.items():
            fakes = {"uname": fake_uname("Linux", "x86_64"), "getconf": getconf}
            for shell in SHELLS:
                with self.scenario(shell, found=found) as (box, server):
                    tools = box.tool_folder(fakes=fakes)

                    result = box.run(shell, server.base_url, PATH=str(tools))

                    self.assertEqual(result.returncode, 1)
                    self.assertIn(found, result.last_error)
                    self.assertEqual(server.requests, [])

    def test_refuses_linux_arm64_reported_by_uname(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                tools = box.tool_folder(fakes={"uname": fake_uname("Linux", "aarch64")})

                result = box.run(shell, server.base_url, PATH=str(tools))

                self.assertEqual(result.returncode, 1)
                expected = "error: no brace build for Linux arm64."
                self.assertTrue(result.last_error.startswith(expected), result.stderr)
                self.assertEqual(server.requests, [])


class InterruptTest(InstallerTestCase):
    def test_an_interrupted_download_leaves_no_temp_folder(self):
        for signal_number, status in ((signal.SIGINT, 130), (signal.SIGTERM, 143)):
            for shell in SHELLS:
                with (
                    self.subTest(shell=shell.name, signal=signal_number.name),
                    tempfile.TemporaryDirectory() as root,
                    StallingServer(RELEASES, LATEST) as server,
                ):
                    box = Sandbox(Path(root))
                    asset_path = download_path(LATEST, host_asset(LATEST))
                    run = box.start(
                        shell,
                        box.environment(server.base_url),
                        output=subprocess.DEVNULL,
                        start_new_session=True,
                    )
                    run.stdin.write(SCRIPT)
                    run.stdin.close()
                    self.assertTrue(wait_for(lambda: asset_path in server.requests))
                    self.assertNotEqual(list(box.tmp.iterdir()), [])

                    os.killpg(run.pid, signal_number)
                    returncode = run.wait(timeout=30)

                    self.assertEqual(returncode, status)
                    self.assertEqual(list(box.tmp.iterdir()), [])
                    self.assertFalse(box.binary.exists())


class HttpsRedirectTest(HttpsTestCase):
    """An https mirror may redirect downloads, but never to plain http."""

    @contextlib.contextmanager
    def mirror(self, shell, downloader, target_scheme):
        with (
            self.subTest(shell=shell.name, downloader=downloader),
            tempfile.TemporaryDirectory() as root,
            self.target_server(target_scheme) as target,
            TlsReleaseServer(
                RELEASES, LATEST, self.certificate, self.key, target=target.base_url
            ) as mirror,
        ):
            box = Sandbox(Path(root))
            yield box, mirror, target, self.trust(box, downloader)

    def target_server(self, scheme):
        if scheme == "https":
            return TlsReleaseServer(RELEASES, LATEST, self.certificate, self.key)
        return FakeReleaseServer(RELEASES, LATEST)

    def test_follows_a_redirect_to_another_https_server(self):
        for downloader in ("curl", "wget"):
            for shell in SHELLS:
                with self.mirror(shell, downloader, "https") as (box, mirror, target, variables):
                    result = box.run(shell, mirror.base_url, **variables)

                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assert_installed(box, LATEST)
                    self.assertEqual(target.requests[-1], download_path(LATEST, host_asset(LATEST)))

    def test_refuses_a_redirect_to_plain_http(self):
        for downloader in ("curl", "wget"):
            for shell in SHELLS:
                with self.mirror(shell, downloader, "http") as (box, mirror, target, variables):
                    result = box.run(shell, mirror.base_url, **variables)

                    self.assertEqual(result.returncode, 1)
                    expected = (
                        f"error: {mirror.base_url}/download/v0.2.0/SHA256SUMS redirected to an "
                        "address that is not https, so the download was refused"
                    )
                    self.assertEqual(result.last_error, expected)
                    self.assert_nothing_installed(box)
                    self.assertNotIn(download_path(LATEST, host_asset(LATEST)), target.requests)


class HttpsRedirectEdgeTest(HttpsTestCase):
    """Redirects off https that come later in a chain or only for the archive."""

    def test_refuses_plain_http_at_the_second_hop_of_a_redirect_chain(self):
        for downloader in ("curl", "wget"):
            for shell in SHELLS:
                with (
                    self.subTest(shell=shell.name, downloader=downloader),
                    tempfile.TemporaryDirectory() as root,
                    FakeReleaseServer(RELEASES, LATEST) as plain,
                    TlsReleaseServer(
                        RELEASES, LATEST, self.certificate, self.key, target=plain.base_url
                    ) as hop,
                    TlsReleaseServer(
                        RELEASES, LATEST, self.certificate, self.key, target=hop.base_url
                    ) as mirror,
                ):
                    box = Sandbox(Path(root))

                    result = box.run(shell, mirror.base_url, **self.trust(box, downloader))

                    self.assertEqual(result.returncode, 1)
                    expected = (
                        f"error: {mirror.base_url}/download/v0.2.0/SHA256SUMS redirected to an "
                        "address that is not https, so the download was refused"
                    )
                    self.assertEqual(result.last_error, expected)
                    self.assert_nothing_installed(box)
                    self.assertEqual(box.home_files(), [])

    def test_refuses_plain_http_when_only_the_archive_is_redirected(self):
        for downloader in ("curl", "wget"):
            for shell in SHELLS:
                with (
                    self.subTest(shell=shell.name, downloader=downloader),
                    tempfile.TemporaryDirectory() as root,
                    FakeReleaseServer(RELEASES, LATEST) as plain,
                    ArchiveOnlyRedirectServer(
                        RELEASES, LATEST, self.certificate, self.key, target=plain.base_url
                    ) as mirror,
                ):
                    box = Sandbox(Path(root))

                    result = box.run(shell, mirror.base_url, **self.trust(box, downloader))

                    self.assertEqual(result.returncode, 1)
                    asset = host_asset(LATEST)
                    expected = (
                        f"error: {mirror.base_url}/download/v0.2.0/{asset} redirected to an "
                        "address that is not https, so the download was refused"
                    )
                    self.assertEqual(result.last_error, expected)
                    self.assertIn(download_path(LATEST, "SHA256SUMS"), mirror.requests)
                    self.assert_nothing_installed(box)
                    self.assertEqual(box.home_files(), [])


class HttpsLocationSpellingTest(HttpsTestCase):
    """A redirect to plain http is refused however its Location header is spelled,
    and whatever a wgetrc says about logging.

    install.sh runs wget with --no-config, so the wgetrc tests guard against that
    option being dropped, not against the log parsing."""

    # (header name, text before the URL); wget follows every one of these.
    SPELLINGS = {
        "upper case": ("LOCATION", ""),
        "mixed case": ("LoCaTiOn", ""),
        "tab": ("Location", "\t"),
        "vertical tab": ("Location", "\x0b"),
        "form feed": ("Location", "\x0c"),
    }
    # Sends wget's log to /dev/null and silences it, so stderr stays empty.
    SILENCING_WGETRC = "logfile = /dev/null\nquiet = on\n"

    @contextlib.contextmanager
    def mirror_to_plain_http(self, mirror_class, **spelling):
        with (
            tempfile.TemporaryDirectory() as root,
            FakeReleaseServer(RELEASES, LATEST) as plain,
            mirror_class(
                RELEASES, LATEST, self.certificate, self.key, target=plain.base_url, **spelling
            ) as mirror,
        ):
            yield Sandbox(Path(root)), mirror

    def silencing_wgetrc(self, box):
        wgetrc = box.home / ".wgetrc"
        wgetrc.write_text(self.SILENCING_WGETRC, encoding="utf-8")
        return {"WGETRC": str(wgetrc)}

    def assert_download_refused(self, result, box, mirror):
        self.assertEqual(result.returncode, 1)
        expected = (
            f"error: {mirror.base_url}/download/v0.2.0/SHA256SUMS redirected to an address "
            "that is not https, so the download was refused"
        )
        self.assertEqual(result.last_error, expected)
        self.assert_nothing_installed(box)

    def assert_latest_refused(self, result, box, mirror):
        self.assertEqual(result.returncode, 1)
        expected = (
            f"error: {mirror.base_url}/latest redirected to an address that is not https, "
            "so the download was refused"
        )
        self.assertEqual(result.last_error, expected)
        self.assertEqual(mirror.requests, [f"{URL_PREFIX}/latest"])
        self.assert_nothing_installed(box)

    def test_refuses_a_download_redirected_to_http_however_location_is_spelled(self):
        for label, (name, prefix) in self.SPELLINGS.items():
            for downloader in ("curl", "wget"):
                for shell in SHELLS:
                    with (
                        self.subTest(shell=shell.name, downloader=downloader, spelling=label),
                        self.mirror_to_plain_http(
                            TlsReleaseServer, location_name=name, value_prefix=prefix
                        ) as (box, mirror),
                    ):
                        result = box.run(shell, mirror.base_url, **self.trust(box, downloader))

                        self.assert_download_refused(result, box, mirror)

    def test_refuses_a_latest_redirect_to_http_however_location_is_spelled(self):
        for label, (name, prefix) in self.SPELLINGS.items():
            for downloader in ("curl", "wget"):
                for shell in SHELLS:
                    with (
                        self.subTest(shell=shell.name, downloader=downloader, spelling=label),
                        self.mirror_to_plain_http(
                            LatestRedirectMirror, location_name=name, value_prefix=prefix
                        ) as (box, mirror),
                    ):
                        result = box.run(shell, mirror.base_url, **self.trust(box, downloader))

                        self.assert_latest_refused(result, box, mirror)

    def test_a_wgetrc_that_moves_the_log_does_not_hide_a_redirected_download(self):
        for shell in SHELLS:
            with (
                self.subTest(shell=shell.name),
                self.mirror_to_plain_http(TlsReleaseServer) as (box, mirror),
            ):
                variables = self.trust(box, "wget") | self.silencing_wgetrc(box)

                result = box.run(shell, mirror.base_url, **variables)

                self.assert_download_refused(result, box, mirror)

    def test_a_wgetrc_that_moves_the_log_does_not_hide_a_redirected_latest(self):
        for shell in SHELLS:
            with (
                self.subTest(shell=shell.name),
                self.mirror_to_plain_http(LatestRedirectMirror) as (box, mirror),
            ):
                variables = self.trust(box, "wget") | self.silencing_wgetrc(box)

                result = box.run(shell, mirror.base_url, **variables)

                self.assert_latest_refused(result, box, mirror)

    # A wget that writes no request lines leaves nothing to check, as if it were silenced.
    # wget2, busybox wget and GNU wget before 1.16 all behave this way.
    def test_refuses_a_wget_download_whose_log_names_no_request(self):
        for shell in SHELLS:
            with (
                self.subTest(shell=shell.name),
                tempfile.TemporaryDirectory() as root,
                TlsReleaseServer(RELEASES, LATEST, self.certificate, self.key) as mirror,
            ):
                box = Sandbox(Path(root))
                variables = self.trust(box, "wget", wget_trailing=["-o", "/dev/null"])

                result = box.run(shell, mirror.base_url, BRACE_VERSION=LATEST, **variables)

                self.assert_unlogged_wget_refused(
                    result, box, f"{mirror.base_url}/download/v0.2.0/SHA256SUMS"
                )

    def test_refuses_a_wget_latest_lookup_whose_log_names_no_request(self):
        for shell in SHELLS:
            with (
                self.subTest(shell=shell.name),
                tempfile.TemporaryDirectory() as root,
                TlsReleaseServer(RELEASES, LATEST, self.certificate, self.key) as mirror,
            ):
                box = Sandbox(Path(root))
                variables = self.trust(box, "wget", wget_trailing=["-o", "/dev/null"])

                result = box.run(shell, mirror.base_url, **variables)

                self.assert_unlogged_wget_refused(result, box, f"{mirror.base_url}/latest")
                downloads = [path for path in mirror.requests if "/download/" in path]
                self.assertEqual(downloads, [])

    def assert_unlogged_wget_refused(self, result, box, url):
        self.assertEqual(result.returncode, 1)
        expected = (
            f"error: wget did not log the addresses it fetched for {url}, so the download "
            "was refused; install curl, or GNU wget 1.16 or newer, and run the installer again"
        )
        self.assertEqual(result.last_error, expected)
        self.assert_nothing_installed(box)


class TrailingUrlRedirectServer(TlsReleaseServer):
    """Redirects downloads to `target` with a space and an https URL after the address,
    so a parser that takes the last word of a log line would see https."""

    def redirect(self, url):
        return 302, {"Location": url + " https://127.0.0.1/ok"}, b""


class DownloadCheckEdgeTest(HttpsTestCase):
    """Redirects to another https server, hostile wgetrc files, a locale that could change
    wget's log, and the https and TLS flags on every curl call."""

    # Each one tries to silence or move wget's log; install.sh must ignore all of them.
    HOSTILE_WGETRCS = {
        "verbose off": "verbose = off\n",
        "quiet on": "quiet = on\n",
        "logfile": "logfile = /dev/null\n",
    }

    def wgetrc(self, box, variable, text):
        path = box.root / "hostile.wgetrc"
        path.write_text(text, encoding="utf-8")
        return {variable: str(path)}

    def assert_download_refused(self, result, box, mirror, name="SHA256SUMS"):
        self.assertEqual(result.returncode, 1)
        expected = (
            f"error: {mirror.base_url}/download/v0.2.0/{name} redirected to an address "
            "that is not https, so the download was refused"
        )
        self.assertEqual(result.last_error, expected)
        self.assert_nothing_installed(box)

    def test_follows_a_latest_redirect_to_another_https_server(self):
        for downloader in ("curl", "wget"):
            for shell in SHELLS:
                with (
                    self.subTest(shell=shell.name, downloader=downloader),
                    tempfile.TemporaryDirectory() as root,
                    TlsReleaseServer(RELEASES, LATEST, self.certificate, self.key) as target,
                    LatestRedirectMirror(
                        RELEASES, LATEST, self.certificate, self.key, target=target.base_url
                    ) as mirror,
                ):
                    box = Sandbox(Path(root))

                    result = box.run(shell, mirror.base_url, **self.trust(box, downloader))

                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assert_installed(box, OLD)
                    self.assertIn(download_path(OLD, host_asset(OLD)), mirror.requests)

    def test_a_wgetrc_from_either_variable_cannot_hide_a_redirect_to_http(self):
        for variable in ("WGETRC", "SYSTEM_WGETRC"):
            for label, text in self.HOSTILE_WGETRCS.items():
                for shell in SHELLS:
                    with (
                        self.subTest(shell=shell.name, variable=variable, wgetrc=label),
                        tempfile.TemporaryDirectory() as root,
                        FakeReleaseServer(RELEASES, LATEST) as plain,
                        TlsReleaseServer(
                            RELEASES, LATEST, self.certificate, self.key, target=plain.base_url
                        ) as mirror,
                    ):
                        box = Sandbox(Path(root))
                        variables = self.trust(box, "wget") | self.wgetrc(box, variable, text)

                        result = box.run(shell, mirror.base_url, **variables)

                        self.assert_download_refused(result, box, mirror)

    def test_a_hostile_wgetrc_does_not_break_a_normal_https_install(self):
        hostile = "".join(self.HOSTILE_WGETRCS.values())
        for variable in ("WGETRC", "SYSTEM_WGETRC"):
            for shell in SHELLS:
                with (
                    self.subTest(shell=shell.name, variable=variable),
                    tempfile.TemporaryDirectory() as root,
                    TlsReleaseServer(RELEASES, LATEST, self.certificate, self.key) as mirror,
                ):
                    box = Sandbox(Path(root))
                    variables = self.trust(box, "wget") | self.wgetrc(box, variable, hostile)

                    result = box.run(shell, mirror.base_url, **variables)

                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assert_installed(box, LATEST)

    def test_refuses_an_http_redirect_followed_by_an_https_word(self):
        for downloader in ("curl", "wget"):
            for shell in SHELLS:
                with (
                    self.subTest(shell=shell.name, downloader=downloader),
                    tempfile.TemporaryDirectory() as root,
                    FakeReleaseServer(RELEASES, LATEST) as plain,
                    TrailingUrlRedirectServer(
                        RELEASES, LATEST, self.certificate, self.key, target=plain.base_url
                    ) as mirror,
                ):
                    box = Sandbox(Path(root))

                    result = box.run(shell, mirror.base_url, **self.trust(box, downloader))

                    self.assert_download_refused(result, box, mirror)

    def test_every_curl_call_is_https_only_with_tls_1_2(self):
        curl = shutil.which("curl", path=SYSTEM_PATH)
        for shell in SHELLS:
            with (
                self.subTest(shell=shell.name),
                tempfile.TemporaryDirectory() as root,
                TlsReleaseServer(RELEASES, LATEST, self.certificate, self.key) as mirror,
            ):
                box = Sandbox(Path(root))
                calls = box.root / "curl-calls"
                recorder = (
                    f'#!/bin/sh\nprintf "%s\\n" "$*" >>{shlex.quote(str(calls))}\n'
                    f'exec {shlex.quote(curl)} "$@"\n'
                )
                tools = box.tool_folder(without={"curl", "wget"}, fakes={"curl": recorder})

                result = box.run(
                    shell, mirror.base_url, PATH=str(tools), **self.trust(box, "curl")
                )

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_installed(box, LATEST)
                lines = calls.read_text(encoding="utf-8").splitlines()
                # The latest probe, SHA256SUMS and the archive.
                self.assertEqual(len(lines), 3)
                for line in lines:
                    self.assertTrue(line.startswith("--proto =https --tlsv1.2 "), line)

    def test_wget_check_holds_in_another_locale_and_time_zone(self):
        # wget writes the request line with a fixed, untranslated date format.
        odd = {"LC_ALL": "de_DE.UTF-8", "LANGUAGE": "de", "TZ": "Pacific/Kiritimati"}
        for shell in SHELLS:
            with (
                self.subTest(shell=shell.name),
                tempfile.TemporaryDirectory() as root,
                FakeReleaseServer(RELEASES, LATEST) as plain,
                TlsReleaseServer(RELEASES, LATEST, self.certificate, self.key) as good,
                TlsReleaseServer(
                    RELEASES, LATEST, self.certificate, self.key, target=plain.base_url
                ) as bad,
            ):
                box = Sandbox(Path(root))
                variables = self.trust(box, "wget") | odd

                installed = box.run(shell, good.base_url, **variables)
                self.assertEqual(installed.returncode, 0, installed.stderr)
                self.assert_installed(box, LATEST)
                box.binary.unlink()

                refused = box.run(shell, bad.base_url, **variables)

                self.assert_download_refused(refused, box, bad)


class HomeLinkAndTimeoutEdgeTest(InstallerTestCase):
    """An empty or unset HOME, a brace that is a link, the umask, and how long failed
    downloads take."""

    def test_an_unset_home_without_an_install_dir_names_both_ways_out(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                result = box.run(shell, server.base_url, unset=("HOME",))

                self.assertEqual(result.returncode, 1)
                expected = (
                    "error: HOME is not set; set HOME, or set BRACE_INSTALL_DIR to the folder "
                    "to install to"
                )
                self.assertEqual(result.stderr, expected + "\n")
                self.assertEqual(server.requests, [])
                self.assertEqual(list(box.tmp.iterdir()), [])

    def test_an_empty_home_behaves_like_an_unset_one(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                install_dir = box.root / "bin"

                result = box.run(
                    shell, server.base_url, HOME="", BRACE_INSTALL_DIR=str(install_dir)
                )

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(installed_version(install_dir / "brace"), "brace 0.2.0")
                self.assertIn("HOME is not set, so PATH was not changed.", result.stdout)
                self.assertEqual(box.home_files(), [])

    def test_an_unset_home_prints_the_fish_line_for_fish(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                install_dir = box.root / "bin"

                result = box.run(
                    shell,
                    server.base_url,
                    unset=("HOME",),
                    BRACE_INSTALL_DIR=str(install_dir),
                    SHELL="/usr/bin/fish",
                )

                self.assertEqual(result.returncode, 0, result.stderr)
                line = f'    fish_add_path --path "{install_dir}" # added by the brace installer\n'
                self.assertIn(line, result.stdout)
                self.assertEqual(box.home_files(), [])

    def test_replaces_a_brace_that_is_a_link_without_touching_its_target(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                victim = box.root / "victim"
                victim.write_text("keep me\n", encoding="utf-8")
                victim.chmod(0o600)
                box.install_dir.mkdir(parents=True)
                box.binary.symlink_to(victim)

                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertFalse(box.binary.is_symlink())
                self.assert_installed(box, LATEST)
                self.assertEqual(victim.read_text(encoding="utf-8"), "keep me\n")
                self.assertEqual(victim.stat().st_mode & 0o777, 0o600)
                self.assertEqual(os.listdir(box.install_dir), ["brace"])

    def test_installed_brace_is_mode_755_whatever_the_umask(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                script = b"umask 077\n" + SCRIPT

                result = box.run(shell, server.base_url, script=script)

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(box.binary.stat().st_mode & 0o777, 0o755)

    def test_a_refused_connection_fails_fast_with_either_downloader(self):
        # --tries=3 and --retry 2 must not turn a refused connection into a long wait.
        base_url = closed_port_url()
        for downloader in ("curl", "wget"):
            for shell in SHELLS:
                with self.scenario(shell, downloader=downloader) as (box, _):
                    variables = {"BRACE_VERSION": LATEST}
                    if downloader == "wget":
                        variables["PATH"] = str(wget_only_tools(box))
                    started = time.monotonic()

                    result = box.run(shell, base_url, **variables)

                    self.assertEqual(result.returncode, 1)
                    self.assertIn(f"({downloader} exit code", result.last_error)
                    self.assertLess(time.monotonic() - started, 15)
                    self.assert_nothing_installed(box)

    def test_a_404_with_wget_is_not_retried(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                tools = wget_only_tools(box)

                result = box.run(shell, server.base_url, PATH=str(tools), BRACE_VERSION="9.9.9")

                self.assertEqual(result.returncode, 1)
                sums = download_path("9.9.9", "SHA256SUMS")
                self.assertEqual(server.requests.count(sums), 1)


class TempFolderTest(InstallerTestCase):
    def test_a_tmpdir_that_cannot_hold_a_folder_names_tmpdir_and_downloads_nothing(self):
        # The README says the error names the variable to set to a writable folder.
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                missing = box.root / "no-such-folder"

                result = box.run(shell, server.base_url, TMPDIR=str(missing))

                self.assertEqual(result.returncode, 1)
                expected = (
                    f"error: could not create a temporary folder in {missing}; "
                    "set TMPDIR to a writable folder"
                )
                self.assertEqual(result.last_error, expected)
                self.assertEqual(server.requests, [])
                self.assertFalse(box.binary.exists())
                self.assertFalse(missing.exists())

    def test_the_temporary_folder_is_removed_after_an_install(self):
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                result = box.run(shell, server.base_url)

                self.assertEqual(result.returncode, 0, result.stderr)
                self.assert_installed(box, LATEST)
                self.assertEqual(list(box.tmp.iterdir()), [])


class TruncationEveryLineTest(InstallerTestCase):
    def test_a_script_cut_at_any_line_runs_nothing(self):
        last_line = SCRIPT.rstrip(b"\n").rfind(b"\n") + 1
        cuts = {offset for offset, byte in enumerate(SCRIPT[:last_line]) if byte == ord("\n")}
        cuts |= {cut + 1 for cut in cuts} | set(range(0, last_line, 97))
        for shell in SHELLS:
            with self.scenario(shell) as (box, server):
                for cut in sorted(cuts):
                    box.run(shell, server.base_url, script=SCRIPT[:cut])

                self.assertEqual(server.requests, [])
                self.assertFalse(box.binary.exists())
                self.assertEqual(box.home_files(), [])
                self.assertEqual(list(box.tmp.iterdir()), [])


if __name__ == "__main__":
    unittest.main()
