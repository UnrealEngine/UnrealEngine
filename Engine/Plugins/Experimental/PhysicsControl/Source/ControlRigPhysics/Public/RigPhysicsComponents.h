// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Rigs/RigPhysics.h"
#include "PhysicsControlData.h"
#include "RigPhysicsComponents.generated.h"

struct FRigVMExecuteContext;
struct FRigBaseElement;
struct FRigControlElement;
class URigHierarchy;
class FRigElementKeyRedirector;

/** Determines in what space the simulation should run */
UENUM()
enum class ERigPhysicsSimulationSpace : uint8
{
	/** Simulate in world space. Moving the skeletal mesh will generate velocity changes */
	WorldSpace,
	/** Simulate in component space. Moving the entire skeletal mesh will have no affect on velocities */
	ComponentSpace,
	/**
	 * Simulate in the space of the specified bone. Moving the entire skeletal mesh and/or the Bone
	 * will have no affect on in the simulation.
	 */
	BoneSpace,
};

USTRUCT(BlueprintType)
struct FRigPhysicsSimulationSpaceSettings
{
	GENERATED_BODY()

	// Multiplier on the components of velocity and acceleration that are passed to the simulation. Usually from 0.0 to 1.0 to 
	// reduce the effects of jumping and crouching on the simulation, but it can be higher than 1.0 if you need to exaggerate this motion for some reason.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings)
	FVector MovementScale = FVector(1, 1, 1);

	// A clamp on the effective world-space velocity that is passed to the simulation. Units are cm/s. The default value effectively means "unlimited". It is not usually required to
	// change this but you would reduce this to limit the effects of drag on the bodies in the simulation (if you have bodies that have LinearDrag set to non-zero in the physics asset). 
	// Expected values in this case would be somewhat less than the usual velocities of your object which is commonly a few hundred for a character.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (ClampMin = "0.0"))
	float MaxLinearVelocity = 10000;

	// A clamp on the effective world-space angular velocity that is passed to the simulation. Units are radian/s, so a value of about 6.0 is one rotation per second.
	// The default value effectively means "unlimited". You would reduce this (and MaxAngularAcceleration) to limit how much bodies "fly out" when the actor spins on the spot. 
	// This is especially useful if you have characters than can rotate very quickly and you would probably want values around or less than 10 in this case.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (ClampMin = "0.0"))
	float MaxAngularVelocity = 10000;

	// A clamp on the effective world-space acceleration that is passed to the simulation. Units are cm/s/s. The default value effectively means "unlimited". 
	// This property is used to stop the bodies of the simulation flying out when suddenly changing linear speed. It is useful when you have characters than can 
	// changes from stationary to running very quickly such as in an FPS. A common value for a character might be in the few hundreds.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (ClampMin = "0.0"))
	float MaxLinearAcceleration = 10000;

	// A clamp on the effective world-space angular accleration that is passed to the simulation. Units are radian/s/s. The default value effectively means "unlimited". 
	// This has a similar effect to MaxAngularVelocity, except that it is related to the flying out of bodies when the rotation speed suddenly changes. Typical limist for
	// a character might be around 100.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (ClampMin = "0.0"))
	float MaxAngularAcceleration = 10000;

	// Global multiplier on the effects of simulation space movement on the simulation
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings)
	float SpaceMovementAmount = 1.0f;

	// Additional linear drag applied to every body in addition to linear drag specified on them in the physics asset. 
	// When combined with ExternalLinearVelocity, this can be used to add a temporary wind-blown effect without having to tune linear drag on 
	// all the bodies in the physics asset. The result is that each body has a force equal to -ExternalLinearDragV * ExternalLinearVelocity applied to it, in 
	// additional to all other forces. The vector is in simulation local space.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings)
	FVector ExternalLinearDragV = FVector::ZeroVector;

	// Additional velocity that is added to the component velocity so the simulation acts as if the actor is moving at speed, even when stationary. 
	// Vector is in world space. Units are cm/s. Could be used for a wind effects etc. Typical values are similar to the velocity of the object or effect, 
	// and usually around or less than 1000 for characters/wind.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings)
	FVector ExternalLinearVelocity = FVector::ZeroVector;

	// Additional angular velocity that is added to the component angular velocity. This can be used to make the simulation act as if the actor is rotating
	// even when it is not. E.g., to apply physics to a character on a podium as the camera rotates around it, to emulate the podium itself rotating.
	// Vector is in world space. Units are rad/s.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings)
	FVector ExternalAngularVelocity = FVector::ZeroVector;
};

