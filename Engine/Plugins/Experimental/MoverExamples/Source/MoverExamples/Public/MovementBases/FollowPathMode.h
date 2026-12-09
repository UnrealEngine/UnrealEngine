// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "MovementMode.h"
#include "Components/InterpToMovementComponent.h"
#include "MoverTypes.h"
#include "FollowPathMode.generated.h"


/**
 * Controls how rotation is handled during pathing
 */
UENUM(BlueprintType)
enum class EFollowPathRotationType : uint8
{
	/** Maintain original actor orientation */
	Fixed,
	/** Orient moving actor by intepolating between path tangents */
	AlignWithPathTangents,
	/** Orient moving actor to the path */
	AlignWithPath,

};


/**
 * Space in which a spin axis is applied
 */
UENUM(BlueprintType)
enum class EFollowPathSpinSpace : uint8
{
	/** Spin around the actor's own axis (as oriented by the path rotation) */
	Local,
	/** Spin around the world axis */
	World,
};


/**
 * Continuous rotation around a single axis
 */
USTRUCT(BlueprintType)
struct MOVEREXAMPLES_API FFollowPathSpinAxis
{
	GENERATED_BODY()

	/** Rotation speed around this axis, in degrees per second. Negative values spin the other way. 0 disables the axis. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Spin)
	float DegreesPerSecond = 0.f;

	/** Whether this axis is the actor's local axis or the world axis */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Spin)
	EFollowPathSpinSpace Space = EFollowPathSpinSpace::Local;
};


/**
 * FollowPathMode: This mode performs simple movement of the associated actor, attempting to interpolate
 * through a series of locations. There are variety of settings that affect behavior, such as speed and looping.
 */
UCLASS(Blueprintable, BlueprintType)
class MOVEREXAMPLES_API UFollowPathMode : public UBaseMovementMode
{
	GENERATED_UCLASS_BODY()


public:
	virtual void GenerateMove_Implementation(const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, FProposedMove& OutProposedMove) const override;
	virtual void SimulationTick_Implementation(const FSimulationTickParams& Params, FMoverTickEndData& OutputState) override;

	virtual void Activate(const FMoverEventContext& Context, FName PrevModeName, const FMoverSimContext& SimContext, const FMoverTickStartData& StartState, FMoverSyncState* OutSyncState, FMoverAuxStateContext* OutAuxState) override;
	
