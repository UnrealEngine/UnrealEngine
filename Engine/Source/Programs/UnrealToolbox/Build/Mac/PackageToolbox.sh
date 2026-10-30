#!/bin/bash

set -euo pipefail
umask 022

fail()
{
	printf 'PackageToolbox.sh: %s\n' "$*" >&2
	exit 1
}

usage()
{
	cat <<'EOF'
Usage:
  PackageToolbox.sh --action <assemble|sign|validate> \
    --publish-dir <absolute path> \
    --staging-dir <absolute path> \
    --output-dmg <absolute path> \
    --version <major.minor.patch> \
    --changelist <number> \
    --profile <absolute path> \
    --identity <Developer ID identity|-> \
    [--expected-team-id <Apple Team ID>]

Use --identity - for unsigned assemble and validate actions.
EOF
}

require_value()
{
	local option_name="$1"
	local option_value="$2"
	[[ -n "$option_value" ]] || fail "$option_name requires a value"
}

canonicalize_target()
{
	local path="$1"
	local parent
	local name

	parent="$(dirname "$path")"
	name="$(basename "$path")"
	[[ -d "$parent" ]] || fail "parent directory does not exist: $parent"
	printf '%s/%s\n' "$(cd "$parent" && pwd -P)" "$name"
}

require_absolute_path()
{
	local option_name="$1"
	local path="$2"
	[[ -n "$path" ]] || fail "$option_name must not be empty"
	[[ "$path" == /* ]] || fail "$option_name must be an absolute path: $path"
}

require_file()
{
	local description="$1"
	local path="$2"
	[[ -f "$path" ]] || fail "$description does not exist: $path"
}

require_directory()
{
	local description="$1"
	local path="$2"
	[[ -d "$path" ]] || fail "$description does not exist: $path"
}

plist_value()
{
	local key="$1"
	local plist="$2"
	/usr/bin/plutil -extract "$key" raw -o - "$plist"
}

require_plist_value()
{
	local key="$1"
	local expected="$2"
	local plist="$3"
	local actual

	actual="$(plist_value "$key" "$plist")"
	[[ "$actual" == "$expected" ]] || fail "$key is '$actual', expected '$expected'"
}

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
project_dir="$(cd "$script_dir/../.." && pwd -P)"
engine_dir="$(cd "$project_dir/../../.." && pwd -P)"
plist_template="$script_dir/Info.plist.template"
entitlements="$script_dir/Entitlements.plist"
icon_source="$project_dir/Resources/Toolbox.icns"
build_version_source="$engine_dir/Build/Build.version"

action=""
publish_dir=""
staging_dir=""
output_dmg=""
version=""
changelist=""
profile=""
identity=""
expected_team_id=""

while [[ $# -gt 0 ]]
do
	case "$1" in
		--action)
			[[ $# -ge 2 ]] || fail "--action requires a value"
			action="$2"
			shift 2
			;;
		--publish-dir)
			[[ $# -ge 2 ]] || fail "--publish-dir requires a value"
			publish_dir="$2"
			shift 2
			;;
		--staging-dir)
			[[ $# -ge 2 ]] || fail "--staging-dir requires a value"
			staging_dir="$2"
			shift 2
			;;
		--output-dmg)
			[[ $# -ge 2 ]] || fail "--output-dmg requires a value"
			output_dmg="$2"
			shift 2
			;;
		--version)
			[[ $# -ge 2 ]] || fail "--version requires a value"
			version="$2"
			shift 2
			;;
		--changelist)
			[[ $# -ge 2 ]] || fail "--changelist requires a value"
			changelist="$2"
			shift 2
			;;
		--profile)
			[[ $# -ge 2 ]] || fail "--profile requires a value"
			profile="$2"
			shift 2
			;;
		--identity)
			[[ $# -ge 2 ]] || fail "--identity requires a value"
			identity="$2"
			shift 2
			;;
		--expected-team-id)
			[[ $# -ge 2 ]] || fail "--expected-team-id requires a value"
			expected_team_id="$2"
			shift 2
			;;
		--help)
			usage
			exit 0
			;;
		*)
			fail "unknown argument: $1"
			;;
	esac
done

require_value "--action" "$action"
require_value "--version" "$version"
require_value "--changelist" "$changelist"
require_value "--identity" "$identity"
require_absolute_path "--publish-dir" "$publish_dir"
require_absolute_path "--staging-dir" "$staging_dir"
require_absolute_path "--output-dmg" "$output_dmg"
require_absolute_path "--profile" "$profile"

[[ "$action" == "assemble" || "$action" == "sign" || "$action" == "validate" ]] || fail "unsupported action: $action"
[[ "$version" =~ ^[0-9]+(\.[0-9]+){1,2}$ ]] || fail "version must contain two or three numeric components: $version"
[[ "$changelist" =~ ^[0-9]+$ ]] || fail "changelist must be numeric: $changelist"
[[ "$staging_dir" != "/" ]] || fail "staging directory must not be the filesystem root"
[[ "$(basename "$output_dmg")" == *.dmg ]] || fail "output filename must end in .dmg"
[[ "$(basename "$output_dmg")" != *[[:space:]]* ]] || fail "output filename must not contain whitespace"
[[ ! -d "$output_dmg" ]] || fail "output DMG path must not be a directory"
if [[ "$identity" != "-" ]]
then
	[[ "$identity" == "Developer ID Application: "* ]] || fail "identity must be a Developer ID Application identity"
	[[ "$expected_team_id" =~ ^[A-Z0-9]{10}$ ]] || fail "--expected-team-id must be a ten-character Apple Team ID"
fi

require_directory "publish directory" "$publish_dir"
require_file "deployment profile" "$profile"
require_file "plist template" "$plist_template"
require_file "entitlements file" "$entitlements"
require_file "icon source" "$icon_source"
require_file "Build.version" "$build_version_source"

publish_dir="$(cd "$publish_dir" && pwd -P)"
profile="$(canonicalize_target "$profile")"
staging_dir="$(canonicalize_target "$staging_dir")"
output_dmg="$(canonicalize_target "$output_dmg")"

case "$publish_dir/" in
	"$staging_dir/"*)
		fail "staging directory must not contain the publish directory"
		;;
esac

case "$staging_dir/" in
	"$publish_dir/"*)
		fail "staging directory must not be inside the publish directory"
		;;
esac

case "$profile" in
	"$staging_dir/"*)
		fail "staging directory must not contain the deployment profile"
		;;
esac

case "$output_dmg" in
	"$staging_dir/"*)
		fail "output DMG must not be inside the staging directory"
		;;
esac

app_path="$staging_dir/Unreal Toolbox.app"
contents_dir="$app_path/Contents"
macos_dir="$contents_dir/MacOS"
resources_dir="$contents_dir/Resources"
plist_path="$contents_dir/Info.plist"
staging_marker="$staging_dir/.unreal-toolbox-staging"
manifest_path="${output_dmg%.dmg}.manifest.txt"

render_plist()
{
	/usr/bin/ditto "$plist_template" "$plist_path"
	/bin/chmod u+w "$plist_path"
	/usr/bin/plutil -replace CFBundleShortVersionString -string "$version" "$plist_path"
	/usr/bin/plutil -replace CFBundleVersion -string "$changelist" "$plist_path"
	/usr/bin/plutil -lint "$plist_path" >/dev/null
}

generate_icon()
{
	/usr/bin/ditto "$icon_source" "$resources_dir/UnrealToolbox.icns"
}

create_dmg()
{
	local dmg_root="$staging_dir/.dmg-root"

	rm -rf -- "$dmg_root"
	mkdir -p "$dmg_root"
	/usr/bin/ditto "$app_path" "$dmg_root/Unreal Toolbox.app"
	ln -s /Applications "$dmg_root/Applications"
	rm -f -- "$output_dmg"
	/usr/bin/hdiutil create \
		-srcfolder "$dmg_root" \
		-volname "Unreal Toolbox" \
		-fs HFS+ \
		-format UDZO \
		-imagekey zlib-level=9 \
		-ov "$output_dmg" >/dev/null
	rm -rf -- "$dmg_root"
}

assemble()
{
	if [[ -e "$staging_dir" ]]
	then
		require_file "staging ownership marker" "$staging_marker"
		rm -rf -- "$staging_dir"
	fi
	mkdir -p "$macos_dir" "$resources_dir"
	touch "$staging_marker"

	/usr/bin/ditto "$publish_dir" "$macos_dir"
	/usr/bin/ditto "$profile" "$macos_dir/Deploy.json"
	/usr/bin/ditto "$build_version_source" "$resources_dir/Build.version"

	require_file "application host" "$macos_dir/UnrealToolbox"
	[[ -x "$macos_dir/UnrealToolbox" ]] || fail "application host is not executable: $macos_dir/UnrealToolbox"
	/usr/bin/cmp "$profile" "$macos_dir/Deploy.json"

	render_plist
	generate_icon
	create_dmg
}

sign()
{
	local file

	[[ "$identity" != "-" ]] || fail "sign requires a Developer ID identity"
	require_directory "application bundle" "$app_path"
	require_file "staging ownership marker" "$staging_marker"

	# codesign treats every file in Contents/MacOS as nested code. Signing the main executable seals the bundle.
	# codesign writes into each file, and copies of Perforce files such as Deploy.json are read-only.
	while IFS= read -r -d '' file
	do
		if [[ "$file" != "$macos_dir/UnrealToolbox" ]]
		then
			/bin/chmod u+w "$file"
			if [[ "$file" == "$macos_dir/cli/UnrealToolbox.Cli" ]]
			then
				/usr/bin/codesign --force --options runtime --timestamp --entitlements "$entitlements" --sign "$identity" "$file"
			else
				/usr/bin/codesign --force --options runtime --timestamp --sign "$identity" "$file"
			fi
		fi
	done < <(/usr/bin/find "$macos_dir" -type f -print0)

	/usr/bin/codesign \
		--force \
		--options runtime \
		--timestamp \
		--entitlements "$entitlements" \
		--identifier com.epicgames.UnrealToolbox \
		--sign "$identity" \
		"$app_path"
	/usr/bin/codesign --verify --deep --strict --verbose=4 "$app_path"

	create_dmg
	/usr/bin/codesign \
		--force \
		--timestamp \
		--identifier com.epicgames.UnrealToolbox.dmg \
		--sign "$identity" \
		"$output_dmg"
}

verify_signature()
{
	local file="$1"
	local identifier="${2:-}"
	local details

	/usr/bin/codesign --verify --strict --verbose=4 "$file"
	details="$(/usr/bin/codesign --display --verbose=4 "$file" 2>&1)"
	/usr/bin/grep -Fxq "Authority=$identity" <<< "$details" || fail "unexpected Developer ID authority: $file"
	/usr/bin/grep -Fxq "TeamIdentifier=$expected_team_id" <<< "$details" || fail "unexpected Apple Team ID: $file"
	/usr/bin/grep -Eq '^Timestamp=.+$' <<< "$details" || fail "secure timestamp is missing: $file"
	if [[ -n "$identifier" ]]
	then
		/usr/bin/grep -Fxq "Identifier=$identifier" <<< "$details" || fail "unexpected signing identifier: $file"
	fi
	if [[ "$file" != "$output_dmg" ]]
	then
		/usr/bin/grep -Eq '^CodeDirectory .*flags=.*[(,]runtime[),]' <<< "$details" || fail "hardened runtime is missing: $file"
	fi
	if [[ "$identifier" == "com.epicgames.UnrealToolbox" || "$file" == "$macos_dir/cli/UnrealToolbox.Cli" ]]
	then
		local effective_entitlements="$staging_dir/.effective-entitlements.plist"
		/usr/bin/codesign --display --entitlements :- "$file" > "$effective_entitlements" 2>/dev/null
		[[ "$(/usr/bin/plutil -convert json -o - "$effective_entitlements")" == '{"com.apple.security.cs.allow-jit":true}' ]] || fail "unexpected application entitlements: $file"
		rm -f -- "$effective_entitlements"
	fi
}

mounted=0
mount_dir="$staging_dir/.validate-mount"

write_manifest()
{
	local root="$1"
	local output="$2"
	local path
	local relative
	local mode
	local value

	: > "$output"
	while IFS= read -r relative
	do
		if [[ "$relative" == "." ]]
		then
			path="$root"
		else
			path="$root/${relative#./}"
		fi

		mode="$(/usr/bin/stat -f '%Sp' "$path")"
		if [[ -L "$path" ]]
		then
			value="$(/usr/bin/readlink "$path")"
			printf 'L\t%s\t%s\t%s\n' "$mode" "$value" "$relative" >> "$output"
		elif [[ -f "$path" ]]
		then
			value="$(/usr/bin/shasum -a 256 "$path" | /usr/bin/awk '{ print $1 }')"
			printf 'F\t%s\t%s\t%s\n' "$mode" "$value" "$relative" >> "$output"
		elif [[ -d "$path" ]]
		then
			printf 'D\t%s\t-\t%s\n' "$mode" "$relative" >> "$output"
		else
			printf 'O\t%s\t-\t%s\n' "$mode" "$relative" >> "$output"
		fi
	done < <(cd "$root" && LC_ALL=C /usr/bin/find . -print | LC_ALL=C /usr/bin/sort)
}

cleanup_mount()
{
	if [[ "$mounted" == "1" ]]
	then
		/usr/bin/hdiutil detach "$mount_dir" >/dev/null || true
	fi
}

validate()
{
	local file
	local file_output
	local found_native=0
	local mounted_app="$mount_dir/Unreal Toolbox.app"
	local mounted_manifest="$staging_dir/.mounted-manifest.txt"

	require_directory "application bundle" "$app_path"
	require_file "staging ownership marker" "$staging_marker"
	require_file "disk image" "$output_dmg"
	require_file "application plist" "$plist_path"
	require_file "packaged deployment profile" "$macos_dir/Deploy.json"
	require_file "packaged Build.version" "$resources_dir/Build.version"
	require_file "packaged icon" "$resources_dir/UnrealToolbox.icns"
	require_file "application host" "$macos_dir/UnrealToolbox"

	/usr/bin/plutil -lint "$plist_path" >/dev/null
	require_plist_value CFBundleExecutable UnrealToolbox "$plist_path"
	require_plist_value CFBundleIdentifier com.epicgames.UnrealToolbox "$plist_path"
	require_plist_value CFBundleName UnrealToolbox "$plist_path"
	require_plist_value CFBundleDisplayName "Unreal Toolbox" "$plist_path"
	require_plist_value CFBundleShortVersionString "$version" "$plist_path"
	require_plist_value CFBundleVersion "$changelist" "$plist_path"
	require_plist_value CFBundlePackageType APPL "$plist_path"
	require_plist_value CFBundleIconFile UnrealToolbox "$plist_path"
	require_plist_value LSMinimumSystemVersion 14.0 "$plist_path"
	require_plist_value LSUIElement true "$plist_path"

	# LaunchServices opens these schemes in Toolbox. They must match the UrlProtocols the plugins handle.
	require_plist_value CFBundleURLTypes.0.CFBundleURLName com.epicgames.UnrealToolbox "$plist_path"
	require_plist_value CFBundleURLTypes.0.CFBundleURLSchemes.0 unreal-toolbox "$plist_path"
	require_plist_value CFBundleURLTypes.0.CFBundleURLSchemes.1 unreal-onboard "$plist_path"
	require_plist_value CFBundleURLTypes.0.CFBundleURLSchemes.2 horde-artifact "$plist_path"
	if /usr/bin/plutil -extract CFBundleURLTypes.0.CFBundleURLSchemes.3 raw -o - "$plist_path" >/dev/null 2>&1 \
		|| /usr/bin/plutil -extract CFBundleURLTypes.1 raw -o - "$plist_path" >/dev/null 2>&1
	then
		fail "CFBundleURLTypes must declare only unreal-toolbox, unreal-onboard and horde-artifact"
	fi

	[[ -x "$macos_dir/UnrealToolbox" ]] || fail "application host is not executable"
	[[ -x "$macos_dir/cli/UnrealToolbox.Cli" ]] || fail "managed launch helper is not executable"
	/usr/bin/cmp "$profile" "$macos_dir/Deploy.json"
	/usr/bin/cmp "$build_version_source" "$resources_dir/Build.version"

	if /usr/bin/find "$app_path" -type f \( -iname '*perforce*native*' -o -name 'p4' -o -name 'p4.*' -o -name '*.exe' \) -print -quit | /usr/bin/grep -q .
	then
		fail "application bundle contains a forbidden Windows executable or Perforce native file"
	fi

	while IFS= read -r -d '' file
	do
		file_output="$(/usr/bin/file "$file")"
		if [[ "$file_output" == *"Mach-O"* ]]
		then
			found_native=1
			[[ "$file_output" == *"arm64"* ]] || fail "native file does not contain arm64: $file"
			if [[ "$identity" != "-" ]]
			then
				verify_signature "$file"
			fi
		fi
	done < <(/usr/bin/find "$app_path" -type f -print0)

	[[ "$found_native" == "1" ]] || fail "application bundle contains no Mach-O files"

	if [[ "$identity" != "-" ]]
	then
		verify_signature "$app_path" com.epicgames.UnrealToolbox
		verify_signature "$output_dmg" com.epicgames.UnrealToolbox.dmg
		/usr/bin/xcrun stapler validate "$output_dmg"
		/usr/sbin/spctl --assess --type open --verbose=4 --context context:primary-signature "$output_dmg"
	fi

	write_manifest "$app_path" "$manifest_path"
	/usr/bin/hdiutil verify "$output_dmg" >/dev/null
	rm -rf -- "$mount_dir"
	mkdir -p "$mount_dir"
	trap cleanup_mount EXIT
	/usr/bin/hdiutil attach -readonly -nobrowse -mountpoint "$mount_dir" "$output_dmg" >/dev/null
	mounted=1

	require_directory "mounted application bundle" "$mounted_app"
	[[ -L "$mount_dir/Applications" ]] || fail "DMG does not contain an Applications symlink"
	[[ "$(readlink "$mount_dir/Applications")" == "/Applications" ]] || fail "Applications symlink has the wrong target"
	/usr/bin/cmp "$plist_path" "$mounted_app/Contents/Info.plist"
	/usr/bin/cmp "$macos_dir/Deploy.json" "$mounted_app/Contents/MacOS/Deploy.json"
	write_manifest "$mounted_app" "$mounted_manifest"
	/usr/bin/cmp "$manifest_path" "$mounted_manifest"
	rm -f -- "$mounted_manifest"

	/usr/bin/hdiutil detach "$mount_dir" >/dev/null
	mounted=0
	trap - EXIT
	rm -rf -- "$mount_dir"
}

case "$action" in
	assemble)
		assemble
		;;
	sign)
		sign
		;;
	validate)
		validate
		;;
esac
