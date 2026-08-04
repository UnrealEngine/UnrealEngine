// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/TaskGraphInterfaces.h"
#include "Containers/Map.h"
#include "ClothingSystemRuntimeTypes.h"
#include "Dataflow/Interfaces/DataflowPhysicsSolver.h"
#include <atomic>

#define UE_API CHAOSDEFORMABLEBASEENGINE_API

namespace UE::Chaos::Deformable
{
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

		/** Wait for the parallel task to complete if one was running, and update the simulation data as required. */
		virtual void CompleteParallelSimulation_GameThread() = 0;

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

	protected:
		/** Advance the simulation once the game-thread preparation has run. Called from the parallel task or an external host's worker-thread tick. */
		virtual void Tick() = 0;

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

		// Properties that must be readable from all threads
		std::atomic<int32> NumKinematicParticles;
		std::atomic<int32> NumDynamicParticles;
		std::atomic<int32> NumIterations;
		std::atomic<int32> NumSubsteps;
		std::atomic<float> SimulationTime;
		std::atomic<bool> bIsTeleported;

		// Cached value of the MaxPhysicsDeltaTime setting for the life of this proxy
		const float MaxDeltaTime;

		// Whether the proxy has finished initialization, for internal use only
		bool bIsInitialized = false;
	};
}

#undef UE_API
