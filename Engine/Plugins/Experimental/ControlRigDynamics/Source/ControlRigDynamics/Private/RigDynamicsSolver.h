// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigDynamicsHelpers.h"

#include "RigParticleSimulation.h"
#include "RigDynamicsSimulationSpace.h"

#include "Rigs/RigHierarchyCache.h"

using RigParticleSimulation::FSimVector;
using RigParticleSimulation::FSimTransform;
using RigParticleSimulation::FSimVector2D;

struct FRigVMExecuteContext;
struct FRigVMDrawInterface;
class URigHierarchy;

//======================================================================================================================
// This is the main solver for Dynamics, handling the particles and constraints, as well as reading
// from/writing back to the hierarchy.
//======================================================================================================================
struct FRigDynamicsSolver
{
public:
	FRigDynamicsSolver(const FName InOwnerName);

	// This will initialise/create the simulation and then create everything we need in it. 
	void Instantiate(
		const FRigVMExecuteContext&        ExecuteContext, 
		URigHierarchy&                     Hierarchy,
		const FRigDynamicsSolverComponent& SolverComponent);

	// Integrates the simulation forwards.
	// If DeltaTimeOverride is +ve, then that value is used.
	// If it is zero, then delta time is taken from the execute context
	// If it is negative, then the simulation isn't stepped.
	void StepSimulation(
		const FRigVMExecuteContext&        ExecuteContext, 
		URigHierarchy&                     Hierarchy,
		const FRigDynamicsSolverComponent& SolverComponent,
		const AActor*                      OwningActorPtr,
		const float                        DeltaTimeOverride, 
		const float                        Alpha);

	// Draws shapes etc 
	void Draw(
		FRigVMDrawInterface*                     DI,
		const URigHierarchy&                     Hierarchy,
		const UWorld*                            DebugWorld,
		const FRigDynamicsVisualizationSettings& VisualizationSettings) const;

private:
	// Returns the index into ComponentInfos/Particles for the given element, or INDEX_NONE
	int32 GetParticleIndexSlow(const FRigBaseElement& Element, const URigHierarchy& Hierarchy);

	// Returns the index into ComponentInfos/Particles for the given element, or INDEX_NONE
	int32 GetParticleIndexSlow(const FRigComponentKey& ComponentKey) const;

	// Returns the index into ComponentInfos/Particles for the parent of the given element, or INDEX_NONE
	int32 GetParentParticleIndexSlow(const FRigBaseElement& Element, const URigHierarchy& Hierarchy);

	// Returns the index into ComponentInfos/Particles for the parent of the given particle, or INDEX_NONE
	int32 GetParentParticleIndexSlow(int32 ParticleIndex, const URigHierarchy& Hierarchy);

	// This will prepare things - e.g. read from the hierarchy target positions etc
	void UpdatePreDynamics(
		URigHierarchy& Hierarchy, const FRigDynamicsSolverComponent& SolverComponent, float DeltaTime);

	// This will read back from the simulation into the hierarchy
	void UpdatePostDynamics(URigHierarchy& Hierarchy, const FRigDynamicsSolverComponent& SolverComponent, float Alpha);

	static void UpdateSimulationSpaceStateTransforms(
		const FRigVMExecuteContext&          ExecuteContext,
		URigHierarchy&                       Hierarchy,
		const FRigDynamicsSolverComponent&   SolverComponent,
		float                                DeltaTime,
		FRigDynamicsSimulationSpaceState&    OutState);

private:

	// A name that identifies what owns us - just used for debugging/logging
	FName OwnerName;

	// Instantiation can be explicit, or triggered automatically on the StepSimulation call - track
	// whether it is needed.
	bool bNeedToInstantiate = true;

	// Each array here here is paired with the relevant one in the simulation state. Infos contain
	// data that refers to control rig, and is used to process inputs. The simulation state data are
	// used by the simulation, and should be packed as tightly as possible. I have tried baking the
	// arrays to pack them into contiguous memory, but it made no measurable improvement.
	//
	// Note that the simulation might have more objects than we have - but the indexing between
	// these and those should still match.
	TArray<FTransform>           ParticleTargetTMs;
	TArray<FCachedRigComponent>  ParticleOwnerComponents;
	TArray<FCachedRigComponent>  HardDistanceConstraintOwnerComponents;
	TArray<FCachedRigComponent>  SoftDistanceConstraintOwnerComponents;
	TArray<FCachedRigComponent>  ColliderOwnerComponents;
	TArray<FCachedRigComponent>  ConeLimitOwnerComponents;

	// Index into SimulationState.Colliders for the solver-level collider, or INDEX_NONE if none
	// This should normally end up being the last collider (if it's not INDEX_NONE)
	int32 SolverColliderIndex = INDEX_NONE;

	RigParticleSimulation::FSimulationState SimulationState;

	FRigDynamicsSimulationSpaceState SimulationSpaceState;
	RigParticleSimulation::FSimulationSpaceMotion SimulationSpaceMotion;
};
