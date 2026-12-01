"""Points the Homebrew formula and the Scoop manifest at a released version.

  python scripts/update_packages.py --version X.Y.Z [--tap PATH] [--bucket PATH] [--sums FILE]

--tap is a clone of homebrew-brace (Formula/brace.rb) and --bucket a clone of
scoop-brace (bucket/brace.json); give one or both. Only the version, URL and
hash fields change; every other byte stays as written. The digests come from
the release's SHA256SUMS, downloaded from GitHub unless --sums names a local
copy. The script never runs git: it prints the commands to review and push.
It reads no environment variables of its own; the download honours the
standard HTTPS_PROXY and NO_PROXY variables, as urllib does.
"""

import argparse
import json
import re
import sys
import urllib.error
import urllib.request
from dataclasses import dataclass
from pathlib import Path

import release_assets

FORMULA = "Formula/brace.rb"
MANIFEST = "bucket/brace.json"
FORMULA_TARGETS = (("Darwin", "arm64"), ("Linux", "x86_64"))
FORMULA_EXTENSION = ".tar.gz"
MANIFEST_TARGET = ("Windows", "AMD64", ".zip")
DOWNLOAD_TIMEOUT_SECONDS = 30
# A real SHA256SUMS is a few hundred bytes; a much larger body is not one.
MAX_SUMS_BYTES = 64 * 1024

# Fake version passed to release_assets so any_version() can swap it for VERSION_PATTERN.
_VERSION_MARKER = "VERSION"
_FORMULA_SHA256 = re.compile(r'(\s*sha256 ")' + release_assets.DIGEST_PATTERN + r'("\s*)')
_FORMULA_VERSION = re.compile(r'(\s*version ")' + release_assets.VERSION_PATTERN + r'("\s*)')
_FORMULA_NEXT_STANZA = re.compile(r"\s*(?:url|end)\b")
_SAFE_SHELL_WORD = re.compile(r"[A-Za-z0-9_./:-]+")


class PackageError(Exception):
    """A version, SHA256SUMS or package file that cannot be updated as asked."""


@dataclass(frozen=True)
class PackageFile:
    clone: Path
    relative: str
    original: str
    rewritten: str

    @property
    def path(self):
        return self.clone / self.relative

    @property
    def changed(self):
        return self.original != self.rewritten


def parse_args(argv):
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument(
        "--version", required=True, metavar="X.Y.Z", help="released version, without the v"
    )
    parser.add_argument(
        "--tap", type=Path, metavar="PATH", help="clone of homebrew-brace to update"
    )
    parser.add_argument(
        "--bucket", type=Path, metavar="PATH", help="clone of scoop-brace to update"
    )
    parser.add_argument(
        "--sums", type=Path, metavar="FILE", help="local SHA256SUMS to read instead of downloading"
    )
    args = parser.parse_args(argv)
    if args.tap is None and args.bucket is None:
        parser.error("give --tap, --bucket or both")
    return args


def load_sums(version, sums_file):
    text = download_sums(version) if sums_file is None else read_sums_file(sums_file)
    return release_assets.parse_sums(text)


def read_sums_file(path):
    # Windows reports a folder as "Permission denied", which sends the user the wrong way.
    if path.is_dir():
        raise PackageError(f"{path} is a folder; --sums must name a SHA256SUMS file")
    return read_utf8(path)


def read_utf8(path):
    # newline="" keeps every line ending as it is, so unchanged lines stay byte for byte.
    try:
        with open(path, encoding="utf-8", newline="") as file:
            return file.read()
    except UnicodeDecodeError as error:
        raise PackageError(f"{path} is not UTF-8 text") from error
    except OSError as error:
        raise PackageError(f"could not read {path}: {error.strerror}") from error


