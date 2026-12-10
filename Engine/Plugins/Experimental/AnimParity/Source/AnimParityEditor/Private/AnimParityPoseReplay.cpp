// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityPoseReplay.h"

#include "AnimParityProvider.h"
#include "AnimParityTraceUtils.h"
#include "Common/ProviderLock.h"
#include "Components/SkeletalMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "IAnimationProvider.h"
#include "IGameplayProvider.h"
#include "IRewindDebugger.h"
#include "Materials/MaterialInterface.h"
#include "ReferenceSkeleton.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Frames.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::AnimParity::Editor
{

namespace
{
	constexpr double RootTrailSeconds = 1.0;
	constexpr float RootAxisLength = 20.0f;
	constexpr float MarkerRadius = 3.0f;
	constexpr int32 SphereSegments = 8;
	constexpr float ThinLine = 1.0f;
	constexpr float ThickLine = 2.5f;
	constexpr bool bPersistentLines = false;
	constexpr float OneFrameLifeTime = -1.0f;
	constexpr uint8 DrawInFront = SDPG_Foreground;

	// Local error at which a drawn bone turns fully red. Half of it is yellow and zero is green.
	constexpr float SkeletonColorScaleCm = 5.0f;

	// SetForcedLOD counts from one, with zero meaning automatic.
	constexpr int32 ForcedLodOffset = 1;

	const FColor BaselineColor(255, 140, 30);
	const FColor CandidateColor(40, 160, 255);

	FColor GetErrorColor(float InErrorCm)
	{
		const float Alpha = FMath::Clamp(InErrorCm / SkeletonColorScaleCm, 0.0f, 1.0f);
		const FLinearColor Green(0.1f, 0.8f, 0.1f);
		const FLinearColor Yellow(1.0f, 0.85f, 0.0f);
		const FLinearColor Red(1.0f, 0.15f, 0.1f);
		const FLinearColor Color = Alpha < 0.5f ? FMath::Lerp(Green, Yellow, Alpha * 2.0f) : FMath::Lerp(Yellow, Red, (Alpha - 0.5f) * 2.0f);
		return Color.ToFColor(true);
	}

	TArray<FVector> ToWorldJoints(TConstArrayView<FTransform> InPose, const FTransform& InComponentToWorld)
	{
		TArray<FVector> Joints;
		Joints.Reserve(InPose.Num());
		for (const FTransform& Bone : InPose)
		{
			Joints.Add(InComponentToWorld.TransformPosition(Bone.GetLocation()));
		}
		return Joints;
	}

	/** World-space root bone positions of every pose the component traced in the time range, oldest first. */
	TArray<FVector> ReadRootTrail(const IAnimationProvider& InAnimationProvider, uint64 InComponentId, double InStartTime, double InEndTime)
	{
		TArray<FVector> Trail;
		TArray<FTransform> Pose;
		InAnimationProvider.ReadSkeletalMeshPoseTimeline(InComponentId, [&InAnimationProvider, InStartTime, InEndTime, &Trail, &Pose](const IAnimationProvider::SkeletalMeshPoseTimeline& InTimeline, bool bHasCurves)
		{
			InTimeline.EnumerateEvents(InStartTime, InEndTime, [&InAnimationProvider, &Trail, &Pose](double InEventStart, double InEventEnd, uint32 InDepth, const FSkeletalMeshPoseMessage& InMessage)
			{
				FTransform ComponentToWorld;
				if (ReadPose(InAnimationProvider, InMessage, ComponentToWorld, Pose))
				{
					Trail.Add(ComponentToWorld.TransformPosition(Pose[0].GetLocation()));
				}
				return TraceServices::EEventEnumerate::Continue;
			});
		});
		return Trail;
	}

	void DrawTrail(UWorld& InWorld, const TArray<FVector>& InTrail, const FColor& InColor)
	{
		for (int32 PointIndex = 1; PointIndex < InTrail.Num(); ++PointIndex)
		{
			DrawDebugLine(&InWorld, InTrail[PointIndex - 1], InTrail[PointIndex], InColor, bPersistentLines, OneFrameLifeTime, DrawInFront, ThinLine);
		}
	}
}

FAnimParityPoseReplay::FAnimParityPoseReplay(const TSharedRef<FAnimParityScrubState>& InScrubState)
	: ScrubState(InScrubState)
{
}

FAnimParityPoseReplay::~FAnimParityPoseReplay() = default;

FString FAnimParityPoseReplay::GetName()
{
	return TEXT("AnimParityPoseReplay");
}

void FAnimParityPoseReplay::Update(float DeltaTime, IRewindDebugger* RewindDebugger)
{
	const bool bScrubbing = RewindDebugger && !RewindDebugger->IsPIESimulating() && RewindDebugger->GetRecordingDuration() > 0.0;
	UWorld* const World = bScrubbing ? RewindDebugger->GetWorldToVisualize() : nullptr;
	if (World == nullptr)
	{
		HideGhosts();
		RootDrawings.Reset();
		SkeletonDrawing.Reset();
		BuiltScrubTime = -1.0;
		return;
	}

	if (World != GhostWorld.Get())
	{
		DestroyGhosts();
		GhostWorld = World;
		BuiltScrubTime = -1.0;
	}

	const TraceServices::IAnalysisSession* const Session = RewindDebugger->GetAnalysisSession();
	const double ScrubTime = RewindDebugger->CurrentTraceTime();
	const double AnalyzedDuration = Session ? GetAnalyzedDuration(*Session) : 0.0;
	if (ScrubTime != BuiltScrubTime || ScrubState->Version != BuiltStateVersion || AnalyzedDuration != BuiltAnalyzedDuration)
	{
		BuiltScrubTime = ScrubTime;
		BuiltStateVersion = ScrubState->Version;
		BuiltAnalyzedDuration = AnalyzedDuration;
		Rebuild(*RewindDebugger, *World);
	}

	DrawRoots(*World);
	DrawSkeleton(*World);
}

void FAnimParityPoseReplay::AnalysisSessionClosed(IRewindDebugger* RewindDebugger)
{
	Reset();
}

void FAnimParityPoseReplay::Clear(IRewindDebugger* RewindDebugger)
{
	Reset();
}

void FAnimParityPoseReplay::Rebuild(IRewindDebugger& InRewindDebugger, UWorld& InWorld)
{
	HideGhosts();
	RootDrawings.Reset();
	SkeletonDrawing.Reset();

	const TraceServices::IAnalysisSession* const Session = InRewindDebugger.GetAnalysisSession();
	TraceServices::FFrame Frame;
	if (Session == nullptr || !FindGameFrame(*Session, BuiltScrubTime, Frame))
	{
		return;
	}

	const FAnimParityProvider* const ParityProvider = FAnimParityProvider::Find(*Session);
	const IAnimationProvider* const AnimationProvider = FindAnimationProvider(*Session);
	const IGameplayProvider* const GameplayProvider = FindGameplayProvider(*Session);
	if (ParityProvider == nullptr || AnimationProvider == nullptr || GameplayProvider == nullptr)
	{
		return;
	}

	struct FSubjectFrame
	{
		uint64 SubjectId = 0;
		FAnimParityFrameResult Result;
		TArray<int32> ParentIndices;
	};

	// Measured before the animation provider is locked below, since measuring takes that lock itself.
	TArray<FSubjectFrame, TInlineAllocator<4>> SubjectFrames;
	{
		TraceServices::FProviderReadScopeLock ParityReadScope(*ParityProvider);
		TArray<uint64, TInlineAllocator<4>> SubjectIds;
		ParityProvider->EnumerateSubjects([&SubjectIds](uint64 InSubjectId) { SubjectIds.Add(InSubjectId); });
		for (const uint64 SubjectId : SubjectIds)
		{
			FSubjectFrame SubjectFrame;
			SubjectFrame.SubjectId = SubjectId;
			if (ParityProvider->FindFrameResult(SubjectId, Frame.StartTime, Frame.EndTime, SubjectFrame.Result))
			{
				if (SubjectId == ScrubState->SelectedSubjectId && SubjectFrame.Result.bPaired)
				{
					SubjectFrame.ParentIndices = TArray<int32>(ParityProvider->FindMeshParentIndices(SubjectFrame.Result.BaselineMeshId));
				}
				SubjectFrames.Add(MoveTemp(SubjectFrame));
			}
		}
	}

	// Ghosts load assets and spawn actors, so they are shown once the providers are unlocked.
	TArray<FGhostPose, TInlineAllocator<4>> GhostPoses;
	{
		TraceServices::FProviderReadScopeLock AnimationReadScope(*AnimationProvider);
		TraceServices::FProviderReadScopeLock GameplayReadScope(*GameplayProvider);
		for (const FSubjectFrame& SubjectFrame : SubjectFrames)
		{
			const FAnimParityFrameMarker& Marker = SubjectFrame.Result.Marker;
			const FWorldInfo* const WorldInfo = GameplayProvider->FindWorldInfoFromObject(Marker.CandidateComponentId);
			if (WorldInfo == nullptr || !InRewindDebugger.ShouldDisplayWorld(WorldInfo->Id))
			{
				continue;
			}

			FSkeletalMeshPoseMessage BaselineMessage;
			FSkeletalMeshPoseMessage CandidateMessage;
			FTransform BaselineToWorld;
			FTransform CandidateToWorld;
			TArray<FTransform> BaselinePose;
			TArray<FTransform> CandidatePose;
			const bool bHasBaseline = FindFramePose(*AnimationProvider, Marker.BaselineComponentId, Marker, BaselineMessage)
				&& ReadPose(*AnimationProvider, BaselineMessage, BaselineToWorld, BaselinePose);
			const bool bHasCandidate = FindFramePose(*AnimationProvider, Marker.CandidateComponentId, Marker, CandidateMessage)
				&& ReadPose(*AnimationProvider, CandidateMessage, CandidateToWorld, CandidatePose);
			if (!bHasCandidate)
			{
				continue;
			}

			if (ScrubState->bShowCandidateGhost)
			{
				FGhostPose& GhostPose = GhostPoses.AddDefaulted_GetRef();
				GhostPose.CandidateComponentId = Marker.CandidateComponentId;
				GhostPose.MeshId = CandidateMessage.MeshId;
				if (const FObjectInfo* const MeshInfo = GameplayProvider->FindObjectInfo(CandidateMessage.MeshId))
				{
					GhostPose.MeshPath = MeshInfo->PathName;
				}
				GhostPose.Pose = CandidatePose;
				GhostPose.ComponentToWorld = CandidateToWorld;
				GameplayProvider->GetObjectTransform(Marker.CandidateComponentId, Frame.StartTime, Frame.EndTime, GhostPose.ComponentToWorld);
				GhostPose.LodIndex = CandidateMessage.LodIndex;
			}

			if (!bHasBaseline)
			{
				continue;
			}

			if (ScrubState->bShowRoots)
			{
				FRootDrawing& Drawing = RootDrawings.AddDefaulted_GetRef();
				Drawing.BaselineRoot = BaselinePose[0] * BaselineToWorld;
				Drawing.CandidateRoot = CandidatePose[0] * CandidateToWorld;
				Drawing.BaselineTrail = ReadRootTrail(*AnimationProvider, Marker.BaselineComponentId, Frame.StartTime - RootTrailSeconds, Frame.EndTime);
				Drawing.CandidateTrail = ReadRootTrail(*AnimationProvider, Marker.CandidateComponentId, Frame.StartTime - RootTrailSeconds, Frame.EndTime);
			}

			if (SubjectFrame.SubjectId == ScrubState->SelectedSubjectId && SubjectFrame.Result.bPaired)
			{
				BuildSkeletonDrawing(SubjectFrame.SubjectId, SubjectFrame.Result, SubjectFrame.ParentIndices,
					ToWorldJoints(BaselinePose, BaselineToWorld), ToWorldJoints(CandidatePose, CandidateToWorld));
			}
		}
	}

	for (const FGhostPose& GhostPose : GhostPoses)
	{
		ShowGhost(GhostPose, InWorld);
	}
}

void FAnimParityPoseReplay::BuildSkeletonDrawing(uint64 InSubjectId, const FAnimParityFrameResult& InResult, TConstArrayView<int32> InParentIndices,
	TArray<FVector>&& InBaselineJoints, TArray<FVector>&& InCandidateJoints)
{
	const int32 BoneCount = InResult.Pose.Bones.Num();
	const int32 SelectedBone = ScrubState->SelectedBone;
	if (!InResult.Pose.bHasLocalSpace || SelectedBone < 0 || SelectedBone >= BoneCount || InParentIndices.Num() < BoneCount
		|| InBaselineJoints.Num() < BoneCount || InCandidateJoints.Num() < BoneCount)
	{
		return;
	}

	FSkeletonDrawing Drawing;
	Drawing.SelectedBone = SelectedBone;
	Drawing.BaselineJoints = MoveTemp(InBaselineJoints);
	Drawing.CandidateJoints = MoveTemp(InCandidateJoints);
	Drawing.ParentIndices = TArray<int32>(InParentIndices);
	for (const FBoneDivergence& Bone : InResult.Pose.Bones)
	{
		Drawing.LocalErrorCm.Add(Bone.LocalMarkerErrorCm);
	}

	if (ScrubState->bDrawWholeSkeleton)
	{
		const bool bUseFilter = ScrubState->bFilterActive && ScrubState->FilterSubjectId == InSubjectId;
		for (int32 BoneIndex = 0; BoneIndex < BoneCount; ++BoneIndex)
		{
			if (!bUseFilter || ScrubState->FilteredBones.Contains(BoneIndex))
			{
				Drawing.BonesToDraw.Add(BoneIndex);
			}
		}
	}
	else
	{
		for (int32 BoneIndex = SelectedBone; BoneIndex != INDEX_NONE; BoneIndex = Drawing.ParentIndices[BoneIndex])
		{
			Drawing.BonesToDraw.Add(BoneIndex);
		}
	}
	SkeletonDrawing = MoveTemp(Drawing);
}

void FAnimParityPoseReplay::ShowGhost(const FGhostPose& InGhostPose, UWorld& InWorld)
{
	FGhost* const Ghost = FindOrSpawnGhost(InGhostPose.CandidateComponentId, InWorld);
	USkeletalMeshComponent* const GhostMesh = Ghost ? Ghost->Component.Get() : nullptr;
	if (GhostMesh == nullptr)
	{
		return;
	}

	if (Ghost->MeshId != InGhostPose.MeshId)
	{
		USkeletalMesh* const MeshAsset = TSoftObjectPtr<USkeletalMesh>(FSoftObjectPath(InGhostPose.MeshPath)).LoadSynchronous();
		if (MeshAsset == nullptr)
		{
			return;
		}

		GhostMesh->SetSkeletalMesh(MeshAsset);
		if (UMaterialInterface* const Material = GetGhostMaterial())
		{
			for (int32 MaterialIndex = 0; MaterialIndex < GhostMesh->GetNumMaterials(); ++MaterialIndex)
			{
				GhostMesh->SetMaterial(MaterialIndex, Material);
			}
		}
		Ghost->MeshId = InGhostPose.MeshId;
	}

	// The asset can have changed since the recording.
	const USkeletalMesh* const MeshAsset = GhostMesh->GetSkeletalMeshAsset();
	if (MeshAsset == nullptr || MeshAsset->GetRefSkeleton().GetNum() != InGhostPose.Pose.Num())
	{
		return;
	}

	GhostMesh->GetEditableComponentSpaceTransforms() = InGhostPose.Pose;
	GhostMesh->ApplyEditedComponentSpaceTransforms();
	GhostMesh->SetWorldTransform(InGhostPose.ComponentToWorld, false, nullptr, ETeleportType::TeleportPhysics);
	GhostMesh->SetForcedLOD(InGhostPose.LodIndex + ForcedLodOffset);
	GhostMesh->SetVisibility(true);
	GhostMesh->MarkRenderStateDirty();
}

void FAnimParityPoseReplay::DrawRoots(UWorld& InWorld) const
{
	for (const FRootDrawing& Drawing : RootDrawings)
	{
		DrawTrail(InWorld, Drawing.BaselineTrail, BaselineColor);
		DrawTrail(InWorld, Drawing.CandidateTrail, CandidateColor);
		for (const FTransform* const Root : { &Drawing.BaselineRoot, &Drawing.CandidateRoot })
		{
			DrawDebugCoordinateSystem(&InWorld, Root->GetLocation(), Root->Rotator(), RootAxisLength, bPersistentLines, OneFrameLifeTime, DrawInFront, ThinLine);
		}
		DrawDebugSphere(&InWorld, Drawing.BaselineRoot.GetLocation(), MarkerRadius, SphereSegments, BaselineColor, bPersistentLines, OneFrameLifeTime, DrawInFront, ThinLine);
		DrawDebugSphere(&InWorld, Drawing.CandidateRoot.GetLocation(), MarkerRadius, SphereSegments, CandidateColor, bPersistentLines, OneFrameLifeTime, DrawInFront, ThinLine);
		DrawDebugLine(&InWorld, Drawing.BaselineRoot.GetLocation(), Drawing.CandidateRoot.GetLocation(), FColor::White, bPersistentLines, OneFrameLifeTime, DrawInFront, ThinLine);
	}
}

void FAnimParityPoseReplay::DrawSkeleton(UWorld& InWorld) const
{
	if (!SkeletonDrawing.IsSet())
	{
		return;
	}

	// The Baseline is drawn thick and the Candidate thin, both colored by the bone's local error.
	const FSkeletonDrawing& Drawing = SkeletonDrawing.GetValue();
	for (const int32 BoneIndex : Drawing.BonesToDraw)
	{
		const int32 ParentIndex = Drawing.ParentIndices[BoneIndex];
		if (ParentIndex != INDEX_NONE)
		{
			const FColor Color = GetErrorColor(Drawing.LocalErrorCm[BoneIndex]);
			DrawDebugLine(&InWorld, Drawing.BaselineJoints[ParentIndex], Drawing.BaselineJoints[BoneIndex], Color, bPersistentLines, OneFrameLifeTime, DrawInFront, ThickLine);
			DrawDebugLine(&InWorld, Drawing.CandidateJoints[ParentIndex], Drawing.CandidateJoints[BoneIndex], Color, bPersistentLines, OneFrameLifeTime, DrawInFront, ThinLine);
		}
	}

	DrawDebugSphere(&InWorld, Drawing.BaselineJoints[Drawing.SelectedBone], MarkerRadius, SphereSegments, FColor::White, bPersistentLines, OneFrameLifeTime, DrawInFront, ThinLine);
	DrawDebugSphere(&InWorld, Drawing.CandidateJoints[Drawing.SelectedBone], MarkerRadius, SphereSegments, FColor::White, bPersistentLines, OneFrameLifeTime, DrawInFront, ThinLine);
}

FAnimParityPoseReplay::FGhost* FAnimParityPoseReplay::FindOrSpawnGhost(uint64 InCandidateComponentId, UWorld& InWorld)
{
	if (FGhost* const Existing = Ghosts.Find(InCandidateComponentId))
	{
		if (Existing->Actor.IsValid() && Existing->Component.IsValid())
		{
			return Existing;
		}
		Ghosts.Remove(InCandidateComponentId);
	}

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.bHideFromSceneOutliner = true;
	SpawnParameters.ObjectFlags |= RF_Transient;
	AActor* const Actor = InWorld.SpawnActor<AActor>(SpawnParameters);
	if (Actor == nullptr)
	{
		return nullptr;
	}

	static const FName GhostName("AnimParityCandidateGhost");
	USkeletalMeshComponent* const GhostMesh = NewObject<USkeletalMeshComponent>(Actor, GhostName, RF_Transient);
	GhostMesh->PrimaryComponentTick.bCanEverTick = false;
	GhostMesh->PrimaryComponentTick.bStartWithTickEnabled = false;
	GhostMesh->SetAnimationMode(EAnimationMode::AnimationCustomMode);
	GhostMesh->SetCastShadow(false);
	GhostMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Actor->AddInstanceComponent(GhostMesh);
	GhostMesh->RegisterComponentWithWorld(&InWorld);

	FGhost& Ghost = Ghosts.Add(InCandidateComponentId);
	Ghost.Actor = Actor;
	Ghost.Component = GhostMesh;
	return &Ghost;
}

UMaterialInterface* FAnimParityPoseReplay::GetGhostMaterial()
{
	if (!GhostMaterial)
	{
		GhostMaterial.Reset(LoadObject<UMaterialInterface>(nullptr, TEXT("/AnimParity/M_AnimParityGhost.M_AnimParityGhost")));
	}
	return GhostMaterial.Get();
}

void FAnimParityPoseReplay::HideGhosts()
{
	for (const TPair<uint64, FGhost>& Entry : Ghosts)
	{
		if (USkeletalMeshComponent* const GhostMesh = Entry.Value.Component.Get())
		{
			GhostMesh->SetVisibility(false);
		}
	}
}

void FAnimParityPoseReplay::DestroyGhosts()
{
	for (const TPair<uint64, FGhost>& Entry : Ghosts)
	{
		if (AActor* const Actor = Entry.Value.Actor.Get())
		{
			Actor->Destroy();
		}
	}
	Ghosts.Reset();
}

void FAnimParityPoseReplay::Reset()
{
	DestroyGhosts();
	RootDrawings.Reset();
	SkeletonDrawing.Reset();
	BuiltScrubTime = -1.0;
	ScrubState->SelectedSubjectId = 0;
	ScrubState->SelectedBone = INDEX_NONE;
}

} // namespace UE::AnimParity::Editor