USTRUCT(BlueprintType)
struct CONTROLRIGPHYSICS_API FRigPhysicsDynamics
{
	GENERATED_BODY()

	friend FArchive& operator <<(FArchive& Ar, FRigPhysicsDynamics& Data)
	{
		Ar << Data.Mass;
		Ar << Data.bOverrideCentreOfMass;
		Ar << Data.CentreOfMassOverride;
		Ar << Data.bOverrideMomentsOfInertia;
		Ar << Data.MomentsOfInertiaOverride;
		return Ar;
	}

	// The total mass of this body.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Dynamics)
	float Mass = 1.0f;

	// Use this to specify the location of the centre of mass
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Dynamics)
	bool bOverrideCentreOfMass = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Dynamics, meta = (EditCondition = "bOverrideCentreOfMass"))
	FVector CentreOfMassOverride;

	// Use this to specify the moments of inertia
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Dynamics)
	bool bOverrideMomentsOfInertia = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Dynamics, meta = (EditCondition = "bOverrideMomentsOfInertia"))
	FVector MomentsOfInertiaOverride = FVector(1.0f, 1.0f, 1.0f);

};

USTRUCT(BlueprintType)
struct CONTROLRIGPHYSICS_API FRigPhysicsCollisionShape
{
	GENERATED_BODY()

	/** Offset used when generating contact points. This allows you to smooth out
	the Minkowski sum by radius R. Useful for making objects slide smoothly
	on top of irregularities  */
	UPROPERTY(Category = Shape, EditAnywhere)
	float RestOffset = 0.0f;

	UPROPERTY(Category = Shape, EditAnywhere)
	FName Name;

	/** True if this shape should contribute to the overall mass of the body it
		belongs to. This lets you create extra collision volumes which do not affect
		the mass properties of an object. */
	UPROPERTY(Category = Shape, EditAnywhere)
	bool bContributeToMass = true;
};

USTRUCT(BlueprintType)
struct CONTROLRIGPHYSICS_API FRigPhysicsCollisionBox : public FRigPhysicsCollisionShape
{
	GENERATED_BODY()

	friend FArchive& operator <<(FArchive& Ar, FRigPhysicsCollisionBox& Data)
	{
		Ar << Data.TM;
		Ar << Data.Extents;
		return Ar;
	}

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Shapes)
	FTransform TM;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Shapes)
	FVector Extents;
};

USTRUCT(BlueprintType)
struct CONTROLRIGPHYSICS_API FRigPhysicsCollisionSphere : public FRigPhysicsCollisionShape
{
	GENERATED_BODY()

	friend FArchive& operator <<(FArchive& Ar, FRigPhysicsCollisionSphere& Data)
	{
		Ar << Data.TM;
		Ar << Data.Radius;
		return Ar;
	}

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Shapes)
	FTransform TM;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Shapes)
	float Radius;
};

USTRUCT(BlueprintType)
struct CONTROLRIGPHYSICS_API FRigPhysicsCollisionCapsule : public FRigPhysicsCollisionShape
{
	GENERATED_BODY()

	friend FArchive& operator <<(FArchive& Ar, FRigPhysicsCollisionCapsule& Data)
	{
		Ar << Data.TM;
		Ar << Data.Radius;
		Ar << Data.Length;
		return Ar;
	}

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Shapes)
	FTransform TM;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Shapes)
	float Radius;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Shapes)
	float Length;
};

