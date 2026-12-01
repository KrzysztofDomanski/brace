#!/bin/sh
# Installs the brace command line tool from a GitHub release.
#
#   curl -fsSL https://raw.githubusercontent.com/KrzysztofDomanski/brace/main/install.sh | sh
#
# It downloads the release archive for this machine (Linux x86_64 with glibc
# 2.39 or newer, or macOS arm64), checks it against the release's SHA256SUMS,
# installs `brace` and, if needed, adds the install folder to PATH in your
# shell's startup file. It needs no root.
#
# Environment variables, set for sh rather than curl:
#   curl -fsSL https://raw.githubusercontent.com/KrzysztofDomanski/brace/main/install.sh | BRACE_VERSION=0.1.0 sh
#
#   BRACE_VERSION         version to install, X.Y.Z or vX.Y.Z (default: latest)
#   BRACE_INSTALL_DIR     install folder (default: $HOME/.local/bin)
#   BRACE_NO_MODIFY_PATH  set to 1 to print the PATH line instead of adding it
#   BRACE_DOWNLOAD_BASE   releases root to download from, for mirrors
#                         (default: https://github.com/KrzysztofDomanski/brace/releases)
#
# For the installer tests; do not set them:
#   BRACE_TEST_PLATFORM   <os>-<cpu> used instead of uname, e.g. Darwin-x86_64
#   BRACE_TEST_GLIBC      glibc version used instead of getconf, or `none`
#
# Everything is inside functions and only the last line calls one, so if the
# download of this script is cut short, sh runs nothing.

set -eu

main() {
    target=$(detect_target)
    if [ "${target%%-*}" = Linux ]; then
        check_glibc
    fi
    install_dir=$(install_folder)
    choose_download_base
    pick_downloader
    make_tmp_dir
    version=$(resolve_version)
    asset="brace-$version-$target.tar.gz"
    fetch_verified_archive
    extract_binary
    check_version "$binary" "$version"
    install_binary "$binary" "$install_dir"
    check_version "$install_dir/brace" "$version"
    say "Installed brace $version to $install_dir/brace"
    update_path "$install_dir" "${target%%-*}"
}

say() { printf '%s\n' "$1"; }
warn() { printf 'warning: %s\n' "$1" >&2; }
fail() {
    printf 'error: %s\n' "$1" >&2
    exit 1
}

detect_platform() {
    if [ -n "${BRACE_TEST_PLATFORM:-}" ]; then
        say "$BRACE_TEST_PLATFORM"
        return 0
    fi
    os=$(uname -s)
    cpu=$(uname -m)
    # uname reports x86_64 in a shell running under Rosetta, but the arm64 build runs natively.
    if [ "$os-$cpu" = Darwin-x86_64 ] && [ "$(sysctl -n hw.optional.arm64 2>/dev/null || true)" = 1 ]; then
        cpu=arm64
    fi
    say "$os-$cpu"
}

detect_target() {
    platform=$(detect_platform)
    os=${platform%%-*}
    cpu=${platform#*-}
    case $cpu in
        amd64) cpu=x86_64 ;;
        aarch64) cpu=arm64 ;;
    esac
    case "$os-$cpu" in
        Linux-x86_64 | Darwin-arm64) say "$os-$cpu" ;;
        *) fail "no brace build for $os $cpu. Builds exist for Linux x86_64 (glibc 2.39+) and macOS arm64; see https://github.com/KrzysztofDomanski/brace#from-source to build from source" ;;
    esac
}

check_glibc() {
    if [ -n "${BRACE_TEST_GLIBC:-}" ]; then
        glibc=$BRACE_TEST_GLIBC
    else
        glibc=$(getconf GNU_LIBC_VERSION 2>/dev/null || true)
        glibc=${glibc#glibc }
    fi
    needed="brace needs glibc 2.39 or newer"
    from_source="see https://github.com/KrzysztofDomanski/brace#from-source to build from source"
    case $glibc in
        "" | none) fail "$needed, and this system has no glibc (musl?); $from_source" ;;
        [0-9]*.[0-9]*) ;;
        *) fail "$needed, and could not read the glibc version from '$glibc'; $from_source" ;;
    esac
    major=${glibc%%.*}
    minor=${glibc#*.}
    minor=${minor%%[!0-9]*}
    if [ "$major" -gt 2 ] || { [ "$major" -eq 2 ] && [ "$minor" -ge 39 ]; }; then
        return 0
    fi
    fail "$needed, and this system has glibc $glibc; $from_source"
}

