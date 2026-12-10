// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimParityScrubState.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "IRewindDebuggerExtension.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class UMaterialInterface;
class USkeletalMeshComponent;
class UWorld;
struct FAnimParityFrameResult;

namespace UE::AnimParity::Editor
{

/**
 * While the Rewind Debugger scrubs, shows each comparison's Candidate pose as a ghost over the Baseline, both roots with
 * their last second of path, and the bone table's selection colored by local error. Works on finished recordings too.
 */
class FAnimParityPoseReplay : public IRewindDebuggerExtension
{
public:
	explicit FAnimParityPoseReplay(const TSharedRef<FAnimParityScrubState>& InScrubState);
	virtual ~FAnimParityPoseReplay();

	//~ Begin IRewindDebuggerExtension interface
	virtual FString GetName() override;
	virtual void Update(float DeltaTime, IRewindDebugger* RewindDebugger) override;
	virtual void AnalysisSessionClosed(IRewindDebugger* RewindDebugger) override;
	virtual void Clear(IRewindDebugger* RewindDebugger) override;
	//~ End IRewindDebuggerExtension interface

private:
	struct FRootDrawing
	{
		FTransform BaselineRoot;
		FTransform CandidateRoot;
		TArray<FVector> BaselineTrail;
		TArray<FVector> CandidateTrail;
	};

	struct FSkeletonDrawing
	{
		TArray<FVector> BaselineJoints;
		TArray<FVector> CandidateJoints;
		TArray<int32> ParentIndices;
		TArray<float> LocalErrorCm;
		TArray<int32> BonesToDraw;
		int32 SelectedBone = INDEX_NONE;
	};

	/** A Candidate pose read from the trace, applied to its ghost once the trace providers are unlocked. */
	struct FGhostPose
	{
		uint64 CandidateComponentId = 0;
		uint64 MeshId = 0;
		FString MeshPath;
		TArray<FTransform> Pose;
		FTransform ComponentToWorld;
		int32 LodIndex = 0;
	};

	struct FGhost
	{
		TWeakObjectPtr<AActor> Actor;
		TWeakObjectPtr<USkeletalMeshComponent> Component;
		uint64 MeshId = 0;
	};

	void Rebuild(IRewindDebugger& InRewindDebugger, UWorld& InWorld);
	void BuildSkeletonDrawing(uint64 InSubjectId, const FAnimParityFrameResult& InResult, TConstArrayView<int32> InParentIndices,
		TArray<FVector>&& InBaselineJoints, TArray<FVector>&& InCandidateJoints);
	void ShowGhost(const FGhostPose& InGhostPose, UWorld& InWorld);
	void DrawRoots(UWorld& InWorld) const;
	void DrawSkeleton(UWorld& InWorld) const;
	FGhost* FindOrSpawnGhost(uint64 InCandidateComponentId, UWorld& InWorld);
	UMaterialInterface* GetGhostMaterial();
	void HideGhosts();
	void DestroyGhosts();
	void Reset();

	TSharedRef<FAnimParityScrubState> ScrubState;

	// Keyed by the Candidate's shadow mesh component id.
	TMap<uint64, FGhost> Ghosts;
	TWeakObjectPtr<UWorld> GhostWorld;
	TStrongObjectPtr<UMaterialInterface> GhostMaterial;

	// Debug lines last one frame, so what the last rebuild measured is drawn again every update.
	TArray<FRootDrawing> RootDrawings;
	TOptional<FSkeletonDrawing> SkeletonDrawing;

	double BuiltScrubTime = -1.0;
	uint32 BuiltStateVersion = 0;
	double BuiltAnalyzedDuration = 0.0;
};

} // namespace UE::AnimParity::Editor
