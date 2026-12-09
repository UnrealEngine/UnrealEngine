// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformableBase/DeformableSimulationProxyBase.h"
#include "Components/SkinnedMeshComponent.h"
#include "Containers/BitArray.h"
#include "Misc/ScopeExit.h"
#include "Engine/SkinnedAsset.h"
#include "HAL/IConsoleManager.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "HAL/PlatformTime.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#if INTEL_ISPC
#include "DeformableSimulationProxyBase.ispc.generated.h"

static_assert(sizeof(ispc::FVector3f) == sizeof(FVector3f), "sizeof(ispc::FVector3f) != sizeof(FVector3f)");
static_assert(sizeof(ispc::FTransform) == sizeof(FTransform), "sizeof(ispc::FTransform) != sizeof(FTransform)");
#endif

namespace UE::Chaos::Deformable
{
	void FDeformableSimulationProxyParallelTaskBase::DoTask(ENamedThreads::Type /*CurrentThread*/, const FGraphEventRef& /*MyCompletionGraphEvent*/)
	{
		Proxy.ExecuteParallelTask(Type);
	}

	float FDeformableSimulationProxyBase::GetSmoothedDeltaTime(float DeltaTime, float PrevDeltaTime, float DeltaTimeDecay, bool bAllowSmoothing)
	{
		static IConsoleVariable* const UseTimeStepSmoothingCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.ChaosCloth.UseTimeStepSmoothing"));
		const bool bUseTimeStepSmoothing = bAllowSmoothing && (UseTimeStepSmoothingCVar ? UseTimeStepSmoothingCVar->GetBool() : true);
		const float ValidPrevDeltaTime = PrevDeltaTime > 0.f ? PrevDeltaTime : DeltaTime;
		return ValidPrevDeltaTime + (DeltaTime - ValidPrevDeltaTime) * (bUseTimeStepSmoothing ? DeltaTimeDecay : 1.f);
	}

	bool FDeformableSimulationProxyBase::IsTeleport(float DeltaTime, float MaxDeltaTime, EClothingTeleportMode TeleportMode)
	{
		static const IConsoleVariable* const CVarMaxDeltaTimeTeleportMultiplier = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Cloth.MaxDeltaTimeTeleportMultiplier"));
		constexpr float MaxDeltaTimeTeleportMultiplierDefault = 1.5f;
		const float MaxDeltaTimeTeleportMultiplier = CVarMaxDeltaTimeTeleportMultiplier ? CVarMaxDeltaTimeTeleportMultiplier->GetFloat() : MaxDeltaTimeTeleportMultiplierDefault;
		return DeltaTime > MaxDeltaTime * MaxDeltaTimeTeleportMultiplier || TeleportMode >= EClothingTeleportMode::Teleport;
	}

	float FDeformableSimulationProxyBase::CalculateHitchVelocityScale(float DeltaTime, float MaxDeltaTime, bool bTeleport, bool bReset)
	{
		// Set to 0 when teleporting and 1 when resetting to match the internal solver's behavior
		return (!bTeleport && !bReset && DeltaTime > 0.f) ? FMath::Min(DeltaTime, MaxDeltaTime) / DeltaTime : (bReset ? 1.f : 0.f);
	}

	double FDeformableSimulationProxyBase::CalculateSolverVelocityScale(float HitchVelocityScale, float SmoothedDeltaTime, float DeltaTime, bool bReset)
	{
		return (!bReset && DeltaTime > 0.f) ? (double)HitchVelocityScale * (double)SmoothedDeltaTime / (double)DeltaTime : 1.;
	}

	void FDeformableSimulationProxyBase::UpdateSimulationTime(double StartTime, float PrevSimulationTime)
	{
		const float CurrSimulationTime = (float)((FPlatformTime::Seconds() - StartTime) * 1000.);
		constexpr float SimulationTimeDecay = 0.03f;  // 0.03 seems to provide a good rate of update for the instant average
		SimulationTime = PrevSimulationTime > 0.f ? PrevSimulationTime + (CurrSimulationTime - PrevSimulationTime) * SimulationTimeDecay : CurrSimulationTime;
	}

