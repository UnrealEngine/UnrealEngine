// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AI/Navigation/NavigationTypes.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "NavCorridorTestingLibrary.generated.h"

#define UE_API NAVCORRIDOR_API

class UNavCorridorTestingComponent;

/** One portal of a corridor: Left and Right bound the free space across the corridor, Location is the path point on that span. */
USTRUCT(meta = (PythonType))
struct FNavCorridorTestingPortal
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FVector Left = FVector::ZeroVector;

	UPROPERTY(meta = (PythonReadOnly))
	FVector Right = FVector::ZeroVector;

	UPROPERTY(meta = (PythonReadOnly))
	FVector Location = FVector::ZeroVector;

	/** True when the portal is at a corner of the path (drawn red). */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsPathCorner = false;
};

/**
 * The path and corridor a NavCorridorTestingComponent draws in the viewport, as data; the area flags drawn beside each path point are not included.
 * A location the component does not draw is FNavigationSystem::InvalidLocation, the largest double in every component.
 */
USTRUCT(meta = (PythonType))
struct FNavCorridorTestingResult
{
	GENERATED_BODY()

	/** Points of the path to the goal actor; empty when the component holds no path (no navigation data, or Find Corridor To Goal off). */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FVector> PathPoints;

	UPROPERTY(meta = (PythonReadOnly))
	bool bPathIsPartial = false;

	/** Portals of the corridor along the path; empty when no corridor was built. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FNavCorridorTestingPortal> Portals;

	/** With Follow Path On Goal Corridor: the location on the goal actor's corridor nearest to this component. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector NearestPathLocation = FNavigationSystem::InvalidLocation;

	/** With Follow Path On Goal Corridor: NearestPathLocation advanced along the goal's corridor by Follow Look Ahead Distance. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector LookAheadLocation = FNavigationSystem::InvalidLocation;

	/** LookAheadLocation constrained to what is visible from this component inside the goal's corridor; invalid whenever LookAheadLocation is. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector ClampedLookAheadLocation = FNavigationSystem::InvalidLocation;
};

/** Script access to the NavCorridor testing tools. */
UCLASS(MinimalAPI)
class UNavCorridorTestingLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Returns the corridor result Component last computed, as its debug drawing shows it.
	 * Reading computes nothing, and moving Component's own actor from script does not trigger a recompute, so the result can be stale.
	 * Raises for a None or invalid Component.
	 */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "Navigation|Corridor")
	static UE_API FNavCorridorTestingResult GetCorridorTestingResult(const UNavCorridorTestingComponent* Component);
};

#undef UE_API
