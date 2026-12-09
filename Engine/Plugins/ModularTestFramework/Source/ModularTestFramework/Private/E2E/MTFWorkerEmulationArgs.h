// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace UE::MTF::E2E
{
	// Per-role worker args that mimic a slow or lossy host: -MTF.E2E.<Server|Client>WorkerFrameCap=<fps> (t.MaxFPS; 0 = no cap) and
	// -MTF.E2E.<Server|Client>WorkerNetEmulation="PktLag=100 PktLoss=5". They follow the suite's args. A Pkt* setting is read from the first
	// occurrence, so the suite's own -PktLag= wins; for -ini: (the frame cap) the later arg wins, so the cap overrides a suite's own t.MaxFPS -ini:.
	// Returns the args with a leading blank, or empty. -MTF.E2E.WorkerEmulationArgs=0 turns all four off. Invalid values warn and add nothing.
	FString BuildWorkerEmulationArgs(bool bServer, const TCHAR* CommandLine);

	// The parts of BuildWorkerEmulationArgs for one value, for a suite's own per-suite args (GetExtraServerCmdlineArgs).
	FString BuildWorkerFrameCapArgs(const FString& Value);

	FString BuildWorkerNetEmulationArgs(const FString& Value);

	// The t.MaxFPS the launch strategy put on a worker line (-ini:Engine:[SystemSettings]:t.MaxFPS=<n>, last one wins like the config does); 0 when absent or not 1 to 1000.
	float ParseWorkerFrameCap(const TCHAR* CommandLine);

	// Call after engine init. On a client worker whose line carries a frame cap: engine init applies the user's frame rate limit over the -ini: t.MaxFPS,
	// so this sets that limit (not saved) and t.MaxFPS to the cap again. Dedicated servers keep the launch value.
	void ApplyClientWorkerFrameCap();

	// Folds the worker emulation args into a claim identity, so a warm worker started under other args is never claimed. Unchanged when no emulation arg is set.
	FGuid FoldWorkerEmulationIntoConfigGuid(const FGuid& ConfigGuid);
}
