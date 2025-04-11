// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassEntityHandle.h"
#include "MassEntityTypes.h"
#include "MassCommonTypes.h"
#include "MassLookAtTypes.h"
#include "ZoneGraphTypes.h"
#include "Containers/StaticArray.h"
#include "MassLookAtFragments.generated.h"

/** Primary look at mode, gazing can be applied on top. */
UENUM()
enum class EMassLookAtMode : uint8
{
	/** Look forward */
	LookForward,
	/** Look along the current path */
	LookAlongPath,
	/** Track specified entity */
	LookAtEntity,
};

/** Different gaze modes applied on top of the look at mode. */
UENUM()
enum class EMassLookAtGazeMode : uint8
{
	/** No gazing */
	None,
	/** Look constantly in gaze direction until next gaze target is picked. */
	Constant,
	/** Quick look at gaze target, ease in back to main look direction. */
	Glance,
};

/**
 * Struct that holds all parameters of the current entity look at 
 */
USTRUCT()
struct MASSAIBEHAVIOR_API FMassLookAtFragment : public FMassFragment
{
	GENERATED_BODY()

	FMassLookAtFragment()
		: bRandomGazeEntities(false)
	{
	}

	/** Resets gaze related properties in the fragment to their default values */
	void ResetGaze()
	{
		GazeTargetLocation = FVector::ZeroVector;
		GazeDirection = FVector::ForwardVector;
		GazeTrackedEntity.Reset();
		GazeStartTime = 0.0f;
		GazeDuration = 0.0f;
		RandomGazeMode = EMassLookAtGazeMode::None;
		RandomGazeYawVariation = 0;
		RandomGazePitchVariation = 0;
		bRandomGazeEntities = false;
	}

	/** Resets all properties in the fragment to their default values */
	void ResetAll()
	{
		ResetGaze();

		MainTargetLocation = FVector::ZeroVector;
		Direction = FVector::ForwardVector;
		TrackedEntity.Reset();
		LastSeenActionID = 0;
		LookAtMode = EMassLookAtMode::LookForward;
	}

	/** Current look at main target location. */
	UPROPERTY(Transient)
	FVector MainTargetLocation = FVector::ZeroVector;

	/** Current gaze target location. */
	UPROPERTY(Transient)
	FVector GazeTargetLocation = FVector::ZeroVector;

	/** Current look at direction (with gaze applied). */
	UPROPERTY(Transient)
	FVector Direction = FVector::ForwardVector;

	/** Current gaze direction, applied on top of look at direction based on gaze mode. */
	UPROPERTY(Transient)
	FVector GazeDirection = FVector::ForwardVector;

	/** Specific entity that is being tracked as primary look at. */
	UPROPERTY(Transient)
	FMassEntityHandle TrackedEntity;

	/** Entity that is tracked as part of gazing. */
	UPROPERTY(Transient)
	FMassEntityHandle GazeTrackedEntity;

	/** Start time of the current gaze. */
	UPROPERTY(Transient)
	double GazeStartTime = 0.;

	/** Duration of the current gaze. */
	UPROPERTY(Transient)
	float GazeDuration = 0.0f;

	/** Last seen action ID, used to check when look at trajectory needs to be updated. */
	UPROPERTY(Transient)
	uint16 LastSeenActionID = 0;

	/** Primary look at mode. */
	UPROPERTY(Transient)
	EMassLookAtMode LookAtMode = EMassLookAtMode::LookForward;

	/** Primary look at interpolation speed (not used by the LookAt processor but can be forwarded to the animation system). */
	UPROPERTY(Transient)
	EMassLookAtInterpolationSpeed InterpolationSpeed = EMassLookAtInterpolationSpeed::Regular;

	/**
	 * Primary look at custom interpolation speed used when 'InterpolationSpeed = EMassLookAtInterpolationSpeed::Custom'
	 * (not used by the LookAt processor but can be forwarded to the animation system).
	 */
	UPROPERTY(Transient)
	float CustomInterpolationSpeed = UE::Mass::LookAt::DefaultCustomInterpolationSpeed;

	/** Gaze look at mode. */
	UPROPERTY(Transient)
	EMassLookAtGazeMode RandomGazeMode = EMassLookAtGazeMode::None;

	/** Random gaze angle yaw variation (in degrees). */
	UPROPERTY(Transient)
	uint8 RandomGazeYawVariation = 0;

	/** Random gaze angle pitch variation (in degrees). */
	UPROPERTY(Transient)
	uint8 RandomGazePitchVariation = 0;

	/** Tru if random gaze can also pick interesting entities to look at. */
	UPROPERTY(Transient)
	uint8 bRandomGazeEntities : 1;
};

/**
 * Special tag to mark an entity that could be tracked by the LookAt
 */
USTRUCT()
struct UE_DEPRECATED(5.6, "Use FMassLookAtTargetFragment instead") MASSAIBEHAVIOR_API FMassLookAtTargetTag : public FMassTag
{
	GENERATED_BODY()
};

/**
 * Struct that holds all parameters of a look at request
 */
USTRUCT()
struct MASSAIBEHAVIOR_API FMassLookAtRequestFragment : public FMassFragment
{
	GENERATED_BODY()