install_folder() {
    if [ -n "${BRACE_INSTALL_DIR:-}" ]; then
        folder=$BRACE_INSTALL_DIR
    elif [ -n "${HOME:-}" ]; then
        folder=$HOME/.local/bin
    else
        fail "HOME is not set; set HOME, or set BRACE_INSTALL_DIR to the folder to install to"
    fi
    folder=${folder%/}
    case $folder in
        /*) say "$folder" ;;
        *) fail "BRACE_INSTALL_DIR must be an absolute path, not '$folder'" ;;
    esac
}

choose_download_base() {
    base=${BRACE_DOWNLOAD_BASE:-https://github.com/KrzysztofDomanski/brace/releases}
    base=${base%/}
    curl_protocols='=https'
    allowed_url_pattern='^https://'
    case $base in
        https://*) ;;
        http://*)
            curl_protocols='=http,https'
            allowed_url_pattern='^https?://'
            warn "$base is plain http; use it only for tests"
            ;;
        *) fail "BRACE_DOWNLOAD_BASE must start with https:// or http://, not '$base'" ;;
    esac
    [ -z "${BRACE_DOWNLOAD_BASE:-}" ] || say "using downloads from $base"
    # Seconds allowed to connect, and to wait while a transfer sends nothing.
    download_timeout=30
}

pick_downloader() {
    if command -v curl >/dev/null 2>&1; then
        downloader=curl
    elif command -v wget >/dev/null 2>&1; then
        downloader=wget
    else
        fail "install.sh needs curl or wget; install one and run it again"
    fi
}

make_tmp_dir() {
    staged=
    tmp_dir=$(mktemp -d "${TMPDIR:-/tmp}/brace-install.XXXXXX") ||
        fail "could not create a temporary folder in ${TMPDIR:-/tmp}; set TMPDIR to a writable folder"
    trap cleanup EXIT
    # dash skips the EXIT trap when a signal ends the script, so turn signals into exits.
    trap 'exit 130' INT
    trap 'exit 143' TERM
}

cleanup() {
    [ -z "$staged" ] || rm -f -- "$staged"
    rm -rf -- "$tmp_dir"
}

run_curl() {
    curl --proto "$curl_protocols" --tlsv1.2 --connect-timeout "$download_timeout" \
        --speed-limit 1 --speed-time "$download_timeout" "$@"
}

# --no-config keeps a wgetrc from hiding or moving the log that the https check
# reads, and --no-quiet --verbose keep the request lines in it should a config
# ever be read. GNU wget has --no-config since 1.16; older ones stop on it.
run_wget() {
    wget --no-config --no-quiet --verbose --timeout="$download_timeout" --tries=3 "$@"
}

# Returns 0, or 1 when the server answered with an HTTP error such as 404.
# Any other failure (no network, TLS, a redirect away from https) ends the script.
download() {
    exit_code=0
    if [ "$downloader" = curl ]; then
        run_curl -fsSL --retry 2 -o "$2" "$1" || exit_code=$?
        http_error=22
        # --proto turns a redirect to a scheme it does not allow into exit code 1.
        [ "$exit_code" -ne 1 ] || fail_redirect "$1"
    else
        run_wget -o "$tmp_dir/wget.log" -O "$2" "$1" || exit_code=$?
        http_error=8
        check_wget_requests "$tmp_dir/wget.log" "$1"
    fi
    [ "$exit_code" -ne 0 ] || return 0
    [ "$exit_code" -ne "$http_error" ] || return 1
    [ "$downloader" = curl ] || show_wget_error "$tmp_dir/wget.log"
    fail "could not download $1 ($downloader exit code $exit_code); check the network connection and run the installer again"
}

# wget follows a redirect to http, because --https-only covers only recursive
# downloads. So every URL it requested is checked before anything reads the
# file, and a log that names no request is refused, since nothing was checked.
check_wget_requests() {
    requested=$(requested_urls "$1")
    [ -n "$requested" ] ||
        fail "wget did not log the addresses it fetched for $2, so the download was refused; install curl, or GNU wget 1.16 or newer, and run the installer again"
    allows_every_url "$requested" || fail_redirect "$2"
}

# Prints the URL of every request in a wget log. wget writes each one, after
# resolving redirects itself, as "--<date> <time>--  <url>", with "(try: N)"
# before the URL on a retry. Server headers in the log are indented, so they
# cannot pass for one.
requested_urls() {
    [ -f "$1" ] || return 0
    awk '/^--[0-9]+-[0-9]+-[0-9]+ [0-9]+:[0-9]+:[0-9]+--  / { print $NF }' "$1"
}

# Succeeds when every line is a URL the download base allows: https, or also
# http when the base itself is plain http.
allows_every_url() { ! printf '%s\n' "$1" | grep -Eivq "$allowed_url_pattern"; }

# curl -sS prints why a download failed, and wget writes it to its log, so show
# the last error line from the log the same way. Certificate names in it come
# from the server, so control characters are dropped.
show_wget_error() {
    reason=$(grep -Ei '^wget:|error|failed|unable' "$1" 2>/dev/null | tail -n 1 |
        sed 's/^wget: //' | tr -d '[:cntrl:]')
    [ -z "$reason" ] || printf 'wget: %s\n' "$reason" >&2
}

fail_redirect() { fail "$1 redirected to an address that is not https, so the download was refused"; }

# Prints the absolute URL a redirect points to, or nothing. A URL the download
# base does not allow ends the script.
redirect_target() {
    if [ "$downloader" = curl ]; then
        target_url=$(run_curl -fsS -o /dev/null -w '%{redirect_url}' "$1" || true)
        [ -z "$target_url" ] || allows_every_url "$target_url" || fail_redirect "$1"
    else
        # Following one redirect makes wget log the absolute URL it points to.
        run_wget --spider --max-redirect=1 -o "$tmp_dir/latest.log" "$1" || true
        check_wget_requests "$tmp_dir/latest.log" "$1"
        # The first request is $1 itself, and a retry repeats a URL, so the
        # last later request is where $1 redirected.
        target_url=$(requested_urls "$tmp_dir/latest.log" | awk 'NR > 1' | tail -n 1)
    fi
    say "$target_url"
}

resolve_version() {
    if [ -n "${BRACE_VERSION:-}" ]; then
        is_version "${BRACE_VERSION#v}" ||
            fail "BRACE_VERSION must look like 1.2.3 or v1.2.3, not '$BRACE_VERSION'"
        say "${BRACE_VERSION#v}"
        return 0
    fi
    # resolve_version runs inside $(...), where bash turns set -e off, so a
    # refused redirect has to end the script by hand.
    location=$(redirect_target "$base/latest") || exit 1
    tag=${location##*/tag/}
    if [ "$tag" = "$location" ] || ! is_version "${tag#v}"; then
        fail "could not find the latest brace release at $base/latest; set BRACE_VERSION to pick one"
    fi
    say "${tag#v}"
}

