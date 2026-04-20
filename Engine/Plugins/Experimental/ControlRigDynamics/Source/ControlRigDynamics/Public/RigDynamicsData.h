// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Rigs/RigHierarchyComponents.h"

#include "RigDynamicsData.generated.h"

#define UE_API CONTROLRIGDYNAMICS_API

constexpr float RigDynamicsDefaultColliderSize = 10.0f;

//======================================================================================================================
USTRUCT(BlueprintType)
struct FRigDynamicsColliderBox
{
	GENERATED_BODY()

	FRigDynamicsColliderBox() {}

	FRigDynamicsColliderBox(const FName InName, const FTransform& InTM, const FVector& InExtents)
		: Name(InName), TM(InTM), Extents(InExtents) {}

	// Shape name is optional/only used for identification
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Shape)
	FName Name;

	// Position and orientation (scale is ignored)
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Shape, meta=(MakeEditWidget=true))
	FTransform TM;

	// These are the full extents of the box in each axis
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Shape, meta = (ClampMin = "0.0", Units = "Centimeters"))
	FVector Extents = FVector::OneVector * RigDynamicsDefaultColliderSize;
};

//======================================================================================================================
USTRUCT(BlueprintType)
struct FRigDynamicsColliderCapsule
{
	GENERATED_BODY()

	FRigDynamicsColliderCapsule() {}

	FRigDynamicsColliderCapsule(const FName InName, const FTransform& InTM, const float InRadius, const float InLength)
		: Name(InName), TM(InTM), Radius(InRadius), Length(InLength) {}

	// Shape name is optional/only used for identification
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Shape)
	FName Name;

	// Position and orientation (scale is ignored)
	// Main axis will be along +Z. 
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Shape, meta=(MakeEditWidget=true))
	FTransform TM;

	// Capsule radius
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Shape, meta = (ClampMin = "0.0", Units = "Centimeters"))
	float Radius = RigDynamicsDefaultColliderSize;

	// This is the length of the core part of the capsule. The total length will be Length + 2 * Radius
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Shape, meta = (ClampMin = "0.0", Units = "Centimeters"))
	float Length = RigDynamicsDefaultColliderSize;
};

//======================================================================================================================
USTRUCT(BlueprintType)
struct FRigDynamicsColliderPlane
{
	GENERATED_BODY()

	FRigDynamicsColliderPlane() {}

	FRigDynamicsColliderPlane(const FName InName, const FTransform& InTM, const FVector2D& InExtents)
		: Name(InName), TM(InTM), Extents(InExtents) {}

	// Shape name is optional/only used for identification
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Shape)
	FName Name;

	// Position defines a point on the plane. Plane faces in the +ve Z direction
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Shape, meta=(MakeEditWidget=true))
	FTransform TM;

	// Extents of the plane
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Shape, meta = (ClampMin = "0.0", Units = "Centimeters"))
	FVector2D Extents = FVector2D(RigDynamicsDefaultColliderSize * 10.0f);
};

//======================================================================================================================
USTRUCT(BlueprintType)
struct FRigDynamicsColliderCollection
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Shapes)
	TArray<FRigDynamicsColliderBox> Boxes;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Shapes)
	TArray<FRigDynamicsColliderCapsule> Capsules;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Shapes)
	TArray<FRigDynamicsColliderPlane> Planes;

	bool IsEmpty() const { return Boxes.IsEmpty() && Capsules.IsEmpty() && Planes.IsEmpty(); }
	int32 NumShapes() const { return Boxes.Num() + Capsules.Num() + Planes.Num(); }
};

//======================================================================================================================
// Specifies what space the simulation should run in.
UENUM()
enum class ERigDynamicsSimulationSpace : uint8
{
	/** Simulate in world space. Moving the skeletal mesh will generate velocity changes */
	World,
	/** 
	* Simulate in component space. Moving the entire skeletal mesh will have no effect on velocities 
	* unless this is explicitly enabled in the simulation space settings */
	Component,
	/**
	* Simulate in the space of the specified bone. Moving the entire skeletal mesh and/or the Bone
	* will have no effect on velocities unless this is explicitly enabled in the simulation space settings.
	*/
	SpaceBone,
};

