// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/TaskGraphInterfaces.h"
#include "BoneIndices.h"
#include "Chaos/PBDSoftsEvolutionFwd.h"
#include "ChaosDeformableBase/DeformableCacheFrame.h"
#include "ChaosDeformableBase/DeformableComponentAdapterBase.h"
#include "ClothCollisionData.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "ClothingSystemRuntimeTypes.h"
#include "Dataflow/Interfaces/DataflowPhysicsSolver.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include <atomic>

#define UE_API CHAOSDEFORMABLEBASEENGINE_API

class USkinnedMeshComponent;

namespace UE::Chaos::Deformable
{
	class FDeformableSimulationProxyBase;

	/** Work run by a simulation proxy's parallel task. */
	enum class EDeformableSimulationProxyTaskType : uint8
	{
		Tick,
		Initialization
	};

	/**
	 * Task graph task running a simulation proxy's tick or initialization.
	 * Each proxy family derives a task that only adds the static GetDesiredThread with its own task priority.
	 */
	class FDeformableSimulationProxyParallelTaskBase
	{
	public:
		FDeformableSimulationProxyParallelTaskBase(FDeformableSimulationProxyBase& InProxy, EDeformableSimulationProxyTaskType InType = EDeformableSimulationProxyTaskType::Tick)
			: Proxy(InProxy)
			, Type(InType)
		{
		}

		TStatId GetStatId() const
		{
			RETURN_QUICK_DECLARE_CYCLE_STAT(FDeformableSimulationProxyParallelTask, STATGROUP_TaskGraphTasks);
		}

		static ESubsequentsMode::Type GetSubsequentsMode()
		{
			return ESubsequentsMode::TrackSubsequents;
		}

		UE_API void DoTask(ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent);

	private:
		FDeformableSimulationProxyBase& Proxy;
		EDeformableSimulationProxyTaskType Type;
	};

	/**
	 * Common phase contract and threading plumbing shared by the deformable-family simulation proxies.
	 * Hosts (dedicated components and skeletal mesh clothing bridges) can drive any proxy through this interface.
	 */
	class FDeformableSimulationProxyBase : public FDataflowPhysicsSolverProxy
	{
	public:
		UE_API FDeformableSimulationProxyBase();
		UE_API virtual ~FDeformableSimulationProxyBase();

		virtual void PostConstructor() = 0;

		/** Game-thread per-frame preparation, filling the simulation inputs. */
		virtual void PreProcess_GameThread(float DeltaTime, bool bForceWaitForInitialization = false) = 0;

		/** Game-thread simulation setup; returns whether the simulation is expected to step this frame. */
		virtual bool PreSimulate_GameThread(float DeltaTime) = 0;

		/** Game-thread output writeback; when a map override is provided only this proxy's entries are written. */
		virtual void PostSimulate_GameThread(TMap<int32, FClothSimulData>* OutSimulDataOverride = nullptr) = 0;

		/** Post setup for when the simulation didn't run. */
		virtual void PostProcess_GameThread(TMap<int32, FClothSimulData>* OutSimulDataOverride = nullptr) {}

		/** Force a pending reset on the next update. */
		virtual void ForcePendingReset_GameThread() = 0;

		/** Hard reset the simulation after config changes, rebuilding the simulation objects from the host's current assets and properties. */
		virtual void HardResetSimulation_GameThread() = 0;

		/** Hand a cache frame to the proxy, which writes it into the solver rebased to the current reference transforms. By default the frame is applied at the next step. */
		UE_API virtual void SetCacheFrame_GameThread(FDeformableCacheFrame&& CacheFrame);

		/** Write a cache frame into the solver right away, from a solver step callback (e.g. the Chaos Cache pre-solve), where the calling thread owns the solver. */
		void ApplyCacheFrameDuringStep(FDeformableCacheFrame& CacheFrame) { ApplyCacheFrame(CacheFrame); }

		/** Wait for the parallel task to complete if one was running, and write the simulation data back. */
		UE_API virtual void CompleteParallelSimulation_GameThread();

		/** Returns true if a parallel simulation task has been launched and not yet completed by the game thread. */
		bool IsParallelSimulationTaskValid() const
		{
			return IsValidRef(ParallelTask);
		}

		/**
		 * Return a map of all simulation data as used by the skeletal rendering code.
		 * The map key is the rendering section's cloth index as set in FSkelMeshRenderSection::CorrespondClothAssetIndex.
		 */
		UE_API virtual const TMap<int32, FClothSimulData>& GetCurrentSimulationData_AnyThread() const;

		virtual FBoxSphereBounds CalculateBounds_AnyThread() const = 0;

		int32 GetNumKinematicParticles() const { return NumKinematicParticles; }
		int32 GetNumDynamicParticles() const { return NumDynamicParticles; }
		int32 GetNumIterations() const { return NumIterations; }
		int32 GetNumSubsteps() const { return NumSubsteps; }
		float GetSimulationTime() const { return SimulationTime; }
		bool IsTeleported() const { return bIsTeleported; }
		float GetMaxDeltaTime() const { return MaxDeltaTime; }