def download_sums(version):
    url = release_assets.download_url(version, release_assets.SUMS_NAME)
    try:
        with urllib.request.urlopen(url, timeout=DOWNLOAD_TIMEOUT_SECONDS) as response:
            final_url = response.geturl()
            body = response.read(MAX_SUMS_BYTES + 1)
    except urllib.error.HTTPError as error:
        raise PackageError(
            f"could not download {url}: {error}; check that v{version} is released, or pass --sums"
        ) from error
    except OSError as error:
        reason = getattr(error, "reason", error)
        raise PackageError(f"could not download {url}: {reason}") from error
    # urllib follows redirects to any scheme; the digests must not arrive over plain HTTP.
    if not final_url.startswith("https://"):
        raise PackageError(f"{url} redirected to {final_url}, which is not HTTPS")
    if len(body) > MAX_SUMS_BYTES:
        raise PackageError(
            f"{url} is larger than {MAX_SUMS_BYTES} bytes, so it is not a SHA256SUMS"
        )
    try:
        return body.decode("utf-8")
    except UnicodeDecodeError as error:
        raise PackageError(f"{url} is not UTF-8 text") from error


def required_digest(sums, name):
    digest = sums.get(name)
    if digest is None:
        raise PackageError(f"{release_assets.SUMS_NAME} has no line for {name}")
    if re.fullmatch(release_assets.DIGEST_PATTERN, digest) is None:
        raise PackageError(f"{release_assets.SUMS_NAME} has no valid SHA-256 digest for {name}")
    return digest


def any_version(text):
    """Regex source matching `text` with any X.Y.Z where it holds the version marker."""
    return re.escape(text).replace(_VERSION_MARKER, release_assets.VERSION_PATTERN)


def asset_url_pattern(system, cpu, extension):
    name = release_assets.asset_name(_VERSION_MARKER, system, cpu, extension)
    return any_version(release_assets.download_url(_VERSION_MARKER, name))


def replace_value(pattern, line, value):
    """Puts `value` between the two groups of `pattern`, which must match `line` whole."""
    match = pattern.fullmatch(line)
    return match.group(1) + value + match.group(2)


def rewrite_formula(text, version, sums):
    lines = text.splitlines(keepends=True)
    for system, cpu in FORMULA_TARGETS:
        asset = release_assets.asset_name(version, system, cpu, FORMULA_EXTENSION)
        digest = required_digest(sums, asset)
        url_line = formula_url_line(system, cpu)
        url_index, sha256_index = locate_url_and_sha256(lines, url_line, f"{system}-{cpu}")
        new_url = release_assets.download_url(version, asset)
        lines[url_index] = replace_value(url_line, lines[url_index], new_url)
        lines[sha256_index] = replace_value(_FORMULA_SHA256, lines[sha256_index], digest)

    version_lines = [index for index, line in enumerate(lines) if _FORMULA_VERSION.fullmatch(line)]
    if len(version_lines) > 1:
        raise PackageError(
            f"{FORMULA}: expected at most one version line, found {len(version_lines)}"
        )
    for index in version_lines:
        lines[index] = replace_value(_FORMULA_VERSION, lines[index], version)
    return "".join(lines)


def formula_url_line(system, cpu):
    return re.compile(r'(\s*url ")' + asset_url_pattern(system, cpu, FORMULA_EXTENSION) + r'("\s*)')


def locate_url_and_sha256(lines, url_line, target):
    """Indexes of the one url line for `target` and of the sha256 line in the same stanza."""
    shape_error = PackageError(
        f"{FORMULA}: expected one {target} url line followed by a sha256 line"
    )
    url_indexes = [index for index, line in enumerate(lines) if url_line.fullmatch(line)]
    if len(url_indexes) != 1:
        raise shape_error
    url_index = url_indexes[0]
    for index in range(url_index + 1, len(lines)):
        if _FORMULA_SHA256.fullmatch(lines[index]):
            return url_index, index
        if _FORMULA_NEXT_STANZA.match(lines[index]):
            break
    raise shape_error


def rewrite_manifest(text, version, sums):
    system, cpu, extension = MANIFEST_TARGET
    asset = release_assets.asset_name(version, system, cpu, extension)
    # The autoupdate block holds `$version` URLs and a `hash` object, so none of
    # these patterns can match inside it.
    fields = (
        ("version", release_assets.VERSION_PATTERN, version),
        (
            "url",
            asset_url_pattern(system, cpu, extension),
            release_assets.download_url(version, asset),
        ),
        ("hash", release_assets.DIGEST_PATTERN, required_digest(sums, asset)),
        (
            "extract_dir",
            any_version(release_assets.top_folder(_VERSION_MARKER, system, cpu)),
            release_assets.top_folder(version, system, cpu),
        ),
    )
    for key, value_pattern, value in fields:
        text = replace_json_string(text, key, value_pattern, value)
    check_manifest(text, {key: value for key, _, value in fields})
    return text


