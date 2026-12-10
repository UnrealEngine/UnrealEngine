// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "DataWrappers/ChaosVDParticleDataWrapper.h"
#include "Math/Quat.h"
#include "Math/Vector.h"

struct FChaosVDRecording;
struct FChaosVDSolverFrameData;

namespace UE::ChaosVDToolset
{

/** Summary of one particle seen anywhere in a solver's recorded frames. */
struct FParticleCatalogEntry
{
	int32 SolverId = INDEX_NONE;
	int32 ParticleIndex = INDEX_NONE;
	FString DebugName;
	FString OwnerName;
	FString ComponentName;
	EChaosVDParticleType Type = EChaosVDParticleType::Unknown;
	int32 FirstSolverFrame = INDEX_NONE;
	int32 LastSolverFrame = INDEX_NONE;
	int32 UpdateCount = 0;
};

/** Particles keyed by solver id, then by particle index. */
using FParticleCatalog = TMap<int32, TMap<int32, FParticleCatalogEntry>>;

/** Per-solver frame facts that do not depend on a particle. */
struct FSolverSummary
{
	int32 SolverId = INDEX_NONE;
	FString Name;
	bool bIsServer = false;
	int32 FrameCount = 0;
	int32 KeyFrameCount = 0;
	int32 ResimFrameCount = 0;
	int32 FramesWithNetworkTickOffset = 0;
	int32 FirstInternalFrame = INDEX_NONE;
	int32 LastInternalFrame = INDEX_NONE;
};

/** Returns the solver summaries of a recording, sorted by solver id. */
TArray<FSolverSummary> GatherSolverSummaries(FChaosVDRecording& Recording);

/** Scans every recorded frame of every solver and lists the particles it wrote. */
void BuildParticleCatalog(FChaosVDRecording& Recording, FParticleCatalog& OutCatalog);

/**
 * Returns the server physics frame for a solver frame, using CVD's alignment: the server's offset is 0 and a client
 * adds its NetworkTickOffset. INDEX_NONE when the frame lacks the traced data needed.
 */
int32 CalculateServerFrame(const FChaosVDSolverFrameData& FrameData, bool bIsServerSolver);

/** Returns the number of recorded frames for a solver, or 0 when it does not exist. */
int32 GetSolverFrameCount(FChaosVDRecording& Recording, int32 SolverId);

} // namespace UE::ChaosVDToolset
