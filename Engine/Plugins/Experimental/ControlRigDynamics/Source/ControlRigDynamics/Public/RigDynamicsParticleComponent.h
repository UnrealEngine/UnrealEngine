// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Rigs/RigHierarchyComponents.h"

#include "PhysicsControlData.h"

#include "RigParticleSimulation.h"

#include "RigDynamicsParticleComponent.generated.h"

#define UE_API CONTROLRIGDYNAMICS_API

constexpr float RigDynamicsDefaultParticleRadius = 5.0f;
constexpr float RigDynamicsDefaultParticleMass = 1.0f;
//======================================================================================================================
USTRUCT(BlueprintType)
struct FRigDynamicsParticleProperties
{
	GENERATED_BODY()

	friend FArchive& operator <<(FArchive& Ar, FRigDynamicsParticleProperties& Data);

	// The radius of the particle, used for collision
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics, meta = (ClampMin = "0.0", Units = "Centimeters"))
	float Radius = RigDynamicsDefaultParticleRadius;

	// The mass of the particle, affecting how it will respond to constraints (and external forces etc)
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics, meta = (ClampMin = "0.0001", Units = "Kilograms"))
	float Mass = RigDynamicsDefaultParticleMass;

	// How the particle moves
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics)
	ERigParticleSimulationMovementType MovementType = ERigParticleSimulationMovementType::Simulated;

	// Scales the solver gravity
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics)
	float GravityMultiplier = 1.0f;

	// The strength which we drive towards the target (when simulated). This is the oscillation
	// frequency, so low values will be soft and springy, but values significantly above
	// 1/timestep will track the target very accurately.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics, meta = (ClampMin = "0.0", Units = "Hertz"))
	float Strength = 2.0f;

	// DampingRatio for the particle
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics, meta = (ClampMin = "0.0"))
	float DampingRatio = 0.5f;

	// Additional damping for the particle
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics, meta = (ClampMin = "0.0", Units = "Hertz"))
	float ExtraDamping = 0.0f;

	// Ether drag (1/time). Particle velocity in simulation space is relaxed toward the local ether
	// (world-at-rest, plus any simulation-space motion scaled by the solver's linear/angular drag
	// multipliers). For unit mass the relaxation timescale is 1/Drag; lighter particles damp faster.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics, meta = (ClampMin = "0.0", Units = "Hertz"))
	float Drag = 0.0f;

	// If TargetVelocityInfluence = 1 then the target's velocity will be used for damping. If 0 then the
	// damping is in simulation space.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics)
	float TargetVelocityInfluence = 1.0f;

	// 0 = SimSpace (child tracks absolute animation target), 1 = directional (child+parent track
	// animation direction). Values between blend the two modes.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics, meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float TargetMode = 0.5f;

	// Constrains this particle to align with the target direction from its parent, to within this
	// angle (in degrees). This effectively gives us a limit on the deviation from the target pose.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics, meta = (ClampMin = "0.0", Units = "Degrees"))
	float AngleLimit = 0.0f;

	// The strength of the angle limit constraint (oscillation frequency). High values impose the
	// limit more rigidly, low values allow soft/springy deviation before settling. Zero disables
	// the angle limit.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics, meta = (ClampMin = "0.0", Units = "Hertz"))
	float AngleLimitStrength = 0.0f;

	// If false, this particle ignores all colliders regardless of NoCollisionColliders. 
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics)
	bool bCollideWithColliders = true;

	// A list of colliders we shouldn't collide with
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics)
	TArray<FRigComponentKey> NoCollisionColliders;

	// A list of other particles we should collide with
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics)
	TArray<FRigComponentKey> CollisionParticles;

	// A list of confiners that will keep this particle inside their shapes (opt-in).
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics)
	TArray<FRigComponentKey> Confiners;
};

//======================================================================================================================
// A single per-frame force record queued by the AddDynamicsParticleForce node and consumed by the
// solver in UpdatePreDynamics. Particles have no orientation or extents, so there is no torque or
// location offset; just a direction/magnitude, the space the direction is given in, and the
// interpretation (force / acceleration / impulse / velocity change).
//======================================================================================================================
USTRUCT(BlueprintType)
struct FRigDynamicsParticleForce
{
	GENERATED_BODY()

	FRigDynamicsParticleForce() = default;

	FRigDynamicsParticleForce(
		const FVector& InForce, EPhysicsControlSpace InSpace, EPhysicsControlForceType InType)
		: Force(InForce), Space(InSpace), Type(InType) {}

	// Direction and magnitude. Interpretation (units etc) depends on Type.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Force)
	FVector Force = FVector::ZeroVector;

	// Frame the Force is expressed in. Body means the space of the particle's owning bone in the
	// input pose (animation pose at the time of the step, before simulation writeback).
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Force)
	EPhysicsControlSpace Space = EPhysicsControlSpace::World;

	// How Force is interpreted: Force (kg cm/s^2), Acceleration (cm/s^2, mass-independent),
	// Impulse (kg cm/s, one-shot momentum change), VelocityChange (cm/s, one-shot, mass-independent).
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Force)
	EPhysicsControlForceType Type = EPhysicsControlForceType::Force;
};

//======================================================================================================================
// A component that can be added to a joint/element that defines how a dynamics particle can be
// attached to it.
//======================================================================================================================
USTRUCT(BlueprintType)
struct FRigDynamicsParticleComponent : public FRigBaseComponent
{
public:
	GENERATED_BODY()
	DECLARE_RIG_COMPONENT_METHODS(FRigDynamicsParticleComponent)

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Dynamics, meta = (ShowOnlyInnerProperties))
	FRigDynamicsParticleProperties ParticleProperties;

	// Per-frame queue of forces appended by AddDynamicsParticleForce nodes during the rig's
	// forwards-execution event. Consumed by FRigDynamicsSolver::UpdatePreDynamics each step (or
	// cleared when a step is skipped via Alpha <= 0). 
	UPROPERTY(Transient)
	TArray<FRigDynamicsParticleForce> PendingForces;

	UE_API virtual void Save(FArchive& Ar) override;
	UE_API virtual void Load(FArchive& Ar) override;

	virtual FName GetDefaultComponentName() const override { return GetDefaultName(); }
	static FName GetDefaultName() { return TEXT("DynamicsParticle"); }

protected:
	void Serialize(FArchive& Ar);
};

#undef UE_API
