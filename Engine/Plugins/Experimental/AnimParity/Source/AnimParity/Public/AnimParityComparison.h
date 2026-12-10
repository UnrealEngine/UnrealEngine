// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/SubclassOf.h"

class AActor;
class UAnimInstance;
class UAnimParityComponent;
class UUAFSystem;

namespace UE::AnimParity
{

/** Which system an adapter runs. */
enum class ESystemKind : uint8
{
	/** Measures whatever already animates the mesh. Baseline only. */
	Detect,

	/** Runs AnimClass. */
	AnimBlueprint,

	/** Takes over the actor's UAF components that animate the mesh. */
	UAFOwnerComponents,

	/** Runs UAFSystem on a UAF component the adapter creates. */
	UAFSystem,
};

/** One side of a comparison started from code, the console or the editor. */
struct FSystemChoice
{
	ESystemKind Kind = ESystemKind::Detect;
	TSubclassOf<UAnimInstance> AnimClass;
	UUAFSystem* UAFSystem = nullptr;
};

/** A comparison to start on an actor that is already playing. */
struct FComparisonRequest
{
	/** Runs on the hidden shadow mesh. Takes any kind but Detect. */
	FSystemChoice Candidate;

	/** Runs on the visible mesh: the character mesh, or the actor's first skeletal mesh. */
	FSystemChoice Baseline;
};

/** The actor's AnimParity component while it is comparing or about to start. A component whose setup failed is ignored. */
ANIMPARITY_API UAnimParityComponent* FindComparison(const AActor& InActor);

/**
 * Adds a transient AnimParity component and starts it, replacing one whose setup failed.
 * Null if FindComparison already finds one or the Candidate is missing.
 */
ANIMPARITY_API UAnimParityComponent* StartComparison(AActor& InActor, const FComparisonRequest& InRequest);

/** Ends the actor's comparison and restores its mesh. @return false if the actor had no AnimParity component. */
ANIMPARITY_API bool StopComparison(AActor& InActor);

} // namespace UE::AnimParity
