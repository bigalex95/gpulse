#!/bin/sh
# CI check for install.sh against a freshly packaged archive in dist/:
# install, upgrade, corrupted SHA256SUMS.txt (non-zero exit, previous binary
# still runnable), setup wizard handling (skipped without a terminal, existing
# config left untouched, --no-config), uninstall. Writes dist/SHA256SUMS.txt for
# the archive.
#
# Usage: ASSET=gpulse-linux-x64.tar.gz tools/ci_installer_check.sh
#   (run from the repository root; PREFIX defaults to a temp directory)
set -eu

APP_NAME="${APP_NAME:-gpulse}"
: "${ASSET:?set ASSET to the archive name in dist/}"

version="$(grep -E '^project\(' CMakeLists.txt | head -n 1 \
    | sed -nE 's/.*[[:space:]]VERSION[[:space:]]+([0-9]+\.[0-9]+\.[0-9]+).*/\1/p')"
expected="$APP_NAME $version"

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
prefix="${PREFIX:-$work/bin}"
bin="$prefix/$APP_NAME"
# Keep every config read and write inside the temp dir, never the real one.
XDG_CONFIG_HOME="$work/config"
export XDG_CONFIG_HOME

if command -v sha256sum >/dev/null 2>&1; then
    (cd dist && sha256sum "$ASSET" >SHA256SUMS.txt)
else
    (cd dist && shasum -a 256 "$ASSET" >SHA256SUMS.txt)
fi
cat dist/SHA256SUMS.txt

check_version() {
    got="$("$bin" --version)"
    if [ "$got" != "$expected" ]; then
        echo "::error::expected '$expected', got '$got'"
        exit 1
    fi
    echo "ok: $got"
}

# Runs install.sh with stdin and stdout redirected, so even when this check is
# run from a terminal the installer sees no tty and must not start the wizard.
install_quiet() {
    status=0
    sh install.sh "$@" </dev/null >"$work/install.log" 2>&1 || status=$?
    cat "$work/install.log"
    return "$status"
}

expect_log() {
    if ! grep -qF "$1" "$work/install.log"; then
        echo "::error::install output lacks '$1'"
        exit 1
    fi
}

echo "-- install"
install_quiet --source dist --prefix "$prefix"
check_version
cfg="$("$bin" --print-config-path)"
case "$cfg" in
    "$XDG_CONFIG_HOME"/*) ;;
    *) echo "::error::config path '$cfg' is not under XDG_CONFIG_HOME"; exit 1 ;;
esac
if [ -e "$cfg" ]; then
    echo "::error::fresh install without a terminal created $cfg"
    exit 1
fi
expect_log "run '$APP_NAME config' to set up"

echo "-- upgrade"
install_quiet --source dist --prefix "$prefix"
check_version

echo "-- upgrade keeps an existing config"
mkdir -p "$(dirname "$cfg")"
printf '# ci_installer_check marker\n' >"$cfg"
cp "$cfg" "$work/cfg.before"
install_quiet --source dist --prefix "$prefix"
check_version
if ! cmp -s "$cfg" "$work/cfg.before"; then
    echo "::error::re-install changed $cfg"
    exit 1
fi
expect_log "run '$APP_NAME config' to change settings"
rm -f "$cfg"

echo "-- --no-config"
install_quiet --no-config --source dist --prefix "$prefix"
check_version
if [ -e "$cfg" ]; then
    echo "::error::--no-config install created $cfg"
    exit 1
fi
if grep -qF "$APP_NAME config" "$work/install.log"; then
    echo "::error::--no-config install still mentioned '$APP_NAME config'"
    exit 1
fi

echo "-- corrupted checksum"
cp dist/SHA256SUMS.txt "$work/good"
printf '%064d  %s\n' 0 "$ASSET" >dist/SHA256SUMS.txt
if sh install.sh --source dist --prefix "$prefix"; then
    echo "::error::install with a bad checksum succeeded"
    exit 1
fi
check_version
if [ -e "$prefix/.$APP_NAME.tmp" ]; then
    echo "::error::$prefix/.$APP_NAME.tmp left behind by the failed install"
    exit 1
fi
cp "$work/good" dist/SHA256SUMS.txt

echo "-- uninstall"
sh install.sh --uninstall --prefix "$prefix"
if [ -e "$bin" ]; then
    echo "::error::$bin still present after uninstall"
    exit 1
fi
echo "installer checks passed"