	namespace DeformableSimulationProxyBasePrivate
	{
	/** Transform simulated positions and normals back into the reference bone space, and return whether they're all finite (always true when bCheckFinite is false). */
	static bool TransformSimulationDataToReferenceSpace(
		TArrayView<FVector3f> InOutPositions,
		TArrayView<FVector3f> InOutNormals,
		const FTransform& ReferenceSpaceTransform,
		double LocalSpaceScale,
		bool bCheckFinite,
		bool bUseISPC)
	{
		check(InOutPositions.Num() == InOutNormals.Num());

		bool bIsFinite = true;
#if INTEL_ISPC
		if (bUseISPC)
		{
			if (bCheckFinite)
			{
				bIsFinite = ispc::TransformSimulDataAndCheckFinite(
					(ispc::FVector3f*)InOutPositions.GetData(),
					(ispc::FVector3f*)InOutNormals.GetData(),
					(const ispc::FTransform&)ReferenceSpaceTransform,
					LocalSpaceScale,
					InOutPositions.Num());
			}
			else
			{
				ispc::TransformSimulData(
					(ispc::FVector3f*)InOutPositions.GetData(),
					(ispc::FVector3f*)InOutNormals.GetData(),
					(const ispc::FTransform&)ReferenceSpaceTransform,
					LocalSpaceScale,
					InOutPositions.Num());
			}
			return bIsFinite;
		}
#endif
		for (int32 Index = 0; Index < InOutPositions.Num(); ++Index)
		{
			InOutPositions[Index] = FVector3f(ReferenceSpaceTransform.InverseTransformPosition(LocalSpaceScale * FVector(InOutPositions[Index])));
			InOutNormals[Index] = FVector3f(ReferenceSpaceTransform.InverseTransformVector(FVector(-InOutNormals[Index])));
			if (bCheckFinite)
			{
				bIsFinite = bIsFinite && !InOutPositions[Index].ContainsNaN() && !InOutNormals[Index].ContainsNaN();
			}
		}
		return bIsFinite;
	}
	}  // namespace DeformableSimulationProxyBasePrivate

