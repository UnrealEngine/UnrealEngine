// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "HAL/PlatformTLS.h"
#include "Math/Transform.h"
#include "Templates/UniquePtr.h"
#include "ClothingSystemRuntimeTypes.h"
#include "ChaosDeformableBase/DeformableSimulationProxyBase.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "Chaos/Deformable/ChaosDeformableSolverTypes.h"

#define UE_API CHAOSDEFORMABLEENGINE_API

namespace Chaos
{
	class FClothingSimulationMesh;
	class FDeformableSimulationBase;
 	class FDeformableSimulationConfig;
	class FDeformableSimulationCollider;
}


class UDeformableAsset;
struct FChaosDeformableSimulationModelBase;
struct FClothCollisionCounts;

namespace UE::Chaos::Deformable
{
	class FCollisionSourcesProxy;
	class IDeformableComponentAdapter;

	/**
	 * Deformable simulation proxy.
	 * Class used to share data between the deformable simulation and its host (deformable component or skeletal mesh clothing bridge).
	 */
	class FDeformableSimulationProxy : public UE::Chaos::Deformable::FDeformableSimulationProxyBase
	{
	public:
		UE_API explicit FDeformableSimulationProxy(const IDeformableComponentAdapter& InComponentAdapter);
		UE_API virtual ~FDeformableSimulationProxy() override;

		FDeformableSimulationProxy() = delete;  // This object cannot be created without a valid reference to an owner adapter
		FDeformableSimulationProxy(const FDeformableSimulationProxy&) = delete;  // Disable the copy as there must be a single unique proxy per component
		FDeformableSimulationProxy(FDeformableSimulationProxy&&) = delete;  // Disable the move to force it to be associated with a valid adapter reference
		FDeformableSimulationProxy& operator=(const FDeformableSimulationProxy&) = delete;
		FDeformableSimulationProxy& operator=(FDeformableSimulationProxy&&) = delete;

		UE_API virtual void PostConstructor() override;

		/** Spawn the asynchronous physics-thread simulation task. Used only when the component drives its
		 *  own tick (no SimulationAsset.DataflowAsset). */
		UE_API void StartParallelSimulation_GameThread();

		/** Whether the simulation is expected to step this frame (delta > 0 and not suspended). */
		UE_API bool IsSimulating(float DeltaTime) const;

		/** Game-thread input gather: refreshes the solver inputs and fills the next step's input buffer, returns IsSimulating(DeltaTime). */
		UE_API virtual bool PreSimulate_GameThread(float DeltaTime) override;

		/** Game-thread per-frame preparation, completing the initialization. The wait flag is unused since preprocessing always waits. */
		UE_API virtual void PreProcess_GameThread(float DeltaTime, bool bForceWaitForInitialization = false) override;

		/** Fill a fixed-time-step input buffer. Used by the Dataflow Editor's async cache-bake worker, which freezes GT-only prep at task setup. */
		UE_API void PushFixedTimeStepInputs_AnyThread(float DeltaTime);

		/** Refresh the input buffer from the current host state. Used by the cache adapter before playback updates. */
		UE_API void RefreshLatestInputBuffer_GameThread(float DeltaTime);

		/** Force a pending teleport-and-reset on the next input buffer fill. */
		UE_API virtual void ForcePendingReset_GameThread() override;

		/** Rebuild the solver and the deformables synchronously from the adapter's current assets and properties. */
		virtual void HardResetSimulation_GameThread() override;

		/** Apply the cache frame right away: the solver is disabled while a cache is shown, so no step would consume a queued frame (e.g. when scrubbing without ticks). */
		virtual void SetCacheFrame_GameThread(UE::Chaos::Deformable::FDeformableCacheFrame&& CacheFrame) override;

		/** Apply the cached per-particle muscle activations (all particle ranges in the cache schema order) to the flesh soft bodies, for the muscle activation debug draw. Same threading contract as the cache frame it accompanies. */
		void ApplyCacheParticleActivations(TConstArrayView<float> ParticleActivations);