is_version() {
    case $1 in
        "" | *[!0-9.]* | .* | *. | *..* | *.*.*.*) return 1 ;;
        *.*.*) return 0 ;;
        *) return 1 ;;
    esac
}

fetch_verified_archive() {
    sums_url="$base/download/v$version/SHA256SUMS"
    if ! download "$sums_url" "$tmp_dir/SHA256SUMS"; then
        [ -z "${BRACE_VERSION:-}" ] || fail "brace $version not found; see $base for the released versions"
        fail "could not download $sums_url: the server answered with an HTTP error; check the network connection and run the installer again"
    fi
    expected=$(expected_hash "$tmp_dir/SHA256SUMS" "$asset")
    archive_url="$base/download/v$version/$asset"
    archive="$tmp_dir/$asset"
    download "$archive_url" "$archive" ||
        fail "could not download $archive_url: the server answered with an HTTP error; check the network connection and run the installer again"
    actual=$(file_hash "$archive")
    [ "$actual" = "$expected" ] ||
        fail "checksum mismatch for $asset: expected $expected, got $actual; nothing was installed. Run the installer again, and report it at https://github.com/KrzysztofDomanski/brace/issues if it fails the same way"
}

expected_hash() {
    digests=$(awk -v name="$2" 'NF == 2 && $2 == name && length($1) == 64 && $1 ~ /^[0-9a-f]+$/ { print $1 }' "$1")
    # awk prints only hex digests, so any other character is the newline between two matches.
    case $digests in
        "") fail "SHA256SUMS has no line for $2" ;;
        *[!0-9a-f]*) fail "SHA256SUMS has more than one line for $2" ;;
    esac
    say "$digests"
}

# Hashes stdin, because both tools escape a file name that holds a backslash
# and then start the line with one.
file_hash() {
    if command -v sha256sum >/dev/null 2>&1; then
        sum_line=$(sha256sum <"$1") || fail "sha256sum could not read $1"
    elif command -v shasum >/dev/null 2>&1; then
        sum_line=$(shasum -a 256 <"$1") || fail "shasum could not read $1"
    else
        fail "install.sh needs sha256sum or shasum to check the download"
    fi
    say "${sum_line%% *}"
}

extract_binary() {
    mkdir -- "$tmp_dir/extract"
    tar -xzf "$archive" -C "$tmp_dir/extract" || fail "could not extract $asset"
    inner="brace-$version-$target/bin/brace"
    binary="$tmp_dir/extract/$inner"
    [ -f "$binary" ] && [ ! -L "$binary" ] || fail "$asset does not contain $inner"
}

