#!/bin/bash
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
# Run with workspace, ushell script, detected SDK root, inherited SDK root, and discovery notice.
# The second invocation is sourced as bash's interactive init file, after opening the terminal.
if [ "${BASH_SOURCE[0]}" = "$0" ]; then
	export UGS_LAUNCH_WORKSPACE="${1:?Missing workspace}"
	export UGS_LAUNCH_USHELL="${2:?Missing ushell script}"
	export UGS_LAUNCH_AUTOSDK="${3:-}"
	export UGS_LAUNCH_INHERITED_SDK="${4:-}"
	export UGS_LAUNCH_NOTICE="${5:-}"
	# Match ushell.sh: use the user's bash, rather than forcing Apple's old /bin/bash.
	# Pass the init file through a descriptor, like ushell.sh, to keep its long path out of the title.
	exec -a ushell bash --init-file <(cat -- "${BASH_SOURCE[0]}") -i
fi

# Terminal echoes the launch command before bash starts. Clear that new session's screen and
# scrollback before ushell renders its banner; ushell's own clear preserves the launch scrollback.
if [ -t 1 ]; then printf '\033[H\033[2J\033[3J'; fi

# Match ushell.sh's usual startup order. Shell configuration takes precedence over detection.
if [ -f "$HOME/.bashrc" ]; then source "$HOME/.bashrc"; fi
if ! cd -- "$UGS_LAUNCH_WORKSPACE"; then return 1; fi
UGS_USHELL_NOTICE=""
if [ -z "${UE_SDKS_ROOT:-}" ]; then
	if [ -n "$UGS_LAUNCH_INHERITED_SDK" ]; then
		export UE_SDKS_ROOT="$UGS_LAUNCH_INHERITED_SDK"
	elif [ -n "$UGS_LAUNCH_AUTOSDK" ]; then
		export UE_SDKS_ROOT="$UGS_LAUNCH_AUTOSDK"
		UGS_USHELL_NOTICE="Found AutoSDK root; UE_SDKS_ROOT set to $UE_SDKS_ROOT"
	elif [ -n "$UGS_LAUNCH_NOTICE" ]; then
		UGS_USHELL_NOTICE="$UGS_LAUNCH_NOTICE"
	fi
fi

# These variables belong to the launcher, not to the user's resulting ushell environment.
UGS_USHELL_SOURCE="$UGS_LAUNCH_USHELL"
unset UGS_LAUNCH_WORKSPACE UGS_LAUNCH_USHELL UGS_LAUNCH_AUTOSDK UGS_LAUNCH_INHERITED_SDK UGS_LAUNCH_NOTICE
set --
source "$UGS_USHELL_SOURCE"
# ushell's screen clear also pushes a blank screen into Terminal's scrollback. Drop startup
# scrollback once boot finishes, keeping the rendered ushell screen and the prompt below it.
if [ -t 1 ]; then printf '\033[3J'; fi
# ushell clears the terminal during startup; print afterwards so the message stays visible.
if [ -n "$UGS_USHELL_NOTICE" ]; then printf '%s\n' "$UGS_USHELL_NOTICE"; fi
unset UGS_USHELL_SOURCE UGS_USHELL_NOTICE
