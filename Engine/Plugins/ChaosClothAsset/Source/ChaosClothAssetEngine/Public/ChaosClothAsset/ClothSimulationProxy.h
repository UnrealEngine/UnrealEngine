// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosDeformableBase/DeformableSimulationProxyBase.h"
#include "ClothCollisionData.h"
#include "ClothingSystemRuntimeTypes.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/Transform.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#define UE_API CHAOSCLOTHASSETENGINE_API


namespace Chaos
{
	class FClothingSimulationSolver;
	class FClothingSimulationMesh;
	class FClothingSimulationCloth;
	class FClothingSimulationConfig;
	class FClothingSimulationCollider;
	class FClothVisualizationNoGC;
	struct FClothingSimulationCrossClothCollections;
}

class UChaosClothAssetBase;
struct FChaosClothSimulationModel;
struct FReferenceSkeleton;
struct FClothingSimulationCacheData;

namespace UE::Chaos::Deformable
{
	class FCollisionSourcesProxy;
}

namespace UE::Chaos::ClothAsset
{
	using FCollisionSourcesProxy = UE::Chaos::Deformable::FCollisionSourcesProxy;
	class IClothComponentAdapter;
	struct FClothSimulationContext;

	/**
	 * Cloth simulation proxy.
	 * Class used to share data between the cloth simulation and the component.
	 */
	class FClothSimulationProxy : public UE::Chaos::Deformable::FDeformableSimulationProxyBase
	{
	public:
		UE_API explicit FClothSimulationProxy(const IClothComponentAdapter& ClothComponentAdapter);
		UE_API virtual ~FClothSimulationProxy() override;

		FClothSimulationProxy() = delete;  // This object cannot be created without a valid reference to an owner component 
		FClothSimulationProxy(const FClothSimulationProxy&) = delete;  // Disable the copy as there must be a single unique proxy per component
		FClothSimulationProxy(FClothSimulationProxy&&) = delete;  // Disable the move to force it to be associated with a valid component reference
		FClothSimulationProxy& operator=(const FClothSimulationProxy&) = delete;
		FClothSimulationProxy& operator=(FClothSimulationProxy&&) = delete;

		UE_API virtual void PostConstructor() override;

		/** Start the simulation if it isn't paused or suspended and return true, or simply update the existing simulation data and return false otherwise. */
		UE_API bool Tick_GameThread(float DeltaTime);

		/** Wait for the parallel task to complete if one was running, and update the simulation data. */
		UE_API virtual void CompleteParallelSimulation_GameThread() override;

		/** Prepare the proxy before the simulation is setup. For specialized usage when not calling Tick_GameThread.
		 * @param bForceWaitForInitialization will ignore the value of p.ChaosClothAsset.WaitForAsyncClothInitialization and force waiting for any in flight initialization, guaranteeing successful preprocessing..*/
		UE_API virtual void PreProcess_GameThread(float DeltaTime, bool bForceWaitForInitialization = false) override;
		/** Prepare the simulation data. For specialized usage when not calling Tick_GameThread. */
		UE_API virtual bool PreSimulate_GameThread(float DeltaTime) override;
		/**
		 * Write data back onto the game thread once the simulation is done.
		 * For specialized usage when not calling Tick_GameThread.
		 * @param OutClothSimulDataOverride An optional override to store the resulting simulation data, or nullptr to use the internally owned map insted.
		 */
		UE_API virtual void PostSimulate_GameThread(TMap<int32, FClothSimulData>* OutClothSimulDataOverride = nullptr) override;
		/**
		 * Post setup, required for when the simulation didn't run.
		 * For specialized usage when not calling Tick_GameThread.
		 * @param OutClothSimulDataOverride An optional override to store the resulting simulation data, or nullptr to use the internally owned map insted.
		 */
		UE_API virtual void PostProcess_GameThread(TMap<int32, FClothSimulData>* OutClothSimulDataOverride = nullptr) override;

		/* Force a pending cloth reset. For specialized usage when not calling Tick_GameThread. */
		UE_API virtual void ForcePendingReset_GameThread() override;

		/** Hard reset the simulation after config changes. */
		UE_API void HardResetSimulation_GameThread();

		/**
		 * Return a map of all simulation data as used by the skeletal rendering code.
		 * The map key is the rendering section's cloth index as set in FSkelMeshRenderSection::CorrespondClothAssetIndex,
		 * which is 0 for the entire cloth component since all of its sections share the same simulation data.
		 */
		UE_API virtual const TMap<int32, FClothSimulData>& GetCurrentSimulationData_AnyThread() const override;

		UE_API virtual FBoxSphereBounds CalculateBounds_AnyThread() const override;

		UE_API const ::Chaos::FClothVisualizationNoGC* GetClothVisualization() const;

		int32 GetNumCloths() const { return NumCloths; }

		/** Counts of the collision primitives in use, by type. Published per frame with the counters above. */
		UE_API FClothCollisionCounts GetColliderCounts() const;
		int32 GetNumLinearSolveIterations() const { return LastLinearSolveIterations; }
		float GetLinearSolveError() const { return LastLinearSolveError; }
		UE_DEPRECATED(5.6, "CacheData is reset after the context is updated, making this method unreliable.")
		bool HasCacheData() const { return CacheData.IsValid(); }