check_version() {
    printed=$("$1" --version 2>&1) || fail "$1 does not run on this machine: $printed"
    [ "$printed" = "brace $2" ] || fail "$1 --version printed '$printed' instead of 'brace $2'"
}

# Copies to a temporary name in the same folder first, so the rename that
# replaces an existing brace is atomic and a failed copy leaves it untouched.
# mktemp creates a new file under a random name, so a link planted at a name
# the installer would pick is never followed.
install_binary() {
    mkdir -p -- "$2" || fail "could not create $2"
    staged=$(mktemp "$2/.brace.new.XXXXXX") || fail "could not create a file in $2"
    cat -- "$1" >"$staged" || fail "could not write $staged"
    # No -- here: BSD chmod stops reading options at the mode and takes a later -- as a
    # file name. $staged starts with /, because install_folder accepts only absolute paths.
    chmod 755 "$staged" || fail "could not make $staged executable"
    mv -f -- "$staged" "$2/brace" || fail "could not replace $2/brace"
    staged=
}

# Adds the install folder to PATH in the login shell's startup file, or says
# why it did not. The second argument is the OS, which picks the bash files.
update_path() {
    case ":${PATH:-}:" in
        *":$1:"*)
            say "$1 is already on PATH"
            return 0
            ;;
    esac
    # The line is written inside double quotes, so a folder containing ", `, $, \
    # or a newline would be expanded by the shell. Leave those folders to the user.
    case $1 in
        *[\"\`\$\\]* | *'
'*)
            say "$1 contains characters a shell would expand, so PATH was not changed. Add it to PATH in your shell's startup file to use brace."
            return 0
            ;;
    esac
    login_shell=${SHELL:-sh}
    login_shell=${login_shell##*/}
    if [ "${BRACE_NO_MODIFY_PATH:-}" = 1 ]; then
        print_path_line "BRACE_NO_MODIFY_PATH is set" "$1" "$login_shell"
    elif [ -z "${HOME:-}" ]; then
        print_path_line "HOME is not set" "$1" "$login_shell"
    else
        add_path_line "$1" "$login_shell" "$2"
    fi
}

print_path_line() {
    say "$1, so PATH was not changed. To use brace, add this line to your shell's startup file:"
    say "    $(path_line "$2" "$3")"
}

path_line() {
    shown=$1
    if [ -n "${HOME:-}" ]; then
        case $1 in
            "$HOME"/*) shown="\$HOME/${1#"$HOME"/}" ;;
        esac
    fi
    if [ "$2" = fish ]; then
        say "fish_add_path --path \"$shown\" # added by the brace installer"
    else
        say "export PATH=\"$shown:\$PATH\" # added by the brace installer"
    fi
}

# Adds the PATH line for a folder to the files a shell reads at startup on an OS.
add_path_line() {
    line=$(path_line "$1" "$2")
    changed=
    listed=
    case $2 in
        bash)
            append_once "$HOME/.bashrc" "$line"
            # Terminal on macOS starts login shells, and login bash reads .bash_profile instead.
            if [ "$3" = Darwin ]; then
                append_once "$HOME/.bash_profile" "$line"
            fi
            ;;
        zsh) append_once "${ZDOTDIR:-$HOME}/.zshrc" "$line" ;;
        fish)
            fish_file=${XDG_CONFIG_HOME:-$HOME/.config}/fish/conf.d/brace.fish
            mkdir -p -- "${fish_file%/*}" || fail "could not create ${fish_file%/*}"
            append_once "$fish_file" "$line"
            ;;
        *) append_once "$HOME/.profile" "$line" ;;
    esac
    if [ -n "$changed" ]; then
        say "Added $1 to PATH in $changed"
    else
        say "$listed already adds $1 to PATH"
    fi
    say "Open a new terminal to use brace."
}

# Appends a line to a file unless the file already holds it. Adds the file to
# listed, and to changed when it wrote the line.
append_once() {
    listed="${listed:+$listed and }$1"
    if [ -f "$1" ] && grep -Fqx -- "$2" "$1"; then
        return 0
    fi
    append_line "$1" "$2"
    changed="${changed:+$changed and }$1"
}

# Appends without ever rewriting the file, after a newline if its last line has none.
append_line() {
    if [ -s "$1" ] && [ -n "$(tail -c 1 -- "$1")" ]; then
        printf '\n' >>"$1" || fail "could not write to $1"
    fi
    printf '%s\n' "$2" >>"$1" || fail "could not write to $1"
}

main "$@"
