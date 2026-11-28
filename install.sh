#!/bin/sh
# Installs, upgrades or removes gpulse on Linux (x86_64) and macOS (per user,
# no root).
#
#   curl -fsSL https://raw.githubusercontent.com/bigalex95/gpulse/main/install.sh | sh
#   curl -fsSL .../install.sh | sh -s -- --version 0.1.0
#
# Usage: install.sh [--version V] [--source DIR] [--prefix DIR] [--no-config]
#                   [--uninstall]
#   --version V    release to install: latest or e.g. 0.1.0 / v0.1.0
#                  (default: $GPULSE_VERSION or latest)
#   --source DIR   take the archive and SHA256SUMS.txt (sha256sum format) from
#                  DIR instead of downloading them from GitHub
#   --prefix DIR   install directory (default: $GPULSE_INSTALL_DIR or
#                  ~/.local/bin)
#   --no-config    do not offer the 'gpulse config' setup wizard (it runs only
#                  when no config file exists and a terminal is available)
#   --uninstall    remove the installed binary
#
# The GitHub repository comes from $GPULSE_REPO (default bigalex95/gpulse).
# The archive is verified against SHA256SUMS.txt before anything is changed;
# the binary is replaced atomically (rename), so a running gpulse keeps working.
set -eu

APP_NAME=gpulse
REPO="${GPULSE_REPO:-bigalex95/gpulse}"
SUMS=SHA256SUMS.txt

version="${GPULSE_VERSION:-latest}"
version_from="GPULSE_VERSION"  # names the source of $version in errors
source_dir=
prefix="${GPULSE_INSTALL_DIR:-${HOME}/.local/bin}"
uninstall=0
no_config=0

say() { printf '%s\n' "$*"; }
die() {
    printf 'error: %s\n' "$*" >&2
    exit 1
}
usage() {
    say "usage: install.sh [--version V] [--source DIR] [--prefix DIR] [--no-config] [--uninstall]"
}

# Runs the setup wizard after a fresh install. Answers come from /dev/tty, so it
# also works when this script itself arrives on stdin (curl | sh).
maybe_configure() {
    [ "$no_config" = 1 ] && return 0
    cfg=$("$1" --print-config-path 2>/dev/null) || return 0   # older release: skip silently
    [ -n "$cfg" ] || return 0
    if [ -e "$cfg" ]; then say "run '$APP_NAME config' to change settings"; return 0; fi
    # Subshell: a failed redirect on the special builtin ':' would otherwise
    # exit the whole script instead of just failing the test.
    if [ -t 1 ] && (: </dev/tty) 2>/dev/null; then
        "$1" config </dev/tty || say "setup skipped; run '$APP_NAME config' later"
    else
        say "run '$APP_NAME config' to set up gpulse"
    fi
}