	FDeformableSimulationProxyBase::FSimulationGroupsWriteResult FDeformableSimulationProxyBase::WriteSimulationGroups(
		TConstArrayView<FSimulationGroup> SimulationGroups,
		TFunctionRef<void(int32 PieceIndex, FSimulationPieceOutput& OutPieceOutput)> GetPieceOutput,
		const FSimulationGroupsWriteContext& Context,
		TMap<int32, FClothSimulData>& OutSimulationData)
	{
		FSimulationGroupsWriteResult Result;

		// Cleanup the owned data that isn't recomposed on exit, so that the render vertex factory won't run unnecessarily
		TBitArray<TInlineAllocator<16>> SimulationGroupIdsToRemove;
		auto FlagForRemovalOnExit = [&SimulationGroupIdsToRemove](const int32 SimulationGroupId, bool bRemove)
			{
				constexpr bool bRemoveDefault = false;  // Only remove owned data
				SimulationGroupIdsToRemove.SetNum(FMath::Max(SimulationGroupIdsToRemove.Num(), SimulationGroupId + 1), bRemoveDefault);
				SimulationGroupIdsToRemove[SimulationGroupId] = bRemove;
			};
		for (const FSimulationGroup& SimulationGroup : SimulationGroups)
		{
			FlagForRemovalOnExit(SimulationGroup.SimulationGroupId, true);  // Flag for removal all owned data until it has been successfully recomposed
		}
		ON_SCOPE_EXIT
			{
				for (TMap<int32, FClothSimulData>::TIterator It = OutSimulationData.CreateIterator(); It; ++It)
				{
					const int32 SimulationGroupId = It.Key();
					if (SimulationGroupIdsToRemove.IsValidIndex(SimulationGroupId) && SimulationGroupIdsToRemove[SimulationGroupId])
					{
						It.RemoveCurrent();
					}
				}
			};

		// Check if our bone map is actually valid, if not there is no simulation data to build
		check(Context.OwnerComponent);
		const USkinnedMeshComponent& OwnerComponent = *Context.OwnerComponent;
		const USkinnedMeshComponent* const LeaderPoseComponent = OwnerComponent.LeaderPoseComponent.Get();
		if (LeaderPoseComponent && !OwnerComponent.GetLeaderBoneMap().Num())
		{
			return Result;
		}

		// Retrieve the component's bones transforms
		const TArray<FTransform>& ComponentSpaceTransforms = LeaderPoseComponent ? LeaderPoseComponent->GetComponentSpaceTransforms() : OwnerComponent.GetComponentSpaceTransforms();
		auto RemapBone = [LeaderPoseComponent, &OwnerComponent](int32 BoneIndex) -> int32
			{
				if (BoneIndex == INDEX_NONE || !LeaderPoseComponent)
				{
					return BoneIndex;
				}
				return OwnerComponent.GetLeaderBoneMap().IsValidIndex(BoneIndex) ? OwnerComponent.GetLeaderBoneMap()[BoneIndex] : INDEX_NONE;
			};

		// Recompose each group's data from its resolved pieces, in bind order
		TArray<FSimulationPieceOutput, TInlineAllocator<4>> ContributingPieces;
		for (const FSimulationGroup& SimulationGroup : SimulationGroups)
		{
			// Gather the group's contributing pieces in bind order; the first one supplies the reference frame
			bool bGroupComplete = true;
			int32 NumGroupVertices = 0;
			ContributingPieces.Reset();
			for (const int32 PieceIndex : SimulationGroup.PieceIndices)
			{
				if (PieceIndex == INDEX_NONE)
				{
					bGroupComplete = false;  // An unresolvable model invalidates the whole group's output
					break;
				}
				FSimulationPieceOutput PieceOutput;
				GetPieceOutput(PieceIndex, PieceOutput);
				if (PieceOutput.NumVertices <= 0)
				{
					continue;  // Not part of the baked mapping at this LOD
				}
				// A bind-included asset model must simulate at the mapping's LOD with the expected particle count, otherwise the whole group stays skinned this frame
				if (!PieceOutput.bIsSimulated || PieceOutput.Positions.Num() != PieceOutput.NumVertices || PieceOutput.Normals.Num() != PieceOutput.NumVertices ||
					(Context.TargetLODIndex == INDEX_NONE && ContributingPieces.Num() && PieceOutput.OwnerLODIndex != ContributingPieces[0].OwnerLODIndex))
				{
					bGroupComplete = false;
					break;
				}
				NumGroupVertices += PieceOutput.NumVertices;
				ContributingPieces.Add(MoveTemp(PieceOutput));
			}

			if (!bGroupComplete || !NumGroupVertices)
			{
				continue;  // Nothing to write for this group; it stays flagged for removal and the section renders skinned this frame
			}

			// The first contributing piece's reference bone attaches the group's output, like a single piece's would
			const FSimulationPieceOutput& ReferencePiece = ContributingPieces[0];
			const int32 ReferenceBoneIndex = RemapBone(ReferencePiece.ReferenceBoneIndex);
			if (!ComponentSpaceTransforms.IsValidIndex(ReferenceBoneIndex))
			{
				Result.bHasInvalidReferenceBoneTransforms = true;
				continue;
			}

			// Get the reference transform used in the current animation pose
			FTransform ReferenceBoneTransform = ComponentSpaceTransforms[ReferenceBoneIndex];
			ReferenceBoneTransform *= Context.ComponentTransform;
			ReferenceBoneTransform.SetScale3D(FVector(1.0f));  // Scale is already baked in the simulation mesh

			// The last reference space transform used for the reference piece (the inverse applied below).
			// It can lag the current bone transform while the simulation is suspended, which keeps the output following the bone.
			FTransform ReferenceSpaceTransform = ReferencePiece.ReferenceSpaceTransform;
			ReferenceSpaceTransform.AddToTranslation(-Context.LocalSpaceLocation);

			// Set the FClothSimulData common properties for this group
			FClothSimulData& Data = OutSimulationData.FindOrAdd(SimulationGroup.SimulationGroupId);
			Data.Transform = ReferenceBoneTransform;
			Data.ComponentRelativeTransform = ReferenceBoneTransform.GetRelativeTransform(Context.ComponentTransform);
			Data.LODIndex = Context.TargetLODIndex != INDEX_NONE ? Context.TargetLODIndex : ReferencePiece.OwnerLODIndex;

			// Concatenate the contributing pieces' positions/normals, matching the baked mapping's bind order and vertex counts
			Data.Positions.Reset(NumGroupVertices);
			Data.Normals.Reset(NumGroupVertices);
			for (const FSimulationPieceOutput& PieceOutput : ContributingPieces)
			{
				Data.Positions.Append(PieceOutput.Positions);
				Data.Normals.Append(PieceOutput.Normals);
			}

			// Transform the whole concatenated buffer into the reference simulation space used at the time of simulation
			const bool bSimDataIsFinite = DeformableSimulationProxyBasePrivate::TransformSimulationDataToReferenceSpace(
				Data.Positions, Data.Normals, ReferenceSpaceTransform, Context.LocalSpaceScale, Context.bCheckFinite, Context.bUseISPC);
			if (bSimDataIsFinite)
			{
				FlagForRemovalOnExit(SimulationGroup.SimulationGroupId, false);  // Mark the data as valid so it isn't removed on exit
			}
			else
			{
				Result.bHasNonFiniteData = true;
			}
		}
		return Result;
	}

