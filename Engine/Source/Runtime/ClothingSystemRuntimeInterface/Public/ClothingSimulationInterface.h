// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "ClothingSystemRuntimeTypes.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Math/MathFwd.h"

class UClothingAssetBase;
class USkeletalMeshComponent;
class USkinnedMeshComponent;
struct FClothCollisionData;
struct FClothSimulData;

/** Empty interface, derived simulation modules define the contents of the context. */
class IClothingSimulationContext
{
public:
	CLOTHINGSYSTEMRUNTIMEINTERFACE_API IClothingSimulationContext();
	CLOTHINGSYSTEMRUNTIMEINTERFACE_API virtual ~IClothingSimulationContext();
};

/** Base class for clothing simulators. */
class IClothingSimulation
{
public:
	CLOTHINGSYSTEMRUNTIMEINTERFACE_API IClothingSimulation();
	CLOTHINGSYSTEMRUNTIMEINTERFACE_API virtual ~IClothingSimulation();

	// The majority of the API for this class is protected. The required objects (skel meshes and the parallel task)
	// are friends so they can use the functionality. For the most part the simulation is not designed to be used
	// outside of the skeletal mesh component as its parallel simulation is tied to the skel mesh tick and
	// dependents.
	// Any method that is available in the public section below should consider that it may be called while
	// the simulation is running.
	// Currently only a const pointer is exposed externally to the skeletal mesh component, so barring that
	// being cast away external callers can't call non-const methods. The debug skel mesh component exposes a
	// mutable version for editor use
protected:

	friend class USkeletalMeshComponent;
	friend class FParallelClothTask;
	friend struct FClothingSimulationInstance;
	friend struct FEnvironmentalCollisions;

