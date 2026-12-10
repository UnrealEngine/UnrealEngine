// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Set.h"
#include "DNA3RigLODs.h"
#include "Misc/Optional.h"
#include "Streaming/StreamableRenderResourceState.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtr.h"

class USkeletalMeshComponent;

// A skeletal mesh's LOD, as a node tells it.
struct FRL5MeshLOD
{
	int32 Value = 0;
};

// A LOD of the rig, below the rig's number of LODs.
struct FRL5RigLOD
{
	uint32 Value = 0;
};

// The rig LOD MeshLOD is evaluated at under LODLimit, a limit held to the rig: a negative mesh LOD as 0, by
// FDNA3LODLimit::EvaluatedLODOf.
RL5MODULE_API FRL5RigLOD ToRigLOD(FRL5MeshLOD MeshLOD, const FDNA3LODLimit& LODLimit);

// A skeletal mesh's streaming state by the asset's LOD index: the finest LOD the engine asked for and the finest resident.
struct FRL5MeshStreamingState
{
	FRL5MeshLOD RequestedFirstLOD;
	FRL5MeshLOD ResidentFirstLOD;
};

// State by the asset's LOD index, unset where it is not valid. The state counts LODs from the coarsest:
// LODCountToAssetFirstLODIdx makes a number of them the asset's index of the finest, AssetLODBias + MaxNumLODs less the
// number - the asset's LODs a cook left out of the render resource counted -, the engine's arithmetic used as it stands.
RL5MODULE_API TOptional<FRL5MeshStreamingState> ToMeshStreamingState(const FStreamableRenderResourceState& State);

// The LOD a node tells for its real MeshLOD: State's requested first LOD where it is finer than its resident first LOD and
// than MeshLOD, so the rig of a LOD the engine streams in is made ahead of the update that finds it; else MeshLOD. Never
// coarser than MeshLOD, and finer only as far as the request; a request withdrawn tells MeshLOD again, and the LOD it
// told goes out of use as any LOD a node stops telling, the eviction delay behind its last tell.
RL5MODULE_API FRL5MeshLOD LODToTellOf(FRL5MeshLOD MeshLOD, TOptional<FRL5MeshStreamingState> State);

// The mesh LODs in use and the components that asked for the rig. A mesh LOD is in use from its telling to the unload
// delay behind the frame end that stamps it, as the last Sample found. Game thread.
class FRL5KeptAlive
{
public:
	// MeshLOD in use this frame, a negative one as 0, none where unset; Component (optional) joins the askers either way.
	// Whether a LOD is told for the first time since the last frame end.
	bool Tell(TOptional<FRL5MeshLOD> MeshLOD, USkeletalMeshComponent* Component);
	// Drops the entries stamped longer than EvictionDelay before NowSeconds (at 0 or less, every stamped one but at
	// NowSeconds) and keeps the finest left.
	void Sample(double NowSeconds, double EvictionDelay);
	// The last Sample's finest mesh LOD in use; unset where none is.
	TOptional<FRL5MeshLOD> GetFinest() const;
	// No entry, told or stamped.
	bool IsEmpty() const;
	// Stamps the LODs told since the last frame end. Only the frame end takes the frame's telling: an Advance also runs
	// mid-frame, from the compiling manager's Finish.
	void OnEndFrame(double NowSeconds);
	// The engine's join of each live asker's evaluation, over a copy, its post-evaluation run: whether one had a task.
	// It stands behind its callers' state and frame-end checks, as a join first would wait for every component at every
	// frame end; where it answers true the caller returns, having used nothing it read before the join. OnJoined is handed
	// the number of live askers joined.
	bool JoinEvaluations(TFunctionRef<void(uint32 NumJoined)> OnJoined);
	bool HasLiveComponent() const;
	// Drops the collected askers.
	void PruneComponents();
	void EmptyComponents();

private:
	friend struct FRL5SharedRigsTestSeam;

	struct FEntry
	{
		FRL5MeshLOD MeshLOD;
		double Seconds = 0.0;
		// Cleared by OnEndFrame alone.
		bool bSinceLastFrameEnd = true;
	};

	TArray<FEntry, TInlineAllocator<4>> Entries;
	TSet<TWeakObjectPtr<USkeletalMeshComponent>> Components;
	TOptional<FRL5MeshLOD> Finest;
};
