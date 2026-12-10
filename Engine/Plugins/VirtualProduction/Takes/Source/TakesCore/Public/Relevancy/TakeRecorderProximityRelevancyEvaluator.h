// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "CoreTypes.h"
#include "Engine/EngineTypes.h"
#include "EngineDefines.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Optional.h"
#include "Relevancy/TakeRecorderRelevancyEvaluator.h"
#include "Relevancy/TakeRecorderRelevancyEvaluatorState.h"
#include "Templates/SubclassOf.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPtr.h"

#include "TakeRecorderProximityRelevancyEvaluator.generated.h"

#define UE_API TAKESCORE_API

class AActor;
class UObject;
class USceneComponent;
class UWorld;
struct FTakeRecorderRelevancyBatch;
struct FTakeRecorderRelevancyContext;

/** What a proximity evaluator measures distance from. */
UENUM(BlueprintType, meta = (DevelopmentStatus = "Experimental"))
enum class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") ETakeRecorderProximityType : uint8
{
	/** The rule set actor the evaluator belongs to. Means nothing in a source's own rule set, where the world origin is used. */
	Self,

	/** A fixed world transform. */
	Transform,

	/** The root component of a chosen actor. */
	Actor,

	/** A chosen scene component. */
	Component,

	/** The root component of the pawn possessed by the first local player controller, re-resolved every update. */
	LocalPlayerPawn
};

/** How a proximity evaluator measures the distance from the reference point to an object. */
UENUM(BlueprintType, meta = (DevelopmentStatus = "Experimental"))
enum class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") ETakeRecorderProximityMeasure : uint8
{
	/** Distance to the object's transform location. */
	TransformToTransform,

	/** Distance to the nearest point of the axis-aligned bounding box of the object's colliding components. Zero if the reference is inside it. Objects with no collision bounds fall back to their transform location. */
	ClosestAABBCollision
};

/** The point a proximity evaluator measures distance from. */
USTRUCT(BlueprintType, meta = (DevelopmentStatus = "Experimental"))
struct UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FTakeRecorderProximityReference
{
	GENERATED_BODY()

	/** What to measure distance from. */
	UPROPERTY(EditAnywhere, Category = "Target", meta = (DisplayName = "Reference Type"))
	ETakeRecorderProximityType Type = ETakeRecorderProximityType::Self;

	/** Reference transform, used when Type is Transform. */
	UPROPERTY(EditAnywhere, Category = "Target", meta = (EditCondition = "Type == ETakeRecorderProximityType::Transform", EditConditionHides, DisplayName = "Reference Transform"))
	FTransform Transform;

	/** Reference actor, used when Type is Actor. */
	UPROPERTY(EditAnywhere, Category = "Target", meta = (EditCondition = "Type == ETakeRecorderProximityType::Actor", EditConditionHides, DisplayName = "Reference Actor"))
	TSoftObjectPtr<AActor> Actor;

	/**
	 * Reference component, used when Type is Component. Its Referenced Actor must be set, and its Component Name picks a scene
	 * component on that actor, or the actor's root component if None. A soft component reference is used, as a soft pointer to a
	 * component type is flagged as an instanced reference, which evaluator settings cannot hold.
	 */
	UPROPERTY(EditAnywhere, Category = "Target", meta = (EditCondition = "Type == ETakeRecorderProximityType::Component", EditConditionHides, DisplayName = "Reference Component", UseComponentPicker, AllowAnyActor, AllowedClasses = "/Script/Engine.SceneComponent"))
	FSoftComponentReference Component;

	/**
	 * Optional bone or socket to measure from, on the owning actor's root for Self, the actor's root for Actor, the chosen
	 * component for Component and the pawn's root for LocalPlayerPawn. None measures from the component origin. Not used for Transform.
	 */
	UPROPERTY(EditAnywhere, Category = "Target", meta = (EditCondition = "Type != ETakeRecorderProximityType::Transform", EditConditionHides))
	FName BoneSocketName = NAME_None;

