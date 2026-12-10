// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Relevancy/TakeRecorderProximityRelevancyEvaluator.h"

#include "Components/ActorComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Containers/BitArray.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineDefines.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Logging/LogMacros.h"
#include "Math/Box.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Relevancy/TakeRecorderRelevancyBatch.h"
#include "Relevancy/TakeRecorderRelevancyContext.h"
#include "Relevancy/TakeRecorderRelevancyEvaluatorState.h"
#include "TakesCoreLog.h"
#include "Templates/Casts.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

#if UE_ENABLE_DEBUG_DRAWING
#include "DrawDebugHelpers.h"
#endif // UE_ENABLE_DEBUG_DRAWING

#if WITH_EDITOR
#include "UObject/Package.h"
#endif // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(TakeRecorderProximityRelevancyEvaluator)

struct UTakeRecorderProximityRelevancyEvaluator::FProximityState final : FTakeRecorderRelevancyEvaluatorState
{
	/**
	 * Path of the reference actor in the monitor's world, fixed up for play-in-editor once when the state is created, so
	 * resolving it again only has to look it up. Only used for Actor and Component.
	 */
	FSoftObjectPath ReferenceActorPath;

	/**
	 * Reference component for the monitor's world, mapped to its play-in-editor counterpart when recording in PIE. Only used
	 * for Actor and Component, and resolved again from ReferenceActorPath by Evaluate whenever it is no longer valid.
	 */
	TWeakObjectPtr<const USceneComponent> ResolvedReferenceComponent;

	/** Set once a resolution failure has been logged, so the warning is not repeated every frame. Cleared once the reference resolves. */
	bool bLoggedUnresolvedReference = false;
};