def replace_json_string(text, key, value_pattern, value):
    field = re.compile(f'("{key}":\\s*")' + value_pattern + '(")')
    found = len(field.findall(text))
    if found != 1:
        raise PackageError(
            f'{MANIFEST}: expected one "{key}" field holding a release value, found {found}'
        )
    return field.sub(lambda match: match.group(1) + value + match.group(2), text)


def check_manifest(text, expected):
    """Proves the rewritten fields are the ones Scoop reads, not look-alikes elsewhere."""
    try:
        manifest = json.loads(text)
    except ValueError as error:
        raise PackageError(f"{MANIFEST} is not valid JSON: {error}") from error
    try:
        architecture = manifest["architecture"]["64bit"]
        found = {
            "version": manifest["version"],
            "url": architecture["url"],
            "hash": architecture["hash"],
            "extract_dir": architecture["extract_dir"],
        }
    except (KeyError, TypeError) as error:
        raise PackageError(
            f"{MANIFEST} needs version and architecture.64bit url, hash and extract_dir"
        ) from error
    if found != expected:
        raise PackageError(
            f"{MANIFEST}: version, url, hash or extract_dir is not where Scoop reads it; "
            "compare the file with tests/packaging/fixtures/brace.json"
        )


def existing_package_path(clone, relative, option, repository):
    path = clone / relative
    if not path.is_file():
        raise PackageError(f"{path} not found; {option} must be a clone of {repository}")
    # A symlink could point the write at a file outside the clone.
    if not path.resolve().is_relative_to(clone.resolve()):
        raise PackageError(f"{path} leads outside {clone}; refusing to write there")
    return path


def plan_updates(args):
    """Every rewrite, done in memory, so a failure leaves all files untouched."""
    if not release_assets.is_version(args.version):
        raise PackageError(f"--version must look like 1.2.3, got {args.version}")
    targets = []
    if args.tap is not None:
        existing_package_path(args.tap, FORMULA, "--tap", "homebrew-brace")
        targets.append((args.tap, FORMULA, rewrite_formula))
    if args.bucket is not None:
        existing_package_path(args.bucket, MANIFEST, "--bucket", "scoop-brace")
        targets.append((args.bucket, MANIFEST, rewrite_manifest))

    sums = load_sums(args.version, args.sums)
    updates = []
    for clone, relative, rewrite in targets:
        original = read_utf8(clone / relative)
        rewritten = rewrite(original, args.version, sums)
        updates.append(PackageFile(clone, relative, original, rewritten))
    return updates


def write_updates(updates, version):
    for update in updates:
        if update.changed:
            with open(update.path, "w", encoding="utf-8", newline="\n") as file:
                file.write(update.rewritten)
            print(f"Updated {update.relative} in {update.clone}")
        else:
            print(f"{update.relative} is already at {version}")


def shell_path(path):
    """`path` as one word for PowerShell, Git Bash and POSIX shells alike.

    Forward slashes work in all three and in git, so no backslash needs escaping.
    Single quotes keep `$`, backticks and spaces literal in all three. A `'` inside
    has no escape both accept; it gets the POSIX `'\\''`, which PowerShell users
    must turn into `''`.
    """
    text = path.as_posix()
    if _SAFE_SHELL_WORD.fullmatch(text):
        return text
    return "'" + text.replace("'", "'\\''") + "'"


def print_review_commands(updates, version):
    clones = [shell_path(update.clone) for update in updates if update.changed]
    if not clones:
        return
    print("Review and push:")
    for clone in clones:
        print(f"  git -C {clone} diff")
        print(f'  git -C {clone} commit -am "brace {version}"')
        print(f"  git -C {clone} push")


def main(argv=None):
    args = parse_args(argv)
    try:
        updates = plan_updates(args)
    except (PackageError, release_assets.SumsError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    try:
        write_updates(updates, args.version)
    except OSError as error:
        print(f"error: could not write {error.filename}: {error.strerror}", file=sys.stderr)
        return 1
    print_review_commands(updates, args.version)
    return 0


if __name__ == "__main__":
    sys.exit(main())
