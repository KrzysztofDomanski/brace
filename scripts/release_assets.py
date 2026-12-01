"""Names and URLs of brace's release assets, and the SHA256SUMS parser.

The release workflow and cmake/Packaging.cmake decide these names. The
package updater and the installer test harness read them from here, so a
change to the asset names is made in one place on the Python side.
"""

import re

REPOSITORY = "KrzysztofDomanski/brace"
RELEASES_URL = f"https://github.com/{REPOSITORY}/releases"
SUMS_NAME = "SHA256SUMS"

# (system, cpu, archive extension) for each archive CPack writes on a release.
ARCHIVES = (
    ("Linux", "x86_64", ".tar.gz"),
    ("Linux", "x86_64", ".zip"),
    ("Darwin", "arm64", ".tar.gz"),
    ("Darwin", "arm64", ".zip"),
    ("Windows", "AMD64", ".zip"),
)

VERSION_PATTERN = r"[0-9]+\.[0-9]+\.[0-9]+"
DIGEST_PATTERN = r"[0-9a-f]{64}"

_VERSION = re.compile(VERSION_PATTERN)
_SUMS_LINE = re.compile(f"({DIGEST_PATTERN})  ([A-Za-z0-9._-]+)")


class SumsError(ValueError):
    """SHA256SUMS text that does not have the release workflow's format."""


def is_version(text):
    return _VERSION.fullmatch(text) is not None


def top_folder(version, system, cpu):
    """The single folder at the top of every archive, also its name without extension."""
    return f"brace-{version}-{system}-{cpu}"


def asset_name(version, system, cpu, extension):
    return top_folder(version, system, cpu) + extension


def asset_names(version):
    return [asset_name(version, *archive) for archive in ARCHIVES]


def download_url(version, name, releases_url=RELEASES_URL):
    return f"{releases_url}/download/v{version}/{name}"


def parse_sums(text):
    """Maps file name to lowercase hex digest.

    Accepts only `sha256sum` text-mode lines: 64 lowercase hex digits, two
    spaces, a plain file name. Anything else raises SumsError naming the line,
    because the names and digests end up in URLs and package files.
    """
    digests = {}
    for number, line in enumerate(text.splitlines(), start=1):
        if not line:
            continue
        match = _SUMS_LINE.fullmatch(line)
        if match is None:
            raise SumsError(f"line {number} of {SUMS_NAME} is not `<sha256>  <file name>`")
        digest, name = match.groups()
        if name in digests:
            raise SumsError(f"{SUMS_NAME} lists {name} twice")
        digests[name] = digest
    return digests