namespace UE::TakeRecorderProximityRelevancyEvaluator::Private
{

static const FColor DebugProximityColor = FColor::Green;

static const FColor DebugExitColor = FColor::Orange;

/**
 * Resolves the world-space location of a scene component, or of one of its bones or sockets.
 *
 * @param InComponent         Component to query.
 * @param InBoneSocketName    Bone or socket to query. None queries the component origin.
 * @return                    World location, or an unset optional if the component is not valid.
 */
static TOptional<FVector> GetWorldLocation(const USceneComponent* InComponent, FName InBoneSocketName)
{
	if (::IsValid(InComponent))
	{
		if (InBoneSocketName.IsNone())
		{
			return InComponent->GetComponentLocation();
		}
		else
		{
			return InComponent->GetSocketLocation(InBoneSocketName);
		}
	}

	return {};
}

/**
 * Resolves the world-space location of an object that may be an actor or a scene component.
 *
 * @param InObject    Object to query. Anything without a transform yields an unset result.
 * @return            World location, or an unset optional if the object carries no transform.
 */
static TOptional<FVector> GetWorldLocation(const UObject* InObject)
{
	const USceneComponent* TargetComponent = nullptr;
	if (const AActor* Actor = Cast<AActor>(InObject))
	{
		// GetActorLocation() silently returns ZeroVector on a root-less actor, which is indistinguishable from the origin.
		TargetComponent = Actor->GetRootComponent();
	}
	else if (const USceneComponent* SceneComponent = Cast<USceneComponent>(InObject))
	{
		TargetComponent = SceneComponent;
	}

	return GetWorldLocation(TargetComponent, NAME_None);
}

/**
 * Measures the squared distance from a point to an object.
 *
 * @param InReferenceLocation    World location to measure from.
 * @param InTarget               Actor or scene component to measure to.
 * @param InMeasure              Whether to measure to the transform or to the collision bounds.
 * @return                       Squared distance, or an unset optional if the object carries no transform.
 */
static TOptional<double> GetDistanceSquared(const FVector& InReferenceLocation, const UObject* InTarget, ETakeRecorderProximityMeasure InMeasure)
{
	if (InMeasure == ETakeRecorderProximityMeasure::ClosestAABBCollision)
	{
		FBox CollisionBounds(ForceInit);
		if (const AActor* Actor = Cast<AActor>(InTarget))
		{
			constexpr bool bIncludeNonColliding = false;
			CollisionBounds = Actor->GetComponentsBoundingBox(bIncludeNonColliding);
		}
		else if (const UPrimitiveComponent* PrimitiveComponent = Cast<UPrimitiveComponent>(InTarget))
		{
			if (PrimitiveComponent->IsRegistered() && PrimitiveComponent->IsCollisionEnabled())
			{
				CollisionBounds = PrimitiveComponent->Bounds.GetBox();
			}
		}

		if (CollisionBounds.IsValid)
		{
			return CollisionBounds.ComputeSquaredDistanceToPoint(InReferenceLocation);
		}
	}

	const TOptional<FVector> TargetLocation = GetWorldLocation(InTarget);
	if (!TargetLocation.IsSet())
	{
		return {};
	}

	return FVector::DistSquared(InReferenceLocation, *TargetLocation);
}

/** @return The root component of the pawn possessed by the first local player controller in InWorld, or null if there is none. */
static const USceneComponent* GetLocalPlayerPawnRootComponent(const UWorld* InWorld)
{
	if (!::IsValid(InWorld) || !GEngine)
	{
		return nullptr;
	}

	const APlayerController* PlayerController = GEngine->GetFirstLocalPlayerController(InWorld);

	if (!PlayerController)
	{
		return nullptr;
	}

	const APawn* Pawn = PlayerController->GetPawn();

	if (!::IsValid(Pawn))
	{
		return nullptr;
	}

	return Pawn->GetRootComponent();
}

/** @return True if a reference of InType resolves to a component that is kept in the state. */
static bool IsResolvedReferenceType(ETakeRecorderProximityType InType)
{
	return InType == ETakeRecorderProximityType::Actor || InType == ETakeRecorderProximityType::Component;
}

/** @return The authored actor that owns the reference component: the actor for Actor, the referenced actor for Component, null otherwise. */
static AActor* GetAuthoredActor(const FTakeRecorderProximityReference& InReference)
{
	switch (InReference.Type)
	{
	case ETakeRecorderProximityType::Actor:
	{
		return InReference.Actor.Get();
	}
	case ETakeRecorderProximityType::Component:
	{
		return InReference.Component.OtherActor.Get();
	}
	default:
	{
		return nullptr;
	}
	}
}

/**
 * Finds the reference component on an actor: its root for Actor, the component named by the soft component reference for Component.
 *
 * @param InReference	The authored reference. Must be Actor or Component.
 * @param InActor		Actor to search, which may be the authored actor or its play-in-editor counterpart.
 * @return The reference component, or null if InActor is null or has no matching scene component.
 */
static const USceneComponent* FindReferenceComponentOnActor(const FTakeRecorderProximityReference& InReference, AActor* InActor)
{
	if (!::IsValid(InActor))
	{
		return nullptr;
	}

	if (InReference.Type == ETakeRecorderProximityType::Component)
	{
		return Cast<USceneComponent>(InReference.Component.ExtractComponent(InActor));
	}

	return InActor->GetRootComponent();
}

/**
 * Maps the path of the authored reference actor to InWorld. When recording in PIE, a path to an editor world actor is fixed up
 * to its counterpart in the PIE instance InWorld belongs to. The authored actor does not need to be loaded.
 *
 * @param InReference	The authored reference. Must be Actor or Component.
 * @param InWorld		World the evaluator is active in.
 * @return The path of the reference actor in InWorld, or a null path if no actor is set.
 */
static FSoftObjectPath GetReferenceActorPathForWorld(const FTakeRecorderProximityReference& InReference, const UWorld& InWorld)
{
	FSoftObjectPath ActorPath;
	if (InReference.Type == ETakeRecorderProximityType::Actor)
	{
		ActorPath = InReference.Actor.ToSoftObjectPath();
	}
	else if (InReference.Type == ETakeRecorderProximityType::Component)
	{
		ActorPath = InReference.Component.OtherActor.ToSoftObjectPath();
	}

#if WITH_EDITOR
	if (InWorld.IsPlayInEditor())
	{
		ActorPath.FixupForPIE(InWorld.GetPackage()->GetPIEInstanceID());
	}
#endif // WITH_EDITOR

	return ActorPath;
}

/**
 * Resolves the reference component from an actor path already mapped to InWorld.
 *
 * @param InReference	The authored reference. Must be Actor or Component.
 * @param InActorPath	Path of the reference actor in InWorld, from GetReferenceActorPathForWorld.
 * @param InWorld		World the evaluator is active in.
 * @return The reference component in InWorld, or null if the actor is not loaded in InWorld or has no matching scene component.
 */
static const USceneComponent* ResolveReferenceComponentFromPath(const FTakeRecorderProximityReference& InReference, const FSoftObjectPath& InActorPath, const UWorld& InWorld)
{
	// A path already fixed up for another PIE instance is left unchanged by FixupForPIE, so the world is checked here.
	AActor* ReferenceActor = Cast<AActor>(InActorPath.ResolveObject());
	if (!::IsValid(ReferenceActor) || ReferenceActor->GetWorld() != &InWorld)
	{
		return nullptr;
	}

	return FindReferenceComponentOnActor(InReference, ReferenceActor);
}

/**
 * Resolves the authored reference component for InWorld, mapping it to its play-in-editor counterpart when recording in PIE.
 *
 * @param InReference	The authored reference. Must be Actor or Component.
 * @param InWorld		World the evaluator is active in.
 * @return The reference component in InWorld, or null if it cannot be resolved.
 */
static const USceneComponent* ResolveReferenceComponentForWorld(const FTakeRecorderProximityReference& InReference, const UWorld& InWorld)
{
	return ResolveReferenceComponentFromPath(InReference, GetReferenceActorPathForWorld(InReference, InWorld), InWorld);
}

} // namespace UE::TakeRecorderProximityRelevancyEvaluator::Private

