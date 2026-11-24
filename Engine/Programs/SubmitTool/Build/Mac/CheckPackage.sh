#!/bin/bash
# Fails when the staged SubmitTool binary, or a library it loads from the app, has an @rpath/@loader_path
# dependency that is not inside the app.
# Usage: CheckPackage.sh <SubmitTool.app> <required library file name or empty> <1 to verify code signatures>
set -uo pipefail

App="$1"
Required="${2:-}"
VerifySignature="${3:-0}"
Binary="$App/Contents/MacOS/SubmitTool"
AppReal="$(cd "$App" && pwd -P)"
BinaryDir="$(dirname "$Binary")"
Failed=0

if [ ! -f "$Binary" ]; then
	echo "CheckPackage: binary not found: $Binary"
	exit 1
fi

# Prints the path with every symlink resolved, the file name included.
ResolvePath()
{
	local Path="$1"
	local Target
	local Hops=0
	while [ -L "$Path" ] && [ "$Hops" -lt 32 ]; do
		Target="$(readlink "$Path")"
		case "$Target" in
			/*) Path="$Target" ;;
			*) Path="$(dirname "$Path")/$Target" ;;
		esac
		Hops=$((Hops + 1))
	done
	echo "$(cd "$(dirname "$Path")" && pwd -P)/$(basename "$Path")"
}

# Prints the LC_RPATH entries of a file as directories, one per line, @loader_path being the file's own
# directory. The path is the whole line between "path " and " (offset N)", so it may hold spaces.
ReadRpathDirs()
{
	local File="$1"
	local FileDir
	local Rpath
	FileDir="$(dirname "$File")"
	otool -l "$File" | awk '/cmd LC_RPATH/{getline; getline; sub(/^[ \t]*path /, ""); sub(/ \(offset [0-9]+\)$/, ""); print}' | while IFS= read -r Rpath; do
		[ -n "$Rpath" ] || continue
		Rpath="${Rpath/#@executable_path/$BinaryDir}"
		Rpath="${Rpath/#@loader_path/$FileDir}"
		echo "$Rpath"
	done
}

# Prints the non-weak install names "otool -L" lists for a file, one per line and without the trailing
# " (compatibility version ...)".
ReadInstallNames()
{
	echo "$1" | awk 'NR>1 && !/, weak\)$/ {sub(/^[ \t]+/, ""); sub(/ \([^()]*\)$/, ""); print}'
}

# Files to check and the rpath directories each inherits from the files that loaded it. The libraries
# found are appended, so their own dependencies are checked too.
Queue=("$Binary")
QueueRpaths=("")
Seen=""
Index=0
while [ "$Index" -lt "${#Queue[@]}" ]; do
	File="${Queue[$Index]}"
	Inherited="${QueueRpaths[$Index]}"
	Index=$((Index + 1))
	FileDir="$(dirname "$File")"

	echo "CheckPackage: otool -L $File"
	if ! Deps="$(otool -L "$File")"; then
		echo "CheckPackage: ERROR: otool failed on $File"
		Failed=1
		continue
	fi
	echo "$Deps"

	# A library lists its own install name first; it is not a dependency.
	SelfId="$(otool -D "$File" 2>/dev/null | awk 'NR>1 {sub(/^[ \t]+/, ""); print}')"
	# dyld searches the rpaths of the whole chain of loaders, so the file's own come before the inherited ones.
	RpathDirs="$(ReadRpathDirs "$File")"$'\n'"$Inherited"
	echo "CheckPackage: LC_RPATH directories in effect for $File:"
	echo "$RpathDirs"

	# System libraries live in the dyld shared cache; only app-relative references are checked.
	Refs="$(ReadInstallNames "$Deps" | grep -E "^@(rpath|executable_path|loader_path)/" || true)"
	while IFS= read -r Ref; do
		[ -n "$Ref" ] || continue
		if echo "$SelfId" | grep -Fxq -- "$Ref"; then continue; fi
		Found=""
		case "$Ref" in
			@rpath/*)
				Name="${Ref#@rpath/}"
				while IFS= read -r Dir; do
					[ -n "$Dir" ] || continue
					if [ -f "$Dir/$Name" ]; then Found="$Dir/$Name"; break; fi
				done <<< "$RpathDirs"
				;;
			@executable_path/*|@loader_path/*)
				Path="${Ref/#@executable_path/$BinaryDir}"
				Path="${Path/#@loader_path/$FileDir}"
				[ -f "$Path" ] && Found="$Path"
				;;
		esac
		if [ -n "$Found" ]; then
			Found="$(ResolvePath "$Found")"
			case "$Found" in "$AppReal"/*) ;; *) Found="" ;; esac
		fi
		if [ -z "$Found" ]; then
			echo "CheckPackage: ERROR: unresolved dependency $Ref of $File"
			Failed=1
		elif [ "$VerifySignature" = "1" ] && ! codesign --verify --strict "$Found"; then
			echo "CheckPackage: ERROR: $Found is not validly signed"
			Failed=1
		else
			echo "CheckPackage: $Ref -> $Found"
			case $'\n'"$Seen"$'\n' in
				*$'\n'"$Found"$'\n'*) ;;
				*)
					Seen="$Seen"$'\n'"$Found"
					Queue+=("$Found")
					QueueRpaths+=("$RpathDirs")
					;;
			esac
		fi
	done <<< "$Refs"
done

if [ -n "$Required" ]; then
	Lib="$App/Contents/UE/Engine/Binaries/Mac/$Required"
	if [ ! -f "$Lib" ]; then
		echo "CheckPackage: ERROR: $Lib is missing"
		Failed=1
	else
		echo "CheckPackage: $Required found at $Lib"
	fi
fi

exit $Failed