	/**
	 * Create an actor for this simulation from the data in InAsset
	 * Simulation data for this actor should be written back to SimDataIndex in GetSimulationData
	 * @param InOwnerComponent - The component requesting this actor
	 * @param InAsset - The asset to create an actor from
	 * @param SimDataIndex - the sim data index to use when doing the writeback in GetSimulationData
	 */
	virtual void CreateActor(USkeletalMeshComponent* InOwnerComponent, const UClothingAssetBase* InAsset, int32 SimDataIndex)
	{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return CreateActor(InOwnerComponent, const_cast<UClothingAssetBase*>(InAsset), SimDataIndex);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	UE_DEPRECATED(5.7, "Use const arguments version instead,")
	virtual void CreateActor(USkeletalMeshComponent* InOwnerComponent, UClothingAssetBase* InAsset, int32 SimDataIndex) {}

	/** Called once all CreateActor have been called. */
	virtual void EndCreateActor() {}

	/** Create a new context, will not be filled, call FillContext before simulating with this context */
	virtual IClothingSimulationContext* CreateContext() = 0;

	/**
	 * Fills an existing context for a single simulation step and do any other work that needs to be called by the engine on the game thread prior to simulation.
	 * @param InComponent - The component to fill the context for
	 * @param InOutContext - The context to fill
	 * @param bIsInitialization - Whether this fill is occurring as part of the actor creation stage
	 * @param bForceTeleportResetOnly - Whether ForceClothNextUpdateTeleportAndReset instead of Simulate and AppendSimulationData will be called.
	 */
	// TODO: make this pure virtual in the new interface.
	virtual void FillContextAndPrepareTick(const USkeletalMeshComponent* InComponent, float InDeltaTime, IClothingSimulationContext* InOutContext, bool bIsInitialization, bool bForceTeleportResetOnly)
	{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return FillContext(const_cast<USkeletalMeshComponent*>(InComponent), InDeltaTime, InOutContext, bIsInitialization);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	UE_DEPRECATED(5.7, "Use FillContextAndPrepareTick instead.")
	virtual void FillContext(USkeletalMeshComponent* InComponent, float InDeltaTime, IClothingSimulationContext* InOutContext, bool bIsInitialization)
	{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return FillContext(InComponent, InDeltaTime, InOutContext);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
	UE_DEPRECATED(5.7, "Use FillContextAndPrepareTick instead.")
	virtual void FillContext(USkeletalMeshComponent* InComponent, float InDeltaTime, IClothingSimulationContext* InOutContext) {}

	/** Initialize the simulation, will be called before any Simulate calls */
	virtual void Initialize() = 0;

	/**
	 * Shutdown the simulation, this should clear ALL resources as we no longer expect to
	 * call any other function on this simulation without first calling Initialize again.
	 */
	virtual void Shutdown() = 0;

	/**
	 * Called by the engine to detect whether or not the simulation should run, essentially
	 * are there any actors that need to simulate in this simulation
	 */
	UE_DEPRECATED(5.7, "This method has not been used consistently and has been replaced with ShouldSimulateLOD")
	virtual bool ShouldSimulate() const
	{
		return true;
	}

	/** Called by the engine to determine if this simulation can run this tick at this LOD.
	 *  ForceClothNextUpdateTeleportAndReset rather than Simulate and AppendSimulationData will be called this tick.
	 */
	 // TODO: make this pure virtual in the new interface.
	virtual bool ShouldSimulateLOD(int32 OwnerLODIndex) const
	{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return ShouldSimulate();
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	/**
	 * Run a single tick of the simulation.
	 * The pointer InContext is guaranteed (when called by the engine) to be the context allocated in
	 * CreateContext and can be assumed to be safely castable to any derived type allocated there.
	 * New callers should make care to make sure only the correct context is ever passed through
	 * @param InContext - The context to use during simulation, will have been filled in FillContextAndPrepareTick
	 */
	 // TODO: make this pure virtual in the new interface. Indicate that this can be called asynchronously
	virtual void Simulate(const IClothingSimulationContext* InContext)
	{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return Simulate(const_cast<IClothingSimulationContext*>(InContext));
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
	
	UE_DEPRECATED(5.7, "Use const argument version instead,")
	virtual void Simulate(IClothingSimulationContext* InContext) {}

	/** Called instead of Simulate when not ticking.*/
	 // TODO: make this pure virtual in the new interface. Indicate that this can be called asynchronously
	virtual void ForceClothNextUpdateTeleportAndReset() {};

	/** Hard reset the simulation without necessarily recreating cloth actors. */
	// TODO: make this pure virtual in the new interface.
	virtual void HardResetSimulation(const IClothingSimulationContext* InContext) {};

	/** Simulation should remove all of it's actors when next possible and free them */
	virtual void DestroyActors() = 0;

	/** 
	 * Destroy a context object, engine will always pass a context created using CreateContext 
	 * @param InContext - The context to destroy
	 */
	virtual void DestroyContext(IClothingSimulationContext* InContext) = 0;

	/** 
	 * Fill FClothSimulData map for the clothing simulation. Should fill a map pair per-actor. 
	 * Do not remove InOutData elements which you are not responsible for: they may have been written by a different instance.
	 * @param InOutData - The simulation data to write to
	 * @param OwnerComponent - the component that owns the simulation
	 * @param OverrideComponent - An override component if bound to a leader pose component
	 */
	// TODO: make this pure virtual in the new interface.
	virtual void AppendSimulationData(TMap<int32, FClothSimulData>& InOutData, const USkeletalMeshComponent* OwnerComponent, const USkinnedMeshComponent* OverrideComponent) const 
	{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		GetSimulationData(InOutData, const_cast<USkeletalMeshComponent*>(OwnerComponent), const_cast<USkinnedMeshComponent*>(OverrideComponent));
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	UE_DEPRECATED(5.7, "Use AppendSimulationData instead.")
	virtual void GetSimulationData(TMap<int32, FClothSimulData>& OutData, USkeletalMeshComponent* InOwnerComponent, USkinnedMeshComponent* InOverrideComponent) const {}

	/** Get the bounds of the simulation mesh in local simulation space */
	virtual FBoxSphereBounds GetBounds(const USkeletalMeshComponent* InOwnerComponent) const = 0;

	/**
	 * Called by the engine when an external object wants to inject collision data into this simulation above
	 * and beyond what is specified in the asset for the internal actors
	 * Examples: Scene collision, collision for parents we are attached to
	 * @param InData - Collisions to add to this simulation
	 */
	virtual void AddExternalCollisions(const FClothCollisionData& InData) = 0;

	/**
	 * Called by the engine when external collisions are no longer necessary or when they need to be updated
	 * with some of the previous collisions removed. It is recommended in derived simulations to avoid freeing
	 * any allocations regarding external collisions as it is likely more will be added soon after this call
	 */
	virtual void ClearExternalCollisions() = 0;

	/**
	 * Called by the engine to request data on all active collisions in a simulation. if bIncludeExternal is
	 * true, derived implementations should add the asset collisions and any collisions added at runtime, if
	 * false only the collisions from the asset should be considered
	 * @param OutCollisions - Array to write collisions to
	 * @param bIncludeExternal - Whether or not external collisions should be retrieved, or just asset collisions
	 */
	virtual void GetCollisions(FClothCollisionData& OutCollisions, bool bIncludeExternal = true) const = 0;

public:
	/**
	 * Set the number of iterations used by the solver.
	 * Implementation is not considered thread safe, and therefore this function must be called at a synchronization point.
	 */
	virtual void SetNumIterations(int32 /*NumIterations*/) {}
	/**
	 * Set the maximum number of iterations used by the solver.
	 * Implementation is not considered thread safe, and therefore this function must be called at a synchronization point.
	 */
	virtual void SetMaxNumIterations(int32 /*MaxNumIterations*/) {}
	/**
	 * Set the number of substeps used by the solver.
	 * Implementation is not considered thread safe, and therefore this function must be called at a synchronization point.
	 */
	virtual void SetNumSubsteps(int32 /*NumSubsteps*/) {}

	UE_DEPRECATED(5.7, "GatherStats is unused and will be removed from future interfaces. Do not override.")
	virtual void GatherStats() const {}

	/** Return the number of simulated cloths. Implementation must be thread safe. */
	virtual int32 GetNumCloths() const { return 0;  }
	/** Return the number of kinematic (fixed) particles. Implementation must be thread safe. */
	virtual int32 GetNumKinematicParticles() const { return 0; }
	/** Return the number of dynamic (simulated) particles. Implementation must be thread safe. */
	virtual int32 GetNumDynamicParticles() const { return 0; }
	/**
	 * Return the number of iterations used by the solver.
	 * This is the maximum used as an indicative value only, as this could vary between cloths.
	 * Implementation must be thread safe.
	 */
	virtual int32 GetNumIterations() const { return 0; }
	/**
	 * Return the number of substeps used by the solver.
	 * This is the maximum used as an indicative value only, as this could vary between cloths.
	 * Implementation must be thread safe.
	 */
	virtual int32 GetNumSubsteps() const { return 0; }
	/** Return the simulation time in ms. Implementation must be thread safe. */
	virtual float GetSimulationTime() const { return 0.f; }
	/** Return whether the simulation is teleported. Implementation must be thread safe. */
	virtual bool IsTeleported() const { return false; }

	/** Update the forces coming from the world. */
	virtual void UpdateWorldForces(const USkeletalMeshComponent* OwnerComponent) {};
};