const USceneComponent* FTakeRecorderProximityReference::GetAuthoredComponent() const
{
	switch (Type)
	{
	case ETakeRecorderProximityType::Actor:
	case ETakeRecorderProximityType::Component:
	{
		return UE::TakeRecorderProximityRelevancyEvaluator::Private::FindReferenceComponentOnActor(*this, UE::TakeRecorderProximityRelevancyEvaluator::Private::GetAuthoredActor(*this));
	}
	case ETakeRecorderProximityType::Self:
	case ETakeRecorderProximityType::Transform:
	case ETakeRecorderProximityType::LocalPlayerPawn:
	{
		return nullptr;
	}
	default:
	{
		checkNoEntry();
		return nullptr;
	}
	}
}

TArray<TSubclassOf<UObject>> UTakeRecorderProximityRelevancyEvaluator::GetCandidateClasses_Implementation() const
{
	return { AActor::StaticClass(), USceneComponent::StaticClass() };
}

bool UTakeRecorderProximityRelevancyEvaluator::UsesOwningActor_Implementation() const
{
	return Reference.Type == ETakeRecorderProximityType::Self;
}

TUniquePtr<FTakeRecorderRelevancyEvaluatorState> UTakeRecorderProximityRelevancyEvaluator::CreateState(UWorld& InWorld) const
{
	TUniquePtr<FProximityState> State = MakeUnique<FProximityState>();
	if (UE::TakeRecorderProximityRelevancyEvaluator::Private::IsResolvedReferenceType(Reference.Type))
	{
		State->ReferenceActorPath = UE::TakeRecorderProximityRelevancyEvaluator::Private::GetReferenceActorPathForWorld(Reference, InWorld);
		State->ResolvedReferenceComponent = UE::TakeRecorderProximityRelevancyEvaluator::Private::ResolveReferenceComponentFromPath(Reference, State->ReferenceActorPath, InWorld);
	}

	return State;
}

void UTakeRecorderProximityRelevancyEvaluator::Evaluate(const FTakeRecorderRelevancyBatch& InBatch, TBitArray<>& InOutRelevant) const
{
	FProximityState* State = static_cast<FProximityState*>(InBatch.State);
	if (InBatch.World && State
		&& UE::TakeRecorderProximityRelevancyEvaluator::Private::IsResolvedReferenceType(Reference.Type)
		&& !State->ResolvedReferenceComponent.IsValid())
	{
		// The reference may have been destroyed, respawned or streamed in since it was last resolved.
		State->ResolvedReferenceComponent = UE::TakeRecorderProximityRelevancyEvaluator::Private::ResolveReferenceComponentFromPath(Reference, State->ReferenceActorPath, *InBatch.World);
	}

	const TOptional<FVector> ReferenceLocation = ResolveReferenceLocation(InBatch.World, State);
	if (!ReferenceLocation.IsSet())
	{
		// Outside a game world there is no local player, so its pawn not resolving is expected and not worth a warning.
		const bool bIsExpectedUnresolved = Reference.Type == ETakeRecorderProximityType::LocalPlayerPawn && InBatch.World && !InBatch.World->IsGameWorld();
		if (State && !State->bLoggedUnresolvedReference && !bIsExpectedUnresolved)
		{
			UE_LOGF(LogTakesCore, Warning, "Proximity relevancy evaluator '%ls' could not resolve its reference. No objects are relevant until it resolves.", *GetPathName());
			State->bLoggedUnresolvedReference = true;
		}

		InOutRelevant.Init(false, InOutRelevant.Num());
		return;
	}

	if (State)
	{
		State->bLoggedUnresolvedReference = false;
	}

	const double EnterDistance = GetEnterDistance();
	const double ExitDistance = GetExitDistance();
	const double EnterDistanceSquared = EnterDistance * EnterDistance;
	const double ExitDistanceSquared = ExitDistance * ExitDistance;
	const TBitArray<>& PreviouslyRelevant = *InBatch.PreviouslyRelevant;

	for (TConstSetBitIterator<> It(InOutRelevant); It; ++It)
	{
		const int32 Slot = It.GetIndex();
		const UObject* Object = InBatch.Objects[Slot];
		if (!::IsValid(Object))
		{
			InOutRelevant[Slot] = false;
			continue;
		}

		const double MaxDistanceSquared = PreviouslyRelevant[Slot] ? ExitDistanceSquared : EnterDistanceSquared;
		const TOptional<double> DistanceSquared = UE::TakeRecorderProximityRelevancyEvaluator::Private::GetDistanceSquared(*ReferenceLocation, Object, Measure);
		if (!DistanceSquared.IsSet() || *DistanceSquared > MaxDistanceSquared)
		{
			InOutRelevant[Slot] = false;
		}
	}
}