//======================================================================================================================
// Configuration/settings for the dynamics solver
USTRUCT(BlueprintType)
struct FRigDynamicsSolverSettings
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = SolverSettings)
	ERigDynamicsSimulationSpace SimulationSpace = ERigDynamicsSimulationSpace::Component;

	// The space in which collision shapes are defined
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = SolverSettings)
	ERigDynamicsSimulationSpace CollisionSpace = ERigDynamicsSimulationSpace::Component;

	// The bone to use for the collision or simulation space (only relevant if one is set to SpaceBone)
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = SolverSettings)
	FRigElementKey SpaceBone = FRigElementKey(TEXT(""), ERigElementType::Bone);

	// The collider shapes defined in the collision space - e.g. for representing a ground etc
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = SolverSettings, meta = (ShowOnlyInnerProperties))
	FRigDynamicsColliderCollection Colliders;

	// Gravity in world space. This can be scaled by each particle.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = SolverSettings)
	FVector Gravity = FVector(0.0f, 0.0f, -981.0f);

	// The maximum timestep of any step.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = SolverSettings, meta = (ClampMin = "0.0", Units = "Seconds"))
	float MaxTimeStep = 1.0f;

	// The maximum number of steps that the update can be divided into. If MaxNumSteps * MaxTimeStep
	// is less than the update time, the simulation will run "slow".
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = SolverSettings, meta = (ClampMin = "0"))
	int32 MaxNumSteps = 1;

	// This is the total number of iterations, including iterating over the particle targets. This
	// can normally be 1, unless you want to track targets with very accurate spring behaviour.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = SolverSettings, meta = (ClampMin = "0"))
	int32 NumIterations = 1;

	// The number of constraint (distance and collision) sub-iterations. Along-chain constraints
	// will be one-way on the last iteration, so it this is 1 (which is often enough), particles in
	// a chain will never be able to affect their parents. Increasing will result in more realistic
	// behavior that comes with a performance cost.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = SolverSettings, meta = (ClampMin = "0"))
	int32 NumConstraintSubIterations = 1;

	// If true, then the read-back from the solver is done by rotating bones to match the directions
	// between particles. If there is no branching, then this will result in the final bones
	// matching the simulated particles (depending on the skeletal bone constraints being
	// fulfilled). However, when there is branching, there can be some deviation.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = SolverSettings)
	bool bSetBoneOrientations = true;

	// If true the bone positions (translation) will be updated based on the particles. This will
	// introduce stretching etc in the skeleton that is not there in the original animation, but it
	// should result in better matching of the simulation and the bone positions.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = SolverSettings)
	bool bSetBonePositions = false;

	// If any object in the simulation exceeds this distance (typically in cm) from the simulation
	// origin, we will reset the pose and velocity of the entire simulation. This is to detect
	// problems/explosions. Disabled when the value is zero.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = SolverSettings, meta = (ClampMin = "0.0", Units = "Centimeters"))
	float PositionThresholdForReset = 0.0f;

	// If any kinematic object in the simulation exceeds this speed (typically in cm/s), we will
	// reset the velocities of all objects in the simulation.This is to detect problems - for
	// example if the target animation has teleports etc. Disabled when the value is zero.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = SolverSettings, meta = (ClampMin = "0.0", Units = "CentimetersPerSecond"))
	float KinematicSpeedThresholdForReset = 10000.0f;
};

//======================================================================================================================
// These settings are used when the simulation is not done in world space. They allow the movement
// of the simulation space (e.g. the component) to be added to the local simulation in a controlled way.
USTRUCT(BlueprintType)
struct FRigDynamicsSimulationSpaceSettings
{
	GENERATED_BODY()

	// Overall multiplier on the effects of simulation space movement on the simulation
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float SpaceMovementAmount = 1.0f;