	/**
	 * @return The authored reference component: the actor's root for Actor, the named component on the referenced actor (or its root
	 *         if no name is set) for Component, null otherwise or if unset.
	 */
	UE_API const USceneComponent* GetAuthoredComponent() const;
};

/** Accepts objects within Proximity of a reference point, measured according to Measure. Only judges actors and scene components. */
UCLASS(MinimalAPI, Experimental)
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") UTakeRecorderProximityRelevancyEvaluator : public UTakeRecorderRelevancyEvaluator
{
	GENERATED_BODY()

public:
	//~ Begin UTakeRecorderRelevancyEvaluator
	UE_API virtual TUniquePtr<FTakeRecorderRelevancyEvaluatorState> CreateState(UWorld& InWorld) const override final;
	UE_API virtual void Evaluate(const FTakeRecorderRelevancyBatch& InBatch, TBitArray<>& InOutRelevant) const override;
	UE_API virtual bool IsRelevant_Implementation(const FTakeRecorderRelevancyContext& InContext) const override;
#if UE_ENABLE_DEBUG_DRAWING
	UE_API virtual void DrawDebug(UWorld& InWorld) const override;
#endif // UE_ENABLE_DEBUG_DRAWING
	//~ End UTakeRecorderRelevancyEvaluator

	/** How the distance from the reference point to an object is measured. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Proximity")
	ETakeRecorderProximityMeasure Measure = ETakeRecorderProximityMeasure::ClosestAABBCollision;

	/** Maximum distance from the reference point at which an object is relevant. Negative values are treated as zero. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Proximity", meta = (ClampMin = "0.0", Units = "cm"))
	double Proximity = 500.0;

	/**
	 * Additional distance beyond Proximity that an object which was relevant on the previous update may move and remain
	 * relevant. Stops objects near the boundary from switching relevancy every update. Not applied by IsRelevant, which has
	 * no previous result. Negative values are treated as zero.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Proximity", meta = (ClampMin = "0.0", Units = "cm"))
	double ExitMargin = 25.0;

	/** The point distance is measured from. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Proximity", meta = (ShowOnlyInnerProperties))
	FTakeRecorderProximityReference Reference;

protected:
	//~ Begin UTakeRecorderRelevancyEvaluator
	UE_API virtual TArray<TSubclassOf<UObject>> GetCandidateClasses_Implementation() const override;

	/** Runs early, as it usually rejects many candidates and leaves fewer for the evaluators after it. */
	virtual int32 GetPriority_Implementation() const override
	{
		return 100;
	}

	UE_API virtual bool UsesOwningActor_Implementation() const override;
	//~ End UTakeRecorderRelevancyEvaluator

private:
	/** Data kept for one rule set of one monitor. */
	struct FProximityState;

	/**
	 * Resolves the reference point.
	 *
	 * @param InWorld	World the reference is resolved in. Used to find the local player controller for LocalPlayerPawn, and to
	 *					map an Actor or Component reference to this world when InState is null. If both are null, the authored
	 *					reference is used as is.
	 * @param InState	State of the monitor asking. If set, the Actor or Component reference it holds is used, which Evaluate
	 *					resolves again whenever it is no longer valid.
	 * @return The reference location, or unset if the reference cannot be resolved.
	 */
	TOptional<FVector> ResolveReferenceLocation(const UWorld* InWorld, const FProximityState* InState) const;

	/**
	 * @return The location of BoneSocketName on the root component of the rule set actor this evaluator belongs to. The world
	 *         origin if it belongs to no actor, or unset if that actor has no root component.
	 */
	TOptional<FVector> GetOwningActorLocation() const;

	/** @return Proximity clamped to zero, as Blueprint writes bypass ClampMin. */
	double GetEnterDistance() const;

	/** @return The distance at which a previously relevant object stops being relevant: GetEnterDistance plus ExitMargin clamped to zero. */
	double GetExitDistance() const;
};

#undef UE_API