bool UTakeRecorderProximityRelevancyEvaluator::IsRelevant_Implementation(const FTakeRecorderRelevancyContext& InContext) const
{
	if (!::IsValid(InContext.TargetObject))
	{
		return false;
	}

	const UWorld* World = InContext.World ? InContext.World.Get() : InContext.TargetObject->GetWorld();
	const TOptional<FVector> ReferenceLocation = ResolveReferenceLocation(World, static_cast<const FProximityState*>(InContext.State));
	if (!ReferenceLocation.IsSet())
	{
		return false;
	}

	const double EnterDistance = GetEnterDistance();
	const TOptional<double> DistanceSquared = UE::TakeRecorderProximityRelevancyEvaluator::Private::GetDistanceSquared(*ReferenceLocation, InContext.TargetObject, Measure);
	return DistanceSquared.IsSet() && *DistanceSquared <= EnterDistance * EnterDistance;
}

#if UE_ENABLE_DEBUG_DRAWING
void UTakeRecorderProximityRelevancyEvaluator::DrawDebug(UWorld& InWorld) const
{
	// No take state here, so the reference is mapped to this world on every draw.
	const TOptional<FVector> ReferenceLocation = ResolveReferenceLocation(&InWorld, nullptr);
	if (ReferenceLocation.IsSet())
	{
		constexpr int32 NumSegments = 32;
		DrawDebugSphere(&InWorld, *ReferenceLocation, GetEnterDistance(), NumSegments, UE::TakeRecorderProximityRelevancyEvaluator::Private::DebugProximityColor);
		DrawDebugSphere(&InWorld, *ReferenceLocation, GetExitDistance(), NumSegments, UE::TakeRecorderProximityRelevancyEvaluator::Private::DebugExitColor);
	}
}
#endif // UE_ENABLE_DEBUG_DRAWING

TOptional<FVector> UTakeRecorderProximityRelevancyEvaluator::ResolveReferenceLocation(const UWorld* InWorld, const FProximityState* InState) const
{
	if (Reference.Type == ETakeRecorderProximityType::Self)
	{
		return GetOwningActorLocation();
	}

	if (Reference.Type == ETakeRecorderProximityType::Transform)
	{
		return Reference.Transform.GetLocation();
	}

	const USceneComponent* ReferenceComponent = nullptr;
	if (Reference.Type == ETakeRecorderProximityType::LocalPlayerPawn)
	{
		ReferenceComponent = UE::TakeRecorderProximityRelevancyEvaluator::Private::GetLocalPlayerPawnRootComponent(InWorld);
	}
	else if (InState)
	{
		ReferenceComponent = InState->ResolvedReferenceComponent.Get();
	}
	else if (InWorld)
	{
		ReferenceComponent = UE::TakeRecorderProximityRelevancyEvaluator::Private::ResolveReferenceComponentForWorld(Reference, *InWorld);
	}
	else
	{
		// No world to map to, so use the authored reference as is.
		ReferenceComponent = Reference.GetAuthoredComponent();
	}

	return UE::TakeRecorderProximityRelevancyEvaluator::Private::GetWorldLocation(ReferenceComponent, Reference.BoneSocketName);
}

TOptional<FVector> UTakeRecorderProximityRelevancyEvaluator::GetOwningActorLocation() const
{
	const AActor* Owner = GetTypedOuter<AActor>();
	if (!Owner)
	{
		return FVector::ZeroVector;
	}

	return UE::TakeRecorderProximityRelevancyEvaluator::Private::GetWorldLocation(Owner->GetRootComponent(), Reference.BoneSocketName);
}

double UTakeRecorderProximityRelevancyEvaluator::GetEnterDistance() const
{
	return FMath::Max(Proximity, 0.0);
}

double UTakeRecorderProximityRelevancyEvaluator::GetExitDistance() const
{
	return GetEnterDistance() + FMath::Max(ExitMargin, 0.0);
}