# Everything runs from main, called on the last line, so a truncated download
# (curl | sh cut short) cannot execute a partial script.
main() {
    while [ "$#" -gt 0 ]; do
        case "$1" in
            --version)
                [ "$#" -ge 2 ] || die "--version needs a value"
                version="$2"
                version_from="--version"
                shift 2
                ;;
            --version=*) version="${1#*=}"; version_from="--version"; shift ;;
            --source)
                [ "$#" -ge 2 ] || die "--source needs a directory"
                source_dir="$2"
                shift 2
                ;;
            --source=*) source_dir="${1#*=}"; shift ;;
            --prefix)
                [ "$#" -ge 2 ] || die "--prefix needs a directory"
                prefix="$2"
                shift 2
                ;;
            --prefix=*) prefix="${1#*=}"; shift ;;
            --no-config) no_config=1; shift ;;
            --uninstall) uninstall=1; shift ;;
            -h | --help) usage; exit 0 ;;
            *) usage >&2; die "unknown option: $1" ;;
        esac
    done

    [ -n "$prefix" ] || die "empty --prefix"
    case "$prefix" in
        */) [ "$prefix" = "/" ] || prefix="${prefix%/}" ;;
    esac
    target="$prefix/$APP_NAME"

    if [ "$uninstall" -eq 1 ]; then
        if [ -e "$target" ]; then
            rm -f "$target"
            say "removed $target"
        else
            say "$APP_NAME is not installed in $prefix"
        fi
        exit 0
    fi

    os="$(uname -s)"
    arch="$(uname -m)"
    case "$os" in
        Linux)
            case "$arch" in
                x86_64 | amd64) asset="$APP_NAME-linux-x64.tar.gz" ;;
                *) die "$APP_NAME is not supported yet on Linux $arch" ;;
            esac
            ;;
        Darwin) asset="$APP_NAME-macos-universal.tar.gz" ;;
        *) die "$APP_NAME is not supported yet on $os $arch" ;;
    esac

    case "$version" in
        latest) base="https://github.com/$REPO/releases/latest/download" ;;
        *[!0-9A-Za-z.+-]* | "") die "invalid $version_from '$version'" ;;
        v*) base="https://github.com/$REPO/releases/download/$version" ;;
        *) base="https://github.com/$REPO/releases/download/v$version" ;;
    esac

    tmp="$(mktemp -d)"
    staged="$prefix/.$APP_NAME.tmp"
    cleanup() {
        rm -rf "$tmp"
        rm -f "$staged"
    }
    trap cleanup EXIT
    trap 'exit 1' HUP INT TERM

    fetch() {
        if command -v curl >/dev/null 2>&1; then
            curl -fsSL "$1" -o "$2"
        elif command -v wget >/dev/null 2>&1; then
            wget -qO- "$1" >"$2"
        else
            die "neither curl nor wget is available"
        fi
    }

    if [ -n "$source_dir" ]; then
        for f in "$asset" "$SUMS"; do
            [ -f "$source_dir/$f" ] || die "$source_dir/$f not found"
            cp "$source_dir/$f" "$tmp/$f"
        done
    else
        for f in "$asset" "$SUMS"; do
            say "downloading $base/$f"
            fetch "$base/$f" "$tmp/$f" || die "download failed: $base/$f"
        done
    fi

    expected="$(awk -v f="$asset" '
        { sub(/\r$/, ""); name = $2; sub(/^\*/, "", name) }
        name == f { print tolower($1); exit }
    ' "$tmp/$SUMS")"
    case "$expected" in
        "" | *[!0-9a-f]*) die "$SUMS has no valid entry for $asset" ;;
    esac
    [ "${#expected}" -eq 64 ] || die "$SUMS has no valid entry for $asset"

    if command -v sha256sum >/dev/null 2>&1; then
        actual="$(sha256sum "$tmp/$asset" | awk '{ print tolower($1) }')"
    elif command -v shasum >/dev/null 2>&1; then
        actual="$(shasum -a 256 "$tmp/$asset" | awk '{ print tolower($1) }')"
    else
        die "neither sha256sum nor shasum is available"
    fi
    if [ "$actual" != "$expected" ]; then
        die "checksum mismatch for $asset: expected $expected, got $actual. Nothing was changed."
    fi
    say "checksum OK"

    mkdir "$tmp/x"
    tar -xzf "$tmp/$asset" -C "$tmp/x" "$APP_NAME" || die "cannot extract $APP_NAME from $asset"
    [ -f "$tmp/x/$APP_NAME" ] || die "$asset does not contain $APP_NAME"

    mkdir -p "$prefix"
    cp "$tmp/x/$APP_NAME" "$staged"
    chmod 755 "$staged"
    if [ "$os" = Darwin ]; then
        xattr -d com.apple.quarantine "$staged" 2>/dev/null || true
    fi
    # rename(2) replaces the binary atomically; a running copy keeps its old inode.
    mv -f "$staged" "$target"
    say "installed $target"

    case ":${PATH}:" in
        *":$prefix:"* | *":$prefix/:"*) ;;
        *) say "warning: $prefix is not in PATH; add it to your shell profile, e.g." \
            "export PATH=\"$prefix:\$PATH\"" >&2 ;;
    esac

    "$target" --version
    maybe_configure "$target"
}

main "$@"