	protected:
		UE_API void PostConstructorInternal(bool bAsyncInitialization);
		UE_API virtual void Tick() override;
		UE_API void WriteSimulationData(TMap<int32, FClothSimulData>* OutClothSimulDataOverride = nullptr);
		UE_API void InitializeConfigs();

		UE_API void PreProcess_Internal(float DeltaTime);

	private:
		UE_API void FillSimulationContext(float DeltaTime, bool bIsInitialization = false);

		// Begin proxy initialization. Can't be done in parallel.
		UE_API void BeginInitialization_GameThread();
		// Thread-safe part of Initialization.
		UE_API void ExecuteInitialization();
		// Wait for any in-flight initialization and complete the initialization process. Can't be done in parallel.
		UE_API void CompleteInitialization_GameThread();

		UE_API bool ShouldEnableSolver(bool bSolverCurrentlyEnabled) const;
		UE_API void UpdateClothLODs();

		// Resolve the adapter's gathered group compositions into ordered cloth indices whenever the cloths are (re)created.
		void BuildSimulationGroups();

		// Begin FDataflowPhysicsSolverProxy overrides
		virtual void AdvanceSolverDatas(const float DeltaTime) override
		{
			Tick();
		}
		// End FDataflowPhysicsSolverProxy overrides

		// Internal physics thread object
		friend class FClothSimulationProxyParallelTask;

		// Allow FSKMClothingSimulation to call private methods like Tick()
		friend class FSKMClothingSimulation;

		// Owner component
		const IClothComponentAdapter& ClothComponentAdapter;

		// Simulation context used to store the required component data for the duration of the simulation
		TUniquePtr<FClothSimulationContext> ClothSimulationContext;

		// The collision data for the external collision sources
		TUniquePtr<FCollisionSourcesProxy> CollisionSourcesProxy;

		// The cloth simulation model used to create this simulation, ownership might get transferred to this proxy if it changes during the simulation
		TArray<TSharedPtr<const FChaosClothSimulationModel>> ClothSimulationModels;

		// Simulation objects
		TUniquePtr<::Chaos::FClothingSimulationSolver> Solver;
		TArray<TUniquePtr<::Chaos::FClothingSimulationMesh>> Meshes;
		TArray<TUniquePtr<::Chaos::FClothingSimulationCloth>> Cloths;
		TArray<TUniquePtr<::Chaos::FClothingSimulationConfig>> Configs;
		TArray<TUniquePtr<::Chaos::FClothingSimulationCollider>> Colliders;

		// One resolved recomposition group per simulation data slot, rebuilt whenever the cloths are (re)created
		struct FSimulationGroup
		{
			int32 SimulationGroupId = INDEX_NONE;
			TArray<int32> ClothIndices;  // Indices into Cloths in bind order; INDEX_NONE marks an unresolvable model that invalidates the group
		};
		TArray<FSimulationGroup> SimulationGroups;

		TUniquePtr<::Chaos::FClothVisualizationNoGC> Visualization;

		// Per asset cross cloth data (e.g. springs between outfit pieces), one entry per asset, gathered on the game thread and handed to the solver once the cloths are added
		TArray<::Chaos::FClothingSimulationCrossClothCollections> CrossClothCollections;

		// Chaos Cache needs to have access to the solver.
		friend class FClothComponentCacheAdapter;

		// Additional data used by the cache adapter
		enum struct ESolverMode : uint8
		{
			Default = 0, // Default behavior. Enable solver if no cache data available.
			EnableSolverForSimulateRecord = 1, // Normal simulation. Also used when Recording.
			DisableSolverForPlayback = 2, // Solver is disabled. Used when live playing back cache.
		};
		TUniquePtr<FClothingSimulationCacheData> CacheData;
		ESolverMode SolverMode = ESolverMode::Default;

		// Properties that must be readable from all threads
		std::atomic<int32> NumCloths;
		std::atomic<int32> NumColliderSpheres{0};
		std::atomic<int32> NumColliderSphereConnections{0};
		std::atomic<int32> NumColliderConvexes{0};
		std::atomic<int32> NumColliderBoxes{0};
		std::atomic<int32> NumColliderExtrudedTaperedCapsules{0};
		std::atomic<int32> LastLinearSolveIterations; // For single cloth only.
		std::atomic<float> LastLinearSolveError; // For single cloth only.

		mutable bool bHasInvalidReferenceBoneTransforms : 1 = false;
		mutable bool bHasNonMatchingReferenceBones : 1 = false;
		bool bNeedResetClothFromNanCheck : 1 = false;
		bool bIsSimulating : 1 = false;  // Whether the proxy has been running the simulation, for internal use only
		bool bIsPreProcessed : 1 = false;  // Whether the proxy was initialized when Tick_GameThread/PreProcess_GameThread was called, for internal use only
	};

#if !defined(CHAOS_TRANSFORM_CLOTH_SIMUL_DATA_ISPC_ENABLED_DEFAULT)
#define CHAOS_TRANSFORM_CLOTH_SIMUL_DATA_ISPC_ENABLED_DEFAULT 1
#endif

	// Support run-time toggling on supported platforms in non-shipping configurations
#if !INTEL_ISPC || UE_BUILD_SHIPPING
	static constexpr bool bTransformClothSimulData_ISPC_Enabled = INTEL_ISPC && CHAOS_TRANSFORM_CLOTH_SIMUL_DATA_ISPC_ENABLED_DEFAULT;
#else
	extern bool bTransformClothSimulData_ISPC_Enabled;
#endif
}

#undef UE_API