	// Multiplier on the components of vertical velocity and acceleration of the simulation space
	// that is passed to the simulation. Usually from 0.0 to 1.0 to reduce the effects of jumping
	// and crouching on the simulation, but it can be higher than 1.0 if you need to exaggerate this
	// motion for some reason.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings)
	float VelocityScaleZ = 1.0f;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (InlineEditConditionToggle))
	bool bClampLinearVelocity = false;

	// A clamp on the effective world-space velocity that is passed to the simulation. The default
	// value effectively means "unlimited". It is not usually required to change this but you would
	// reduce this to limit the effects of drag on the bodies in the simulation (if you have bodies
	// that have LinearDrag set to non-zero in the physics asset). Expected values in this case
	// would be somewhat less than the usual velocities of your object which is commonly a few
	// hundred for a character.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (ClampMin = "0.0", EditCondition = "bClampLinearVelocity", Units = "CentimetersPerSecond"))
	float MaxLinearVelocity = 10000.0f;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (InlineEditConditionToggle))
	bool bClampAngularVelocity = false;

	// A clamp on the effective world-space angular velocity that is passed to the simulation. Units
	// are deg/s, so a value of 360 is one full rotation per second. The default value effectively
	// means "unlimited". You would reduce this (and MaxAngularAcceleration) to limit how much
	// bodies "fly out" when the actor spins on the spot. This is especially useful if you have
	// characters than can rotate very quickly and you would probably want values around or less
	// than 720 in this case.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (ClampMin = "0.0", EditCondition = "bClampAngularVelocity", Units = "DegreesPerSecond"))
	float MaxAngularVelocity = 500000.0f;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (InlineEditConditionToggle))
	bool bClampLinearAcceleration = false;

	// A clamp on the effective world-space acceleration that is passed to the simulation. The
	// default value effectively means "unlimited". This property is used to stop the bodies of the
	// simulation flying out when suddenly changing linear speed. It is useful when you have
	// characters than can changes from stationary to running very quickly such as in an FPS. A
	// common value for a character might be in the few hundreds.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (ClampMin = "0.0", EditCondition = "bClampLinearAcceleration"))
	float MaxLinearAcceleration = 10000.0f;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (InlineEditConditionToggle))
	bool bClampAngularAcceleration = false;

	// A clamp on the effective world-space angular acceleration that is passed to the simulation.
	// Units are deg/s/s. The default value effectively means "unlimited". This has a similar
	// effect to MaxAngularVelocity, except that it is related to the flying out of bodies when
	// the rotation speed suddenly changes. A typical value for a character might be around 7200.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (ClampMin = "0.0", EditCondition = "bClampAngularAcceleration"))
	float MaxAngularAcceleration = 500000.0f;

	// If the linear acceleration is above this threshold, the movement is treated as a teleport.
	// The calculated accelerations and velocities will be set to zero, without resetting the
	// simulation state. A value of zero will disable this detection.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (ClampMin = "0.0"))
	float LinearAccelerationThresholdForTeleport = 100000.0f;

	// If the angular acceleration (deg/s/s) is above this threshold, the movement is treated as a
	// teleport. The calculated accelerations and velocities will be set to zero, without
	// resetting the simulation state. A value of zero will disable this detection.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (ClampMin = "0.0"))
	float AngularAccelerationThresholdForTeleport = 100000.0f;

	// If the linear position change is above this threshold, the movement is treated as a teleport.
	// The calculated accelerations and velocities will be set to zero, without resetting the
	// simulation state. A value of zero will disable this detection.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (ClampMin = "0.0", Units = "Centimeters"))
	float PositionChangeThresholdForTeleport = 100.0f;

	// If the angular change (degrees) is above this threshold, the movement is treated as a
	// teleport. The calculated accelerations and velocities will be set to zero, without resetting
	// the simulation state. A value of zero will disable this detection.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (ClampMin = "0.0", Units = "Degrees"))
	float OrientationChangeThresholdForTeleport = 30.0f;

	// How much of the simulation frame's linear velocity to pass onto the bodies (linear ether
	// drag). This relies on there being drag authored on the bodies. If set to zero, the only drag
	// will be from the body's local movement (in the simulation space).
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float LinearDragMultiplier = 1.0f;

	// How much of the simulation frame's angular velocity to pass onto the bodies (angular ether
	// drag). This relies on there being drag authored on the bodies. If set to zero, the only drag
	// will be from the body's local movement (in the simulation space).
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings, meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float AngularDragMultiplier = 1.0f;

	// Additional linear drag from movement of the simulation space, applied to every body in
	// addition to linear drag specified on them in the physics asset. When combined with
	// ExternalLinearVelocity, this can be used to add a temporary wind-blown effect without having
	// to tune linear drag on all the bodies in the physics asset. The result is that each body has
	// a force equal to -ExternalLinearDrag * ExternalLinearVelocity applied to it, in addition to
	// all other forces. The vector is in the component's space.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings)
	FVector ExternalLinearDrag = FVector::ZeroVector;

	// Additional velocity that is added to the component velocity so the simulation acts as if the
	// actor is moving at speed, even when stationary. The vector is in world space. This could be
	// used for wind effects etc. Typical values are similar to the velocity of the object or
	// effect, and usually around or less than 1000 for characters/wind.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings)
	FVector ExternalLinearVelocity = FVector::ZeroVector;

	// Additional angular velocity that is added to the component angular velocity. This can be used
	// to make the simulation act as if the actor is rotating even when it is not. E.g., to apply
	// physics to a character on a podium as the camera rotates around it, to emulate the podium
	// itself rotating. Vector is in world space. Units are deg/s.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings)
	FVector ExternalAngularVelocity = FVector::ZeroVector;

	// This will treat the external velocity like a wind field and add turbulence to it. Units are
	// the same as velocity, so this is the approximate magnitude of the turbulence. This will be
	// added after any clamps etc are applied to the external velocity.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Settings)
	FVector ExternalTurbulenceVelocity = FVector::ZeroVector;
};