	FDeformableSimulationProxyBase::FDeformableSimulationProxyBase()
		: NumKinematicParticles(0)
		, NumDynamicParticles(0)
		, NumIterations(0)
		, NumSubsteps(0)
		, SimulationTime(0.f)
		, bIsTeleported(false)
		, MaxDeltaTime(UPhysicsSettings::Get()->MaxPhysicsDeltaTime)
	{
	}

	FDeformableSimulationProxyBase::~FDeformableSimulationProxyBase() = default;

	const TMap<int32, FClothSimulData>& FDeformableSimulationProxyBase::GetCurrentSimulationData_AnyThread() const
	{
		// This is called during EndOfFrameUpdates, usually in a parallel-for loop, so the simulation task
		// cannot be waited for here. Hosts must complete the parallel simulation on the game thread first
		// (CompleteParallelSimulation_GameThread); until then this returns an empty map.
		if (IsParallelTaskIdle())
		{
			return CurrentSimulationData;
		}
		static const TMap<int32, FClothSimulData> EmptyClothSimulationData;
		return EmptyClothSimulationData;
	}

	void FDeformableSimulationProxyBase::CompleteParallelSimulation_GameThread()
	{
		check(IsInGameThread());
		if (IsValidRef(ParallelTask))
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(DeformableSimulationProxyBase_CompleteParallelSimulation);
			WaitForParallelSimulationTask_GameThread();
			OnParallelSimulationCompleted_GameThread();
		}
	}

	void FDeformableSimulationProxyBase::SetCacheFrame_GameThread(FDeformableCacheFrame&& CacheFrame)
	{
		check(IsInGameThread());
		PendingCacheFrame = MakeUnique<FDeformableCacheFrame>(MoveTemp(CacheFrame));
	}

	void FDeformableSimulationProxyBase::FillRefToLocalMatrices(
		const USkinnedMeshComponent& OwnerComponent,
		int32 LodIndex,
		const TArray<FBoneIndexType>& RequiredExtraBones,
		const TArray<FTransform>& BoneTransforms,
		TArray<FMatrix44f>& OutRefToLocalMatrices)
	{
		const USkinnedAsset* const SkinnedAsset = OwnerComponent.GetSkinnedAsset();
		const FSkeletalMeshRenderData* const RenderData = SkinnedAsset ? SkinnedAsset->GetResourceForRendering() : nullptr;

		if (RenderData && RenderData->LODRenderData.IsValidIndex(LodIndex))
		{
			OwnerComponent.GetCurrentRefToLocalMatrices(OutRefToLocalMatrices, LodIndex, &RequiredExtraBones);
		}
		else if (SkinnedAsset)
		{
			// Stripped render data has no render LOD; skin from the bone transforms directly
			const TArray<FMatrix44f>& RefBasesInvMatrix = SkinnedAsset->GetRefBasesInvMatrix();
			const int32 NumRefToLocals = RefBasesInvMatrix.Num();
			OutRefToLocalMatrices.Reset(NumRefToLocals);
			OutRefToLocalMatrices.AddUninitialized(NumRefToLocals);
			for (int32 BoneIndex = 0; BoneIndex < NumRefToLocals; ++BoneIndex)
			{
				OutRefToLocalMatrices[BoneIndex] = BoneTransforms.IsValidIndex(BoneIndex) ?
					RefBasesInvMatrix[BoneIndex] * FMatrix44f(BoneTransforms[BoneIndex].ToMatrixWithScale()) :
					FMatrix44f::Identity;
			}
		}
	}

	FClothCollisionCounts FDeformableSimulationProxyBase::GetColliderCounts() const
	{
		FClothCollisionCounts Counts;
		Counts.bIsSupported = true;
		Counts.NumSpheres = NumColliderSpheres;
		Counts.NumSphereConnections = NumColliderSphereConnections;
		Counts.NumConvexes = NumColliderConvexes;
		Counts.NumBoxes = NumColliderBoxes;
		Counts.NumExtrudedTaperedCapsules = NumColliderExtrudedTaperedCapsules;
		return Counts;
	}

	void FDeformableSimulationProxyBase::SetColliderCounts(const FClothCollisionCounts& ColliderCounts)
	{
		NumColliderSpheres = ColliderCounts.NumSpheres;
		NumColliderSphereConnections = ColliderCounts.NumSphereConnections;
		NumColliderConvexes = ColliderCounts.NumConvexes;
		NumColliderBoxes = ColliderCounts.NumBoxes;
		NumColliderExtrudedTaperedCapsules = ColliderCounts.NumExtrudedTaperedCapsules;
	}

	bool FDeformableSimulationProxyBase::TryCompleteInitialization_GameThread(bool bWaitForInitialization)
	{
		if (IsValidRef(ParallelInitializationTask))
		{
			if (!bWaitForInitialization && !ParallelInitializationTask->IsComplete())
			{
				return false;
			}
			CompleteInitialization_GameThread();
		}
		check(bIsInitialized);  // Initialization either ran in the constructor or completed above
		return true;
	}

	void FDeformableSimulationProxyBase::WaitForParallelSimulationTask_GameThread()
	{
		check(IsInGameThread());
		if (IsValidRef(ParallelTask))
		{
			// Deformable proxies charge their waits to the cloth bucket too, keeping the established EventWait/Cloth series intact
			CSV_SCOPED_SET_WAIT_STAT(Cloth);

			// There's a simulation in flight
			FTaskGraphInterface::Get().WaitUntilTaskCompletes(ParallelTask, ENamedThreads::GameThread);

			// No longer need this task, it has completed
			ParallelTask.SafeRelease();
		}
	}

	void FDeformableSimulationProxyBase::WaitForParallelInitialization_GameThread()
	{
		check(IsInGameThread());
		if (IsValidRef(ParallelInitializationTask))
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(DeformableSimulationProxyBase_WaitForParallelInitialization);
			// Deformable proxies charge their waits to the cloth bucket too, keeping the established EventWait/Cloth series intact
			CSV_SCOPED_SET_WAIT_STAT(Cloth);

			FTaskGraphInterface::Get().WaitUntilTaskCompletes(ParallelInitializationTask, ENamedThreads::GameThread);

			// No longer need this task, it has completed
			ParallelInitializationTask.SafeRelease();
		}
	}
}