		/** Counts of the collision primitives in use, by type. */
		UE_API FClothCollisionCounts GetColliderCounts() const;

		/**
		 * Fill the skinning matrices of the owner component's current pose for the given render LOD, including the extra bones the simulation needs.
		 * Owners with stripped render data skin from the component space bone transforms instead.
		 */
		UE_API static void FillRefToLocalMatrices(
			const USkinnedMeshComponent& OwnerComponent,
			int32 LodIndex,
			const TArray<FBoneIndexType>& RequiredExtraBones,
			const TArray<FTransform>& BoneTransforms,
			TArray<FMatrix44f>& OutRefToLocalMatrices);

		/** Whether this frame teleports, from the component teleport mode or a delta time over MaxDeltaTime times p.Cloth.MaxDeltaTimeTeleportMultiplier. */
		UE_API static bool IsTeleport(float DeltaTime, float MaxDeltaTime, EClothingTeleportMode TeleportMode);

		/** Game-thread velocity scale compensating for the delta time clamp to MaxDeltaTime during hitches; 1 when resetting, 0 when teleporting. */
		UE_API static float CalculateHitchVelocityScale(float DeltaTime, float MaxDeltaTime, bool bTeleport, bool bReset);

		/** Solver velocity scale from the game-thread hitch velocity scale and the delta time smoothing; 1 when resetting. */
		UE_API static double CalculateSolverVelocityScale(float HitchVelocityScale, float SmoothedDeltaTime, float DeltaTime, bool bReset);

	protected:
		friend class FDeformableSimulationProxyParallelTaskBase;
		friend class FSKMDeformableSimulationBase;  // For Tick, called from the skeletal mesh clothing simulation's worker thread

		/** Advance the simulation once the game-thread preparation has run. Called from the parallel task or an external host's worker-thread tick. */
		virtual void Tick() = 0;

		/** Run the parallel task's work, within the family's stat scopes. */
		virtual void ExecuteParallelTask(EDeformableSimulationProxyTaskType Type) = 0;

		/** Write the simulation data back once the parallel simulation task has completed. */
		virtual void OnParallelSimulationCompleted_GameThread() {}

		/** Wait for any in-flight initialization and complete the initialization process. */
		virtual void CompleteInitialization_GameThread() = 0;

		/**
		 * Complete a pending asynchronous initialization.
		 * @param bWaitForInitialization Whether to wait for an in-flight initialization, otherwise only complete it when it has already finished.
		 * @return Whether the proxy is initialized, false only while an asynchronous initialization is still running.
		 */
		UE_API bool TryCompleteInitialization_GameThread(bool bWaitForInitialization);

		/** Publish the collision primitive counts, so that readers on any thread don't walk the collider state. */
		UE_API void SetColliderCounts(const FClothCollisionCounts& ColliderCounts);

		/**
		 * Filter the delta time to smoothen time variations and prevent unwanted vibrations, unless disabled by p.ChaosCloth.UseTimeStepSmoothing.
		 * @param PrevDeltaTime The previous step's delta time, or a non-positive value on the first step.
		 */
		UE_API static float GetSmoothedDeltaTime(float DeltaTime, float PrevDeltaTime, float DeltaTimeDecay, bool bAllowSmoothing = true);

		/** Update the simulation time instant average, in ms, from the step start time returned by FPlatformTime::Seconds(). */
		UE_API void UpdateSimulationTime(double StartTime, float PrevSimulationTime);

		/** Write a cache frame into the solver particles, rebased to the current reference transforms (see RebaseCacheFrame). */
		virtual void ApplyCacheFrame(FDeformableCacheFrame& CacheFrame) = 0;

		/** One render section's simulation data slot and the simulation pieces recomposing it, in bind order. */
		struct FSimulationGroup
		{
			int32 SimulationGroupId = INDEX_NONE;
			TArray<int32> PieceIndices;  // INDEX_NONE marks an unresolvable model that invalidates the group
		};

		/** Resolve each gathered group's asset models into simulation piece indices, keeping the bind order. */
		template<typename AssetType>
		static TArray<FSimulationGroup> BuildSimulationGroups(TConstArrayView<TSimulationGroupDescriptor<AssetType>> Descriptors, const TMap<TPair<const AssetType*, int32>, int32>& PieceIndexByModel)
		{
			TArray<FSimulationGroup> SimulationGroups;
			SimulationGroups.Reserve(Descriptors.Num());
			for (const TSimulationGroupDescriptor<AssetType>& Descriptor : Descriptors)
			{
				FSimulationGroup& SimulationGroup = SimulationGroups.AddDefaulted_GetRef();
				SimulationGroup.SimulationGroupId = Descriptor.SimulationGroupId;
				for (const TPair<const AssetType*, int32>& AssetModel : Descriptor.AssetModels)
				{
					if (!AssetModel.Key || AssetModel.Value < 0 || AssetModel.Value >= AssetModel.Key->GetNumSimulationModels())
					{
						continue;  // An invalid selection contributes no vertices at bind or runtime
					}
					if (const int32* const FoundPieceIndex = PieceIndexByModel.Find(AssetModel))
					{
						SimulationGroup.PieceIndices.Add(*FoundPieceIndex);
					}
					else
					{
						// A bindable model without a simulation piece would shift the baked mapping offsets, so poison the group instead
						ensureMsgf(false, TEXT("Simulation group %d references a bindable asset model with no simulation piece."), Descriptor.SimulationGroupId);
						SimulationGroup.PieceIndices.Add(INDEX_NONE);
					}
				}
			}
			return SimulationGroups;
		}