		/**
		 * Game-thread output writeback for the hosts: copies the simulation data when enabled, clears it otherwise.
		 * @param OutSimulDataOverride An optional map to sync this proxy's simulation data entries into (only the entries owned by this proxy are touched), or nullptr to only update the internally owned map.
		 */
		UE_API virtual void PostSimulate_GameThread(TMap<int32, FClothSimulData>* OutSimulDataOverride = nullptr) override;

		UE_API virtual FBoxSphereBounds CalculateBounds_AnyThread() const override;

		int32 GetNumDeformables() const { return NumDeformables; }

		/** Solver access from the game thread, only while the solver isn't running. */
		::Chaos::Softs::FUnifiedDeformableSolver::FGameThreadAccess GameThreadAccess() const
		{
			check(IsInGameThread());
			ensureMsgf(!bIsSolverRunning, TEXT("Deformable solver accessed from the game thread while it is running."));
			return ::Chaos::Softs::FUnifiedDeformableSolver::FGameThreadAccess(Solver.Get(), ::Chaos::Softs::FGameThreadAccessor());
		}

		// Raw solver pointer for cache adapter / event consumers; the proxy retains ownership via Solver TUniquePtr.
		::Chaos::Softs::FUnifiedDeformableSolver* GetSolver() const { return Solver.Get(); }

		// Snapshot-on-dirty: GT refresh gate. Marked by component PostEditChangeProperty and UpdateConfigProperties; observed-and-cleared in PreSimulate_GameThread.
		void MarkConfigsDirty() { bConfigsDirty.store(true, std::memory_order_relaxed); }

		/** Solver stepping access, from the thread running the solver, or from any thread while the solver isn't running. */
		::Chaos::Softs::FUnifiedDeformableSolver::FPhysicsThreadAccess PhysicsThreadAccess() const
		{
			ensureMsgf(CanAccessSolver(), TEXT("Deformable solver stepped from another thread while it is running."));
			return ::Chaos::Softs::FUnifiedDeformableSolver::FPhysicsThreadAccess(Solver.Get(), ::Chaos::Softs::FPhysicsThreadAccessor());
		}

		/** The current frame's input buffer, read by the solver step and the game-thread writeback. */
		const TSharedPtr<const ::Chaos::Softs::FUnifiedDeformableInputBuffer>& GetInputBuffer() const
		{
			// The step's parallel-for workers read it too, SetInputBuffer keeps it unchanged while the solver runs
			ensureMsgf(CanAccessSolver() || !IsInGameThread(), TEXT("Deformable input buffer read from the game thread while the solver is running."));
			return InputBuffer;
		}

	protected:
		UE_API void PostConstructorInternal(bool bAsyncInitialization);

	private:
		/** Game-thread output writeback; copies sim data when enabled, clears it otherwise. */
		void ReadFromSimulation_GameThread(float DeltaTime);

		/** Marks the solver as running on the calling thread for the scope's duration. */
		struct FSolverRunningScope
		{
			explicit FSolverRunningScope(FDeformableSimulationProxy& InProxy);
			~FSolverRunningScope();
			FDeformableSimulationProxy& Proxy;
		};

		/** Whether the calling thread can touch the solver: it's the thread running it, or the solver isn't running. */
		bool CanAccessSolver() const
		{
			return !bIsSolverRunning || SolverThreadId == FPlatformTLS::GetCurrentThreadId();
		}

		/** Gather the per-frame simulation inputs from the adapter into a new input buffer. */
		UE_API TSharedRef<const ::Chaos::Softs::FUnifiedDeformableInputBuffer> FillInputBuffer(float DeltaTime, bool bIsInitialization = false, bool bFixedTimeStep = false);

		/** Set the next step's input buffer, only while the solver isn't running. */
		void SetInputBuffer(TSharedRef<const ::Chaos::Softs::FUnifiedDeformableInputBuffer> InBuffer);

		/** Advance the simulation using the stashed input buffer. */
		virtual void Tick() override
		{
			AdvanceSolverDatas(0.f);
		}

		/** Write the simulation data back once the parallel simulation task has completed. */
		virtual void OnParallelSimulationCompleted_GameThread() override;

		virtual void ExecuteParallelTask(UE::Chaos::Deformable::EDeformableSimulationProxyTaskType Type) override;

