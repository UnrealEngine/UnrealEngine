// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

/**
 * UE59 AIX-1: agent mode, one switch for "a machine is driving this process".
 *
 * `-AgentMode` on the command line, or `UE_AGENT_MODE=1` in the environment (so child processes inherit it), turns on, when
 * FCommandLine::Set first sees it:
 *   - the switches it implies, appended to the command line when missing: -AgentMode -unattended -nosplash -nopause, and
 *     -RenderOffScreen unless -nullrhi is given; -JsonStdOut (unless -AgentModeTextStdOut) and -FullStdOutLogOutput (AIX-5);
 *   - on Windows the error mode for this process and its children (no "program stopped working" or critical-error boxes);
 *   - UE_AGENT_MODE=1 in the environment, for every process this one starts;
 *   - never-modal dialogs (AIX-2: FWindowsPlatformMisc::MessageBoxExt answers with the default and logs it);
 *   - the run result file and UE_RUN markers (AIX-3, Misc/RunResult.h);
 *   - a logged random seed (AIX-13): after engine init FMath::RandInit/SRandInit get -AgentSeed=<n>, or a seed derived from
 *     the clock, printed as `UE_RUN SEED <n>`, so passing that -AgentSeed= again repeats the run's random choices.
 * Without the switch nothing changes.
 */
namespace UE::AgentMode
{
	/** True when agent mode is on (also inherited). False before FCommandLine::Set has run. */
	CORE_API bool IsEnabled();

	/**
	 * R4 A10: true when this process only inherited agent mode from an agent-mode parent (UE_AGENT_MODE=1 with
	 * UE_AGENT_MODE_PARENT set, no -AgentMode of its own): dialogs and error boxes stay suppressed, but it gets no implied
	 * switches, no result or instance file, no hang default and no mangled-argument exit. -NoAgentMode or UE_AGENT_MODE=0
	 * turns agent mode off entirely.
	 */
	CORE_API bool IsInherited();

	/** The run's seed (AIX-13): -AgentSeed=<n>, or the one derived at start-up. 0 outside agent mode. */
	CORE_API uint32 GetSeed();

	namespace Private
	{
		/**
		 * Called by FCommandLine::Set with its buffer. When agent mode is requested, appends the implied switches (within
		 * Capacity characters, including the terminator) and prepares the process once. Returns true when agent mode is on.
		 */
		CORE_API bool ApplyToCommandLine(TCHAR* CommandLine, int32 Capacity);
	}
}