	FMassLookAtRequestFragment() = default;
	FMassLookAtRequestFragment(const FMassEntityHandle ViewerEntity, const FMassLookAtPriority Priority, const EMassLookAtMode Mode)
		: ViewerEntity(ViewerEntity)
		, Priority(Priority)
		, LookAtMode(Mode)
	{
	}

	FMassLookAtRequestFragment(
		const FMassEntityHandle ViewerEntity
		, const FMassLookAtPriority Priority
		, const EMassLookAtMode Mode
		, const FMassEntityHandle Target
		, const EMassLookAtInterpolationSpeed InterpolationSpeed
		, const float CustomInterpolationSpeed)
		: FMassLookAtRequestFragment(ViewerEntity, Priority, Mode)
	{
		TargetEntity = Target;
		this->InterpolationSpeed = InterpolationSpeed;
		this->CustomInterpolationSpeed = CustomInterpolationSpeed;
	}

	UPROPERTY(Transient)
	FMassEntityHandle ViewerEntity;

	UPROPERTY(Transient)
	FMassEntityHandle TargetEntity;

	UPROPERTY(Transient)
	FMassLookAtPriority Priority{static_cast<uint8>(EMassLookAtPriorities::LowestPriority)};

	UPROPERTY(Transient)
	EMassLookAtMode LookAtMode = EMassLookAtMode::LookForward;

	UPROPERTY(Transient)
	EMassLookAtInterpolationSpeed InterpolationSpeed = EMassLookAtInterpolationSpeed::Regular;

	UPROPERTY(Transient)
	float CustomInterpolationSpeed = UE::Mass::LookAt::DefaultCustomInterpolationSpeed;

	friend FString LexToString(const FMassLookAtRequestFragment& Fragment)
	{
		if (Fragment.LookAtMode == EMassLookAtMode::LookAtEntity)
		{
			return FString::Printf(TEXT("Priority = %d Mode = %s Target = [%s]")
			, Fragment.Priority.Get()
			, *UEnum::GetValueAsString(Fragment.LookAtMode)
			, *LexToString(Fragment.TargetEntity));
		}

		return FString::Printf(TEXT("Priority=%d Mode=%s")
			, Fragment.Priority.Get()
			, *UEnum::GetValueAsString(Fragment.LookAtMode));
	}
};

/**
 * Fragment to mark an entity that could be tracked by the LookAt processor
 * and providing information that could be used to get more accurate locations.
 */
USTRUCT()
struct MASSAIBEHAVIOR_API FMassLookAtTargetFragment : public FMassFragment
{
	GENERATED_BODY()

	/** Offset in local space to add to the target transform to get the final location */
	UPROPERTY(Transient)
	FVector Offset = FVector::ZeroVector;

	/** When a viewer is searching for a random target this priority will influence the selected target */
	UPROPERTY(Transient)
	FMassLookAtPriority Priority{static_cast<uint8>(EMassLookAtPriorities::LowestPriority)};

	UE::Mass::LookAt::FTargetHashGrid2D::FCellLocation CellLocation;
};

/** Tag to tell if the entity is in the LookAt target grid */
USTRUCT()
struct MASSAIBEHAVIOR_API FMassInLookAtTargetGridTag : public FMassTag
{
	GENERATED_BODY()
};

USTRUCT()
struct MASSAIBEHAVIOR_API FMassLookAtTrajectoryPoint
{
	GENERATED_BODY()

	void Set(const FVector InPosition, const FVector2D InTangent, const float InDistanceAlongLane)
	{
		Position = InPosition;
		Tangent.Set(InTangent);
		DistanceAlongLane.Set(InDistanceAlongLane);
	}
	
	/** Position of the path. */
	FVector Position = FVector::ZeroVector;
	
	/** Tangent direction of the path. */
	FMassSnorm8Vector2D Tangent;
	
	/** Position of the point along the original path. (Could potentially be uint16 at 10cm accuracy) */
	FMassInt16Real10 DistanceAlongLane = FMassInt16Real10(0.0f);
};

USTRUCT()
struct MASSAIBEHAVIOR_API FMassLookAtTrajectoryFragment : public FMassFragment
{
	GENERATED_BODY()

	FMassLookAtTrajectoryFragment() = default;
	
	static constexpr uint8 MaxPoints = 3;

	void Reset()
	{
		NumPoints = 0;
	}

	bool AddPoint(const FVector Position, const FVector2D Tangent, const float DistanceAlongLane)
	{
		if (NumPoints < MaxPoints)
		{
			FMassLookAtTrajectoryPoint& Point = Points[NumPoints++];
			Point.Set(Position, Tangent, DistanceAlongLane);
			return true;
		}
		return false;
	}

	FVector GetPointAtDistanceExtrapolated(const float DistanceAlongPath) const;
	
	/** Path points */
	TStaticArray<FMassLookAtTrajectoryPoint, MaxPoints> Points;

	/** Lane handle the trajectory was build for. */
	FZoneGraphLaneHandle LaneHandle;

	/** Number of points on path. */
	uint8 NumPoints = 0;

	bool bMoveReverse = false;
};
