#!/bin/sh
# Prints the body of the "## [<version>]" section of CHANGELOG.md (the lines
# after the heading up to the next "## [" heading), without leading or
# trailing blank lines. Exits 1 when the section is absent or its body is empty.
#
# Usage: tools/changelog_section.sh <version>
set -eu

if [ "$#" -ne 1 ]; then
    echo "usage: $0 <version>" >&2
    exit 2
fi

version="$1"
changelog="${CHANGELOG:-$(cd "$(dirname "$0")/.." && pwd)/CHANGELOG.md}"

if [ ! -f "$changelog" ]; then
    echo "error: $changelog not found" >&2
    exit 1
fi

status=0
awk -v ver="$version" '
    BEGIN { head = "## [" ver "]"; found = 0; inside = 0; n = 0 }
    {
        sub(/\r$/, "")
    }
    inside && index($0, "## [") == 1 { inside = 0 }
    inside { lines[++n] = $0; next }
    index($0, head) == 1 {
        rest = substr($0, length(head) + 1)
        if (rest == "" || substr(rest, 1, 1) == " ") { found = 1; inside = 1 }
    }
    END {
        if (!found) exit 1
        first = 1
        while (first <= n && lines[first] ~ /^[ \t]*$/) first++
        last = n
        while (last >= first && lines[last] ~ /^[ \t]*$/) last--
        if (first > last) exit 3
        for (i = first; i <= last; i++) print lines[i]
    }
' "$changelog" || status=$?

case "$status" in
    0) ;;
    3)
        echo "error: section for version $version in $changelog is empty" >&2
        exit 1
        ;;
    *)
        echo "error: no section for version $version in $changelog" >&2
        exit 1
        ;;
esac