//======================================================================================================================
// Selects which particle property to display numerically next to each particle in the debug draw.
UENUM()
enum class ERigDynamicsParticleValueDisplay : uint8
{
	None,
	Radius,
	Mass,
	GravityMultiplier,
	Strength,
	DampingRatio,
	ExtraDamping,
	TargetMode,
	AngleLimit,
	AngleLimitStrength,
};

//======================================================================================================================
USTRUCT(BlueprintType)
struct FRigDynamicsVisualizationSettings
{
	GENERATED_BODY()

	// Enable visualization. There is a significant runtime cost to enabling visualization, so make
	// sure you disable it when it's not needed, and when you are profiling. Note that this can be
	// overridden using CVar ControlRig.Dynamics.VisualizationOverride
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Visualization)
	bool bEnableVisualization = false;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Visualization, meta = (ClampMin = "0.0"))
	float LineThickness = 1.0f;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Visualization, meta = (ClampMin = "6"))
	int32 ShapeDetail = 16;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Visualization)
	bool bShowParticles = true;

	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Visualization)
	bool bShowColliders = true;

	// Show the auto-generated skeletal distance constraints between each particle and its parent.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Visualization)
	bool bShowSkeletalConstraints = false;

	// Show user-defined hard distance constraints.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Visualization)
	bool bShowHardConstraints = false;

	// Show user-defined soft distance constraints.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Visualization)
	bool bShowSoftConstraints = false;

	// Show the per-particle angle-limit cones. Cone apex is at the parent particle, axis along the
	// target direction, length = current bone length. White when the simulated direction is within
	// the limit, red when it has swung outside.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Visualization)
	bool bShowAngleLimits = false;

	// When not None, the selected particle property is drawn as text next to each particle.
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = Visualization)
	ERigDynamicsParticleValueDisplay ParticleValueDisplay = ERigDynamicsParticleValueDisplay::None;
};

//======================================================================================================================
UE_API FArchive& operator <<(FArchive& Ar, FRigDynamicsVisualizationSettings& Data);
UE_API FArchive& operator <<(FArchive& Ar, FRigDynamicsSimulationSpaceSettings& Data);
UE_API FArchive& operator <<(FArchive& Ar, FRigDynamicsSolverSettings& Data);
UE_API FArchive& operator <<(FArchive& Ar, FRigDynamicsColliderCollection& Data);
UE_API FArchive& operator <<(FArchive& Ar, FRigDynamicsColliderPlane& Data);
UE_API FArchive& operator <<(FArchive& Ar, FRigDynamicsColliderCapsule& Data);
UE_API FArchive& operator <<(FArchive& Ar, FRigDynamicsColliderBox& Data);

#undef UE_API
