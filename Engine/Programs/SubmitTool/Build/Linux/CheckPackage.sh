#!/bin/bash
# Fails when the staged SubmitTool binary has an unresolved shared library.
# Usage: CheckPackage.sh <package root> <binary> [required library file name]
set -uo pipefail

Root="$1"
Binary="$2"
Required="${3:-}"
Failed=0

if [ ! -f "$Binary" ]; then
	echo "CheckPackage: binary not found: $Binary"
	exit 1
fi

echo "CheckPackage: readelf -d $Binary"
readelf -d "$Binary" | grep -E "NEEDED|RUNPATH|RPATH" || true

if ! Ldd="$(ldd "$Binary" 2>&1)"; then
	echo "CheckPackage: ERROR: ldd failed on $Binary"
	Failed=1
fi
echo "CheckPackage: ldd $Binary"
echo "$Ldd"
if echo "$Ldd" | grep -q "not a dynamic executable"; then
	echo "CheckPackage: ERROR: ldd could not inspect $Binary"
	Failed=1
fi
if echo "$Ldd" | grep -q "=> not found"; then
	echo "CheckPackage: ERROR: unresolved shared library (listed above as 'not found')"
	Failed=1
fi

# ldd resolves with the build host's loader, so a library found outside the package and outside the
# system library directories counts as missing from the package.
if ! RootReal="$(cd "$Root" && pwd -P)"; then
	echo "CheckPackage: ERROR: package root not found: $Root"
	exit 1
fi
while IFS= read -r Line; do
	case "$Line" in
		*"=> /"*) ;;
		*) continue ;;
	esac
	Path="${Line#*=> }"
	Path="${Path% (*}"
	Real="$(readlink -f "$Path" 2>/dev/null || echo "$Path")"
	case "$Real" in
		"$RootReal"/*|/lib/*|/lib32/*|/lib64/*|/usr/lib/*|/usr/lib32/*|/usr/lib64/*) ;;
		*)
			echo "CheckPackage: ERROR: $Path is resolved from the build host, not from the package"
			Failed=1
			;;
	esac
done <<< "$Ldd"

if [ -n "$Required" ]; then
	if [ ! -f "$(dirname "$Binary")/$Required" ]; then
		echo "CheckPackage: ERROR: $Required is not next to $Binary"
		Failed=1
	fi
fi

exit $Failed