USTRUCT(BlueprintType)
struct CONTROLRIGPHYSICS_API FRigPhysicsCollision
{
	GENERATED_BODY()

	friend FArchive& operator <<(FArchive& Ar, FRigPhysicsCollision& Data)
	{
		Ar << Data.Boxes;
		Ar << Data.Spheres;
		Ar << Data.Capsules;
		return Ar;
	}

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Shapes)
	TArray<FRigPhysicsCollisionBox> Boxes;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Shapes)
	TArray<FRigPhysicsCollisionSphere> Spheres;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Shapes)
	TArray<FRigPhysicsCollisionCapsule> Capsules;

	bool IsEmpty() const { return Boxes.IsEmpty() && Spheres.IsEmpty() && Capsules.IsEmpty(); }
};

USTRUCT(BlueprintType)
struct CONTROLRIGPHYSICS_API FRigPhysicsArticulation
{
	GENERATED_BODY()

	friend FArchive& operator <<(FArchive& Ar, FRigPhysicsArticulation& Data)
	{
		Ar << Data.bEnable;
		Ar << Data.ParentBody;
		Ar << Data.bAutoCalculateParentOffset;
		Ar << Data.bAutoCalculateChildOffset;
		Ar << Data.ExtraParentOffset;
		Ar << Data.ExtraChildOffset;
		Ar << Data.LinearLimit;
		Ar << Data.AngularLimit;
		return Ar;
	}

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Articulation)
	bool bEnable = true;

	// The body element that will be used as the parent for the articulation (the child will always
	// be whatever body this articulation is owned by. If it is unset, then a suitable body will be
	// searched for (by assuming this body is the child of a bone which is the child of a parent
	// bone which has a body. If it is otherwise invalid, or the parent bone is not physical, then
	// no articulation will be created.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Articulation)
	FRigComponentKey ParentBody;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Articulation)
	bool bAutoCalculateParentOffset = true;

	// The parent frame offset applied after any auto-calculation
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Articulation)
	FTransform ExtraParentOffset;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Articulation)
	bool bAutoCalculateChildOffset = true;

	// The child frame offset applied after any auto-calculation
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Articulation)
	FTransform ExtraChildOffset;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Articulation)
	FVector LinearLimit = FVector::ZeroVector;

	// Angular limit in degrees
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Articulation)
	FVector AngularLimit = FVector::ZeroVector;
};

USTRUCT(BlueprintType)
struct CONTROLRIGPHYSICS_API FRigPhysicsBodySolverSettings
{
	GENERATED_BODY()

	FRigPhysicsBodySolverSettings(
		FRigPhysicsSolverID InSolverID = FRigPhysicsSolverID(), FRigElementKey InTargetBone = FRigElementKey())
		: SolverID(InSolverID), TargetBone(InTargetBone) {}

	friend FArchive& operator <<(FArchive& Ar, FRigPhysicsBodySolverSettings& Data)
	{
		Ar << Data.SolverID;
		Ar << Data.TargetBone;
		return Ar;
	}

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Articulation)
	FRigPhysicsSolverID SolverID;

	/// The bone that is used to initialize physics, as well as what to track when the body is set to be kinematic.
	/// Note that if this is unset, the it will default to the parent of the physics element.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Articulation)
	FRigElementKey SourceBone;

	/// The bone that is written to following simulation. Note that if this is unset, the it will
	/// default to the parent of the physics element.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Articulation)
	FRigElementKey TargetBone;
};


USTRUCT(BlueprintType)
struct CONTROLRIGPHYSICS_API FRigPhysicsComponent : public FRigBaseComponent
{
public:

	GENERATED_BODY()
	DECLARE_RIG_COMPONENT_METHODS(FRigPhysicsComponent)

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Physics, meta = (ShowOnlyInnerProperties))
	FRigPhysicsBodySolverSettings BodySolverSettings;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Physics, meta = (ShowOnlyInnerProperties))
	FRigPhysicsDynamics Dynamics;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Physics, meta = (ShowOnlyInnerProperties))
	FRigPhysicsCollision Collision;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Physics, meta = (ShowOnlyInnerProperties))
	FRigPhysicsArticulation Articulation;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Physics)
	FPhysicsControlModifierData BodyData;

	virtual void Save(FArchive& A) override;
	virtual void Load(FArchive& Ar) override;

