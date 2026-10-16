#!/bin/bash

set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
# Exercise the real verifier with fixed codesign output without Apple credentials.
# Bash 3.2 cannot source a process-substitution pipe.
eval "$(/usr/bin/sed -n -e '/^fail()$/,/^}/p' -e '/^verify_signature()$/,/^}/p' "$script_dir/PackageToolbox.sh")"

identity="Developer ID Application: Test Company (TESTTEAM01)"
expected_team_id="TESTTEAM01"
output_dmg="/UnrealToolboxMac.dmg"
staging_dir="$(mktemp -d)"
trap 'rm -rf -- "$staging_dir"' EXIT
mock_verify_status=0
mock_entitlements='{"com.apple.security.cs.allow-jit":true}'
valid_details="Authority=$identity
TeamIdentifier=$expected_team_id
Timestamp=Oct 15, 2026 at 10:00:00 AM
Identifier=com.epicgames.UnrealToolbox
CodeDirectory v=20500 size=100 flags=0x10000(runtime) hashes=1+2 location=embedded"
mock_details="$valid_details"

function /usr/bin/codesign()
{
	if [[ "$1" == "--verify" ]]
	then
		return "$mock_verify_status"
	fi
	if [[ "$2" == "--entitlements" ]]
	then
		printf '%s\n' "$mock_entitlements"
	else
		printf '%s\n' "$mock_details" >&2
	fi
}

function /usr/bin/plutil()
{
	cat "${@: -1}"
}

check()
{
	local name="$1"
	local expected="$2"
	local file="${3:-/Unreal Toolbox.app}"
	local identifier="${4-com.epicgames.UnrealToolbox}"
	local result
	local status=0

	result="$(
		{
			declare -f fail verify_signature /usr/bin/codesign /usr/bin/plutil
			declare -p identity expected_team_id output_dmg staging_dir mock_details mock_entitlements mock_verify_status
			printf '%s\n' 'verify_signature "$1" "$2"'
		} | /bin/bash -e -s -- "$file" "$identifier" 2>&1
	)" || status=$?
	if [[ "$expected" == "pass" ]]
	then
		[[ "$status" == "0" ]] || fail "$name failed: $result"
	else
		[[ "$status" != "0" ]] || fail "$name accepted an invalid signature"
	fi
	printf 'PASS %s\n' "$name"
}

check 'valid application signature and JIT entitlement' pass
mock_details="${valid_details/$identity/Developer ID Application: Other Company (TESTTEAM01)}"
check 'wrong Developer ID authority' fail
mock_details="${valid_details/TeamIdentifier=TESTTEAM01/TeamIdentifier=0123456789}"
check 'wrong Apple Team ID' fail
mock_details="$(printf '%s\n' "$valid_details" | sed '/^Timestamp=/d')"
check 'missing secure timestamp' fail
mock_details="${valid_details/Identifier=com.epicgames.UnrealToolbox/Identifier=com.example.other}"
check 'wrong bundle identifier' fail
mock_details="${valid_details/flags=0x10000(runtime)/flags=0x0(none)}"
check 'missing hardened runtime' fail
mock_details="$valid_details"
mock_entitlements='{"com.apple.security.cs.allow-jit":true,"com.apple.security.cs.disable-library-validation":true}'
check 'unexpected additional entitlement' fail
mock_entitlements='{"com.apple.security.cs.allow-jit":false}'
check 'disabled JIT entitlement' fail
mock_entitlements='{}'
check 'missing JIT entitlement' fail
mock_entitlements='{"com.apple.security.cs.allow-jit":true}'
mock_verify_status=1
check 'cryptographic verification failure' fail
mock_verify_status=0
check 'valid nested Mach-O signature' pass /libcoreclr.dylib ''
mock_details="$(printf '%s\n' "$valid_details" | sed '/^CodeDirectory=/d; /^CodeDirectory /d; s/^Identifier=.*/Identifier=com.epicgames.UnrealToolbox.dmg/')"
check 'valid DMG signature without runtime flag' pass "$output_dmg" com.epicgames.UnrealToolbox.dmg

printf '12 signing contract checks passed\n'
