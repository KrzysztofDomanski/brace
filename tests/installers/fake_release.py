"""A fake brace release on a local HTTP server, for the installer tests.

The server copies the URL layout of GitHub releases under
`<base_url>` = `http://127.0.0.1:<port>/KrzysztofDomanski/brace/releases`:

- `<base_url>/latest` answers 302 with `Location: <base_url>/tag/v<latest>`
- `<base_url>/tag/v<version>` answers 200
- `<base_url>/download/v<version>/<asset>` serves the asset

Point an installer at it with BRACE_DOWNLOAD_BASE=<base_url>.
"""

import hashlib
import io
import tarfile
import threading
import zipfile
from dataclasses import dataclass, replace
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from types import MappingProxyType

import release_assets

URL_PREFIX = f"/{release_assets.REPOSITORY}/releases"
README_TEXT = b"# brace\n\nThe README file shipped in every archive.\n"


def unix_stub(version):
    """A `brace` that prints `brace <version>` like the real one."""
    return f'#!/bin/sh\nprintf \'brace %s\\n\' "{version}"\n'.encode()


def sums_text(files):
    lines = (f"{hashlib.sha256(data).hexdigest()}  {name}\n" for name, data in sorted(files.items()))
    return "".join(lines).encode()


def tar_gz_archive(top, binary):
    buffer = io.BytesIO()
    with tarfile.open(fileobj=buffer, mode="w:gz") as archive:
        for folder in (top, f"{top}/bin", f"{top}/share", f"{top}/share/doc", f"{top}/share/doc/brace"):
            entry = tarfile.TarInfo(folder)
            entry.type = tarfile.DIRTYPE
            entry.mode = 0o755
            archive.addfile(entry)
        _add_tar_file(archive, f"{top}/bin/brace", binary, 0o755)
        _add_tar_file(archive, f"{top}/share/doc/brace/README.md", README_TEXT, 0o644)
    return buffer.getvalue()


def _add_tar_file(archive, name, data, mode):
    entry = tarfile.TarInfo(name)
    entry.size = len(data)
    entry.mode = mode
    archive.addfile(entry, io.BytesIO(data))


def zip_archive(top, binary_name, binary):
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w", zipfile.ZIP_DEFLATED) as archive:
        executable = zipfile.ZipInfo(f"{top}/bin/{binary_name}")
        executable.external_attr = 0o755 << 16
        archive.writestr(executable, binary)
        archive.writestr(f"{top}/share/doc/brace/README.md", README_TEXT)
    return buffer.getvalue()


@dataclass(frozen=True)
class FakeRelease:
    version: str
    files: MappingProxyType

    def with_file(self, name, data):
        """A copy where one file has other content and SHA256SUMS is left as it was."""
        files = dict(self.files)
        files[name] = data
        return replace(self, files=MappingProxyType(files))

    def without_sums_line(self, name):
        lines = self.files[release_assets.SUMS_NAME].decode().splitlines(keepends=True)
        kept = "".join(line for line in lines if not line.rstrip("\n").endswith(f"  {name}"))
        return self.with_file(release_assets.SUMS_NAME, kept.encode())


def make_release(version, windows_binary=None):
    """All five archives and SHA256SUMS.

    The Unix archives hold `unix_stub(version)`. The Windows zip holds
    `windows_binary` as `bin/brace.exe`; tests that never run it can leave it
    out and get the shell stub instead.
    """
    files = {}
    for system, cpu, extension in release_assets.ARCHIVES:
        top = release_assets.top_folder(version, system, cpu)
        name = release_assets.asset_name(version, system, cpu, extension)
        if system == "Windows":
            files[name] = zip_archive(top, "brace.exe", windows_binary or unix_stub(version))
        elif extension == ".zip":
            files[name] = zip_archive(top, "brace", unix_stub(version))
        else:
            files[name] = tar_gz_archive(top, unix_stub(version))
    files[release_assets.SUMS_NAME] = sums_text(files)
    return FakeRelease(version=version, files=MappingProxyType(files))


class FakeReleaseServer:
    """Serves releases on 127.0.0.1 from a background thread while the `with` block runs.

    `latest` is the version `<base_url>/latest` redirects to; None makes it
    answer 404, as GitHub does for a repository without releases. `requests`
    records the path of every request, in order.
    """

    def __init__(self, releases, latest):
        self.releases = {release.version: release for release in releases}
        self.latest = latest
        self.requests = []
        self._lock = threading.Lock()
        self._server = ThreadingHTTPServer(("127.0.0.1", 0), _handler_for(self))
        self._thread = threading.Thread(target=self._server.serve_forever, daemon=True)

    @property
    def base_url(self):
        host, port = self._server.server_address[:2]
        return f"http://{host}:{port}{URL_PREFIX}"

    def __enter__(self):
        self._thread.start()
        return self

    def __exit__(self, *exc_info):
        self._server.shutdown()
        self._server.server_close()
        self._thread.join()

    def record(self, path):
        with self._lock:
            self.requests.append(path)

    def respond(self, path):
        """(status, headers, body) for a request path."""
        if not path.startswith(URL_PREFIX + "/"):
            return 404, {}, b""
        parts = path[len(URL_PREFIX) + 1 :].split("/")
        if parts == ["latest"] and self.latest is not None:
            return 302, {"Location": f"{self.base_url}/tag/v{self.latest}"}, b""
        if len(parts) == 2 and parts[0] == "tag" and parts[1][1:] in self.releases:
            return 200, {"Content-Type": "text/html"}, b"<html></html>"
        if len(parts) == 3 and parts[0] == "download":
            release = self.releases.get(parts[1][1:]) if parts[1].startswith("v") else None
            if release is not None and parts[2] in release.files:
                return 200, {"Content-Type": "application/octet-stream"}, release.files[parts[2]]
        return 404, {}, b""


def _handler_for(server):
    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            self._answer(send_body=True)

        def do_HEAD(self):
            self._answer(send_body=False)

        def _answer(self, send_body):
            server.record(self.path)
            status, headers, body = server.respond(self.path)
            self.send_response(status)
            for key, value in headers.items():
                self.send_header(key, value)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            if send_body:
                self.wfile.write(body)

        def log_message(self, log_format, *args):
            """Keeps request lines out of the test output; `requests` records them instead."""

    return Handler