private:

	friend class URigHierarchy;
	friend struct FRigBaseElement;
};

USTRUCT(BlueprintType)
struct CONTROLRIGPHYSICS_API FRigPhysicsSolverSettings
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = SolverSettings)
	ERigPhysicsSimulationSpace SimulationSpace = ERigPhysicsSimulationSpace::WorldSpace;

	// The space in which collision shapes are defined
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = SolverSettings)
	ERigPhysicsSimulationSpace CollisionSpace = ERigPhysicsSimulationSpace::WorldSpace;

	/** The bone to use for the collision or simulation space (only relevant if one is set to BoneSpace) */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (EditCondition = "SimulationSpace == ERigPhysicsSimulationSpace::BoneSpace"))
	FRigElementKey SpaceBone;

	// The collision shapes defined in the collision space - e.g. for representing a ground etc
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Physics, meta = (ShowOnlyInnerProperties))
	FRigPhysicsCollision Collision;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = SolverSettings)
	FVector Gravity = FVector(0, 0, -981.0);

	/**
	 * The number of position iterations to run. The position solve is responsible for de-penetration.
	 * Increasing this will improve simulation stability, but increase the cost.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = SolverSettings)
	int32 PositionIterations = 6;

	/**
	 * The number of velocity iterations to run. The velocity solve is responsible for restitution (bounce) and friction.
	 * This should usually be 1, but could be 0 if you don't care about friction and restitution.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = SolverSettings)
	int32 VelocityIterations = 1;

	/**
	 * The number of projection iterations to run. The projection phase is a final pass over the constraints, applying
	 * a semi-physical correction to any joint errors remaining after the position and velocity solves. It can be
	 * very helpful to stabilize joint chains, but can cause issues with collision response. The projection magnitude
	 * can be controlled per-constraint in the constraint settings (assuming ProjectionIteration is not zero).
	 * This should be left as 1 in almost all cases.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = SolverSettings)
	int32 ProjectionIterations = 1;

	/**
	 * When bodies are penetrating, this is the maximum velocity delta that can be applied in one frame.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = SolverSettings, meta = (ClampMin = 0))
	float MaxDepenetrationVelocity = 0.0f;

	/**
	 * The recommended fixed timestep for the RBAN solver. Set to 0 to run with variable timestep (default).
	 * NOTE: If this value is non-zero and less than the current frame time, the simulation will step multiple times
	 * which increases the cost.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = SolverSettings, meta = (ClampMin = 0))
	float FixedTimeStep = 0.0f;

	// The maximum number of solver steps that can be made
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = SolverSettings, meta = (ClampMin = 1))
	int32 MaxTimeSteps = 10;

	/**
	 * If a variable timestep is in use, this is the maximum delta time that can be used. If this is smaller than the
	 * requested total delta time then multiple steps will be used.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = SolverSettings, meta = (ClampMin = 0))
	float MaxDeltaTime = 1.f / 30.f;

	/**
	 * Whether to use the linear or non-linear solver for RBAN Joints. The linear solver is significantly cheaper than
	 * the non-linear solver when you are running multiple iterations, but is more likely to suffer from jitter.
	 * In general you should try to use the linear solver and increase the PositionIterations to improve stability if
	 * possible, only using the non-linear solver as a last resort.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = SolverSettings)
	bool bUseLinearJointSolver = true;

	/**
	 * When solving joints, whether to solve the positions last (as opposed to the orientations)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = SolverSettings)
	bool bSolveJointPositionsLast = true;

	/**
	 * It enables the use of multi-point contact manifolds, which are created only once at the start of each tick.
	 * When disabled, a single-point contact is generated in each solver iteration which is more expensive.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = CollisionSettings)
	bool bUseManifolds = true;
};