		/** Write the cached positions into the soft bodies, rebased to the current reference transforms, and deactivate them so the evolution doesn't re-drive them. */
		virtual void ApplyCacheFrame(UE::Chaos::Deformable::FDeformableCacheFrame& CacheFrame) override;

		// Begin proxy initialization. Can't be done in parallel.
		UE_API void BeginInitialization_GameThread();
		// Thread-safe part of Initialization.
		UE_API void ExecuteInitialization();
		// Wait for any in-flight initialization and complete the initialization process. Can't be done in parallel.
		UE_API virtual void CompleteInitialization_GameThread() override;

		// Sub-steps of PreSimulate_GameThread.
		/** Copy the host property collections into the solver configs: all of them when forced, otherwise only the dirty ones at the current LOD (e.g. interactor writes). */
		UE_API void RefreshConfigsFromComponent(bool bForceDirty);
		UE_API void UpdatePhysicsFieldCommands_GameThread();
		UE_API void RefreshCollisionSources_GameThread();

		// Sub-steps of ReadFromSimulation_GameThread.
		/** Clear the solver config dirty flags once the step consumed them, so that the constraints aren't updated again until the properties change. */
		void ClearConfigsDirtyFlags();
		UE_API void UpdateDeformableLODs();
		UE_API void WriteSimulationData();
		UE_API void ResetCurrentSimulationData();

		// Begin FDataflowPhysicsSolverProxy overrides
		virtual void AdvanceSolverDatas(const float DeltaTime) override;
		// End FDataflowPhysicsSolverProxy overrides

		// Owner adapter (deformable component or skeletal mesh clothing bridge)
		const IDeformableComponentAdapter& ComponentAdapter;

		/** The only per-frame input channel, immutable once filled. The producer (game thread or async cache-bake worker) sets it
		 *  while the solver isn't running; the solver step, the mesh accessors and the game-thread writeback read it. */
		TSharedPtr<const ::Chaos::Softs::FUnifiedDeformableInputBuffer> InputBuffer;

		// Whether a solver step or the asynchronous initialization is running, and on which thread
		std::atomic<bool> bIsSolverRunning{false};
		std::atomic<uint32> SolverThreadId{0};

		/** Collision data extracted from external sources (skeletal meshes attached to the owner) */
		TUniquePtr<UE::Chaos::Deformable::FCollisionSourcesProxy> CollisionSourcesProxy;

		// The simulation models used to create this simulation, kept alive here in case the adapter's active model changes during the simulation
		TArray<TSharedPtr<const FChaosDeformableSimulationModelBase>> DeformableSimulationModels;

		// Simulation objects
		TUniquePtr<::Chaos::Softs::FUnifiedDeformableSolver> Solver;
		TArray<TUniquePtr<::Chaos::FClothingSimulationMesh>> Meshes;
		TArray<TUniquePtr<::Chaos::FDeformableSimulationBase>> Deformables;
		TArray<TUniquePtr<::Chaos::FDeformableSimulationConfig>> Configs;
		TArray<TUniquePtr<::Chaos::FDeformableSimulationCollider>> Colliders;
		TArray<FGuid> DeformablesAssetGuid;
		TArray<int32> DeformablesAssetIndex;  // Owning asset ordinal per deformable; piece guids are only unique within one asset

		// Each deformable's index, also its unique solver group id, per simulated (Asset, ModelIndex) pair
		TMap<TPair<const UDeformableAsset*, int32>, int32> DeformableIndexByModel;

		// One resolved recomposition group per simulation data slot, its piece indices index Deformables, rebuilt whenever the deformables are (re)created
		TArray<FSimulationGroup> SimulationGroups;

		// Properties that must be readable from all threads
		std::atomic<int32> NumDeformables;
		std::atomic<bool> bConfigsDirty{true};  // Start dirty so the first frame refreshes solver configs.

		mutable bool bHasInvalidReferenceBoneTransforms = false;
		bool bNeedResetClothFromNanCheck = false;
		// Set by ForcePendingReset_GameThread, consumed by the next FillInputBuffer.
		bool bPendingTeleportReset = false;
	};
}

#undef UE_API