	// List of ordered path locations to visit
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Pathing)
	TArray<FInterpControlPoint> ControlPoints;

	// Method of path-following
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Pathing)
	EInterpToBehaviourType BehaviourType;

	// Method of rotating the actor during path-following
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Pathing)
	EFollowPathRotationType RotationType;

	// Time (in seconds) required to move from the first point to the last (or vice versa)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Pathing, meta = (UIMin = 0.1f, ClampMin = 0.1f, ForceUnits=s))
	float Duration = 5.0f;

	/**
	 * Continuous spin around the X axis (roll). 
	 * World space spins are applied on top of the path orientation, local space spins underneath it.
	 * Axes of the same space are applied in X, Y, Z order.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Spin, meta = (DisplayName = "Spin X (Roll)"))
	FFollowPathSpinAxis SpinX;

	/** Continuous spin around the Y axis (pitch) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Spin, meta = (DisplayName = "Spin Y (Pitch)"))
	FFollowPathSpinAxis SpinY;

	/** Continuous spin around the Z axis (yaw) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Spin, meta = (DisplayName = "Spin Z (Yaw)"))
	FFollowPathSpinAxis SpinZ;

	/** Pivot of the spin, as an offset in the local space of the actor. (0,0,0) spins around the actor's origin. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Spin, meta = (MakeEditWidget = true))
	FVector SpinPivotOffset = FVector::ZeroVector;

	/** Draws the spin pivot in the world while the mode is running (development builds only) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Spin)
	bool bDrawDebugPivot = false;

protected:


	// Update the control points. Adjusts the positions of there are any actor control points as well as updating the spline type
	virtual void UpdateControlPoints(bool InForceUpdate);

	// Based on current path pct + direction + time step, find the next path pct, possibly stopping or changing direction mid-step
	float CalculateNewPathPct(float InPathPct, float InDirectionMod, float InDeltaSecs, bool& OutStopped, float& OutTimeRemainder, float& OutNewDirectionMod) const;

	// Converts a control point into a world space position. Relative points are offsets in the
	// local space of the actor at the time pathing began (BaseLocation + BaseRotation), absolute points are used as-is.
	FVector ResolveControlPointPosition(const FInterpControlPoint& Point, const FVector& BaseLocation, const FQuat& BaseRotation) const;

	// Find the world space location on the path at a certain pct (this is where the actor origin sits when there is no spin)
	FVector ComputePathLocation(const FVector& BaseLocation, const FQuat& BaseRotation, const float TargetPathPos) const;

	// Orientation of the actor along the path, before any spin is applied
	FQuat ComputeMoveOrientation(const float TargetPathPos, const FVector& BaseLocation, const FQuat& BaseRotation) const;

	// Converts accumulated spin angles (degrees, per axis) into a world space spin and a local space spin
	void ComputeSpinQuats(const FVector& SpinAnglesDegrees, FQuat& OutWorldSpin, FQuat& OutLocalSpin) const;

	FVector ComputeInterpolatedTangentFromPathPct(const float PathPct) const;
	
	FVector ComputeTangentFromPathPct(const float PathPct, const FVector& BaseLocation, const FQuat& BaseRotation) const;

#if WITH_EDITOR
	//~ Begin UObject Interface.
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~ End UObject Interface.
#endif // WITH_EDITOR


private:

	float TotalDistance;	// Cached distance summed between all control points
	float TimeMultiplier;	// Converts seconds to path position percent

	TArray<FVector> ControlPointPathTangents;

};


// Data block containing path-following state info
USTRUCT()
struct FFollowPathState : public FMoverDataStructBase
{
	GENERATED_USTRUCT_BODY()

	FVector BaseLocation;			// Starting point of this pathing, used for relative pathing
	FQuat BaseRotation;				// Starting orientation of this pathing, used for relative pathing (relative control points are in this local space)
	float CurrentPathPos;			// [0.0, 1.0] to indicate a position on the path, as a percent from start to finish. 
	float CurrentDirectionMod;		// typically 1 or -1 to indicate direction we're traveling on the path
	FVector SpinAngles;				// Accumulated spin around the X, Y, Z axes, in degrees



	FFollowPathState()
		: BaseLocation(FVector::ZeroVector)
		, BaseRotation(FQuat::Identity)
		, CurrentPathPos(-1.0f)
		, CurrentDirectionMod(1.0f)
		, SpinAngles(FVector::ZeroVector)
	{
	}

	bool HasValidPathState() const { return (CurrentPathPos >= 0.0f); }

	virtual FMoverDataStructBase* Clone() const override;


	virtual bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess) override
	{
		Super::NetSerialize(Ar, Map, bOutSuccess);

		Ar << BaseLocation;
		Ar << BaseRotation;
		Ar << CurrentPathPos;
		Ar << CurrentDirectionMod;
		Ar << SpinAngles;

		bOutSuccess = true;
		return true;
	}

	virtual UScriptStruct* GetScriptStruct() const override { return StaticStruct(); }

	virtual void ToString(FAnsiStringBuilderBase& Out) const override
	{
		Super::ToString(Out);

		Out.Appendf("BaseLocation: %s\n", *BaseLocation.ToCompactString());
		Out.Appendf("BaseRotation: %s\n", *BaseRotation.Rotator().ToCompactString());
		Out.Appendf("CurrentPathPos: %.2f\n", CurrentPathPos);
		Out.Appendf("CurrentDirectionMod: %.1f\n", CurrentDirectionMod);
		Out.Appendf("SpinAngles: %s\n", *SpinAngles.ToCompactString());
	}

	virtual bool ShouldReconcile(const FMoverDataStructBase& AuthorityState) const override
	{
		const FFollowPathState* AuthoritySyncState = static_cast<const FFollowPathState*>(&AuthorityState);

		return !FVector::PointsAreSame(BaseLocation, AuthoritySyncState->BaseLocation) || 
			   !BaseRotation.Equals(AuthoritySyncState->BaseRotation) ||
			   !FMath::IsNearlyEqual(CurrentPathPos, AuthoritySyncState->CurrentPathPos) ||
			   !FMath::IsNearlyEqual(CurrentDirectionMod, AuthoritySyncState->CurrentDirectionMod) ||
			   !GetSpinAngleDelta(SpinAngles, AuthoritySyncState->SpinAngles).Equals(FVector::ZeroVector, 0.01);
	}

	virtual void Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct) override
	{
		const FFollowPathState* FromState = static_cast<const FFollowPathState*>(&From);
		const FFollowPathState* ToState = static_cast<const FFollowPathState*>(&To);

		BaseLocation = ToState->BaseLocation;
		BaseRotation = ToState->BaseRotation;
		CurrentPathPos = FMath::Lerp(FromState->CurrentPathPos, ToState->CurrentPathPos, Pct);
		CurrentDirectionMod = ToState->CurrentDirectionMod;
		// Spin angles wrap at 360, so interpolate along the shortest delta rather than the long way around.
		SpinAngles = FromState->SpinAngles + GetSpinAngleDelta(FromState->SpinAngles, ToState->SpinAngles) * Pct;
	}

private:
	// Shortest per-axis angle from From to To, so angles on either side of the wrap compare as close.
	static FVector GetSpinAngleDelta(const FVector& From, const FVector& To)
	{
		return FVector(
			FMath::FindDeltaAngleDegrees(From.X, To.X),
			FMath::FindDeltaAngleDegrees(From.Y, To.Y),
			FMath::FindDeltaAngleDegrees(From.Z, To.Z));
	}
};

template<>
struct TStructOpsTypeTraits<FFollowPathState> : public TStructOpsTypeTraitsBase2<FFollowPathState>
{
	enum
	{
		WithCopy = true		// Necessary so that non-uproperty members get copied
	};
};
