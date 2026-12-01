import hashlib
import io
import tarfile
import unittest
import urllib.error
import urllib.request
import zipfile

import release_assets
from fake_release import FakeReleaseServer, make_release


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def fetch(url):
    """(status, headers, body) without following redirects."""
    opener = urllib.request.build_opener(_NoRedirect)
    try:
        with opener.open(url, timeout=10) as response:
            return response.status, response.headers, response.read()
    except urllib.error.HTTPError as error:
        return error.code, error.headers, error.read()


class FakeReleaseTest(unittest.TestCase):
    def test_sums_list_every_archive_with_its_digest(self):
        release = make_release("1.2.3")

        sums = release_assets.parse_sums(release.files["SHA256SUMS"].decode())

        self.assertEqual(sorted(sums), sorted(release_assets.asset_names("1.2.3")))
        for name, digest in sums.items():
            self.assertEqual(hashlib.sha256(release.files[name]).hexdigest(), digest)

    def test_tarball_holds_an_executable_stub_under_the_top_folder(self):
        release = make_release("1.2.3")

        data = release.files["brace-1.2.3-Linux-x86_64.tar.gz"]
        with tarfile.open(fileobj=io.BytesIO(data)) as archive:
            stub = archive.getmember("brace-1.2.3-Linux-x86_64/bin/brace")
            readme = archive.getmember("brace-1.2.3-Linux-x86_64/share/doc/brace/README.md")
            script = archive.extractfile(stub).read()

        self.assertEqual(stub.mode, 0o755)
        self.assertTrue(readme.isfile())
        self.assertIn(b"brace %s", script)
        self.assertIn(b'"1.2.3"', script)

    def test_windows_zip_holds_the_given_binary(self):
        release = make_release("1.2.3", windows_binary=b"MZ fake")

        data = release.files["brace-1.2.3-Windows-AMD64.zip"]
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            binary = archive.read("brace-1.2.3-Windows-AMD64/bin/brace.exe")

        self.assertEqual(binary, b"MZ fake")

    def test_with_file_keeps_the_old_sums(self):
        release = make_release("1.2.3")
        name = "brace-1.2.3-Darwin-arm64.tar.gz"

        tampered = release.with_file(name, b"other bytes")

        self.assertEqual(tampered.files["SHA256SUMS"], release.files["SHA256SUMS"])
        self.assertEqual(tampered.files[name], b"other bytes")

    def test_without_sums_line_drops_only_that_asset(self):
        release = make_release("1.2.3")
        name = "brace-1.2.3-Windows-AMD64.zip"

        sums = release_assets.parse_sums(release.without_sums_line(name).files["SHA256SUMS"].decode())

        self.assertNotIn(name, sums)
        self.assertEqual(len(sums), len(release_assets.ARCHIVES) - 1)


class FakeReleaseServerTest(unittest.TestCase):
    def test_latest_redirects_to_the_tag_page(self):
        with FakeReleaseServer([make_release("1.2.3")], latest="1.2.3") as server:
            status, headers, _ = fetch(f"{server.base_url}/latest")

        self.assertEqual(status, 302)
        self.assertEqual(headers["Location"], f"{server.base_url}/tag/v1.2.3")

    def test_latest_is_not_found_without_releases(self):
        with FakeReleaseServer([], latest=None) as server:
            status, _, _ = fetch(f"{server.base_url}/latest")

        self.assertEqual(status, 404)

    def test_serves_assets_under_the_download_path(self):
        release = make_release("1.2.3")
        with FakeReleaseServer([release], latest="1.2.3") as server:
            status, _, body = fetch(f"{server.base_url}/download/v1.2.3/SHA256SUMS")

        self.assertEqual(status, 200)
        self.assertEqual(body, release.files["SHA256SUMS"])

    def test_unknown_version_or_asset_is_not_found(self):
        with FakeReleaseServer([make_release("1.2.3")], latest="1.2.3") as server:
            statuses = [
                fetch(f"{server.base_url}/download/v9.9.9/SHA256SUMS")[0],
                fetch(f"{server.base_url}/download/v1.2.3/brace-1.2.3-Linux-aarch64.tar.gz")[0],
                fetch(f"{server.base_url}/download/1.2.3/SHA256SUMS")[0],
            ]

        self.assertEqual(statuses, [404, 404, 404])

    def test_records_every_request_path(self):
        with FakeReleaseServer([make_release("1.2.3")], latest="1.2.3") as server:
            fetch(f"{server.base_url}/latest")
            fetch(f"{server.base_url}/download/v1.2.3/SHA256SUMS")

        prefix = "/KrzysztofDomanski/brace/releases"
        self.assertEqual(server.requests, [f"{prefix}/latest", f"{prefix}/download/v1.2.3/SHA256SUMS"])


if __name__ == "__main__":
    unittest.main()