		/** A simulation piece's contribution to its group's simulation data, filled by the proxy family. */
		struct FSimulationPieceOutput
		{
			int32 NumVertices = 0;  // Vertices the piece contributes to the bind at the target LOD, zero when it isn't part of the bind there
			bool bIsSimulated = false;  // Whether the piece simulates exactly these vertices at the target LOD; when false the whole group stays skinned
			TConstArrayView<::Chaos::Softs::FSolverVec3> Positions;
			TConstArrayView<::Chaos::Softs::FSolverVec3> Normals;
			int32 ReferenceBoneIndex = INDEX_NONE;  // Owner component bone index, before the leader pose remap
			FTransform ReferenceSpaceTransform;  // Last reference space transform used by the simulation, in world space
			int32 OwnerLODIndex = INDEX_NONE;  // Owner component LOD the piece output applies to, only read when the context has no target LOD
		};

		/** Inputs shared by every group of a WriteSimulationGroups call. */
		struct FSimulationGroupsWriteContext
		{
			const USkinnedMeshComponent* OwnerComponent = nullptr;
			FTransform ComponentTransform;
			FVector LocalSpaceLocation = FVector::ZeroVector;  // The solver's, possibly suspended, local space location the simulation data is relative to
			double LocalSpaceScale = 1.;
			int32 TargetLODIndex = INDEX_NONE;  // Owner component LOD whose baked deformer mapping the recomposition must match, or INDEX_NONE to use the pieces' own, which must agree
			bool bCheckFinite = false;
			bool bUseISPC = false;
		};

		/** Issues met by WriteSimulationGroups, for the proxy family to report. */
		struct FSimulationGroupsWriteResult
		{
			bool bHasInvalidReferenceBoneTransforms = false;
			bool bHasNonFiniteData = false;
		};

		/**
		 * Recompose each group's simulation data from its pieces' outputs, concatenated in bind order and transformed back to the first piece's reference space.
		 * Writes the map entries owned by these groups, and removes the ones that can't be recomposed this frame so that their sections render skinned.
		 */
		UE_API static FSimulationGroupsWriteResult WriteSimulationGroups(
			TConstArrayView<FSimulationGroup> SimulationGroups,
			TFunctionRef<void(int32 PieceIndex, FSimulationPieceOutput& OutPieceOutput)> GetPieceOutput,
			const FSimulationGroupsWriteContext& Context,
			TMap<int32, FClothSimulData>& OutSimulationData);

		/** Return true when no parallel simulation task is queued or running, so the solver state can be read from any thread. */
		bool IsParallelTaskIdle() const
		{
			return !IsValidRef(ParallelTask) || ParallelTask->IsComplete();
		}

		/** Wait for the in-flight parallel simulation task and release it. */
		UE_API void WaitForParallelSimulationTask_GameThread();

		/** Wait for the in-flight parallel initialization task and release it. */
		UE_API void WaitForParallelInitialization_GameThread();

		// Reference for the parallel task, to detect whether or not a simulation is running
		FGraphEventRef ParallelTask;

		// Reference for the async initialization parallel task, to detect whether or not initialization is complete
		FGraphEventRef ParallelInitializationTask;

		// Simulation data written back to the host after the simulation has taken place
		TMap<int32, FClothSimulData> CurrentSimulationData;

		// Cache frame waiting to be applied at the next step
		TUniquePtr<FDeformableCacheFrame> PendingCacheFrame;

		// Properties that must be readable from all threads
		std::atomic<int32> NumKinematicParticles;
		std::atomic<int32> NumDynamicParticles;
		std::atomic<int32> NumIterations;
		std::atomic<int32> NumSubsteps;
		std::atomic<float> SimulationTime;
		std::atomic<bool> bIsTeleported;
		std::atomic<int32> NumColliderSpheres{0};
		std::atomic<int32> NumColliderSphereConnections{0};
		std::atomic<int32> NumColliderConvexes{0};
		std::atomic<int32> NumColliderBoxes{0};
		std::atomic<int32> NumColliderExtrudedTaperedCapsules{0};

		// Cached value of the MaxPhysicsDeltaTime setting for the life of this proxy
		const float MaxDeltaTime;

		// Whether the proxy has finished initialization, for internal use only
		bool bIsInitialized = false;
	};
}

#undef UE_API
