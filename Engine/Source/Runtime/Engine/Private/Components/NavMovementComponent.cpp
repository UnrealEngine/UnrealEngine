// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameFramework/NavMovementComponent.h"
#include "AI/NavigationSystemBase.h"
#include "Components/CapsuleComponent.h"
#include "UObject/FortniteReleaseBranchCustomObjectVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NavMovementComponent)

namespace UE::NavMovementComponent
{
	TAutoConsoleVariable<int32> CVarNavMovementComponentMaxVersion(TEXT("Movement.NavMovement.MaxVersion"), (int32)ENavMovementComponentVersion::Current, TEXT("Override the Nav Movement Component Current Version (disabling upgrade code paths)"), ECVF_Default);

#if WITH_EDITOR
	namespace EditorOnly
	{
		// Helper function that allows us to guard against upgrading versions (in case a bug is discovered while the product is live)
		static bool ShouldUpgradeVersion(ENavMovementComponentVersion FromVersion, ENavMovementComponentVersion ToVersion)
		{
			ENavMovementComponentVersion MaxVersion = static_cast<ENavMovementComponentVersion>(CVarNavMovementComponentMaxVersion.GetValueOnAnyThread() & 0xff);
			if (MaxVersion < ToVersion)
			{
				return false;
			}

			return FromVersion < ToVersion;
		}
	}
#endif // WITH_EDITOR
}



//----------------------------------------------------------------------//
// UMovementComponent
//----------------------------------------------------------------------//
UNavMovementComponent::UNavMovementComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	, FixedPathBrakingDistance_DEPRECATED(0.0f)
	, bUpdateNavAgentWithOwnersCollision_DEPRECATED(true)
	, bUseAccelerationForPaths_DEPRECATED(false)
	, bUseFixedBrakingDistanceForPaths_DEPRECATED(false)
	, bStopMovementAbortPaths_DEPRECATED(true)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
	bComponentShouldUpdatePhysicsVolume = true;
}

FBasedPosition UNavMovementComponent::GetActorFeetLocationBased() const
{
	return FBasedPosition(NULL, GetActorFeetLocation());
}

void UNavMovementComponent::UpdateNavAgent(const UObject& ObjectToUpdateFrom)
{
	if (!ShouldUpdateNavAgentWithOwnersCollision())
	{
		return;
	}

	// initialize properties from navigation system
	NavAgentProps.NavWalkingSearchHeightScale = FNavigationSystem::GetDefaultSupportedAgent().NavWalkingSearchHeightScale;
	
	if (const UCapsuleComponent* CapsuleComponent = Cast<UCapsuleComponent>(&ObjectToUpdateFrom))
	{
		NavAgentProps.AgentRadius = CapsuleComponent->GetScaledCapsuleRadius();
		NavAgentProps.AgentHeight = CapsuleComponent->GetScaledCapsuleHalfHeight() * 2.f;
	}
	else if (const AActor* ObjectAsActor = Cast<AActor>(&ObjectToUpdateFrom))
	{
		ensureMsgf(&ObjectToUpdateFrom == GetOwner(), TEXT("Object passed to UpdateNavAgent should be the owner actor of the Nav Movement Component"));
		// Can't call GetSimpleCollisionCylinder(), because no components will be registered.
		float BoundRadius, BoundHalfHeight;	
		ObjectAsActor->GetSimpleCollisionCylinder(BoundRadius, BoundHalfHeight);
		NavAgentProps.AgentRadius = BoundRadius;
		NavAgentProps.AgentHeight = BoundHalfHeight * 2.f;
	}
}

void UNavMovementComponent::RequestDirectMove(const FVector& MoveVelocity, bool bForceMaxSpeed)
{
	Velocity = MoveVelocity;
}

void UNavMovementComponent::RequestPathMove(const FVector& MoveInput)
{
	// empty in base class, requires at least PawnMovementComponent for input related operations
}

bool UNavMovementComponent::CanStopPathFollowing() const
{
	return true;
}

void UNavMovementComponent::ClearFixedBrakingDistance()
{
	NavMovementProperties.bUseFixedBrakingDistanceForPaths = false;
}

void UNavMovementComponent::PostInitProperties()
{
	Super::PostInitProperties();
	
#if WITH_EDITORONLY_DATA
	if (const UPackage* Package = GetPackage())
	{
		const bool bAlreadyExists = (Package->GetLinker() != nullptr);
		if (!bAlreadyExists)
		{
			constexpr bool bForceGameThreadValue = true;
			SetVersion(static_cast<ENavMovementComponentVersion>(UE::NavMovementComponent::CVarNavMovementComponentMaxVersion.GetValueOnAnyThread(bForceGameThreadValue)));
		}
		else
		{
			SetVersion(ENavMovementComponentVersion::IndependentNavMovementProperties);
		}
	}
#endif // WITH_EDITORONLY_DATA
}

void UNavMovementComponent::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITOR
	if (UE::NavMovementComponent::EditorOnly::ShouldUpgradeVersion(GetVersion(), ENavMovementComponentVersion::NavMovementPropertiesInStruct))
	{
		const bool bOldIndependentNavMovePropsFixUpApplied = GetLinkerCustomVersion(FFortniteReleaseBranchCustomObjectVersion::GUID) >= FFortniteReleaseBranchCustomObjectVersion::NavMovementComponentMovingPropertiesToStruct;

		// Only set new nav movement properties to the deprecated ones if we haven't applied old fix up
		// (Old fix up should have copied over values already and doing it again could result in overwriting user set values with the deprecated values)
		if (!bOldIndependentNavMovePropsFixUpApplied)
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS

			NavMovementProperties.FixedPathBrakingDistance = FixedPathBrakingDistance_DEPRECATED;
			NavMovementProperties.bUpdateNavAgentWithOwnersCollision = bUpdateNavAgentWithOwnersCollision_DEPRECATED;
			NavMovementProperties.bUseAccelerationForPaths = bUseAccelerationForPaths_DEPRECATED;
			NavMovementProperties.bUseFixedBrakingDistanceForPaths = bUseFixedBrakingDistanceForPaths_DEPRECATED;
			NavMovementProperties.bStopMovementAbortPaths = bStopMovementAbortPaths_DEPRECATED;

			PRAGMA_ENABLE_DEPRECATION_WARNINGS
		}
	}
	
	// We're done loading (and therefore upgrading), boost the version.
	SetVersion( static_cast<ENavMovementComponentVersion>(UE::NavMovementComponent::CVarNavMovementComponentMaxVersion.GetValueOnGameThread()) );
#endif // WITH_EDITOR
}

#if WITH_EDITOR

ENavMovementComponentVersion UNavMovementComponent::GetVersion() const
{
	return DataVersion.CurrentVersion;
}

void UNavMovementComponent::SetVersion(ENavMovementComponentVersion Version)
{
	DataVersion.CurrentVersion = Version;
}

#endif // WITH_EDITOR

bool FNavMovementComponentVersion::Serialize(FStructuredArchive::FSlot Slot)
{
	Slot << CurrentVersion;
	return true;
}

void UNavMovementComponent::GetSimpleCollisionCylinder(float& CollisionRadius, float& CollisionHalfHeight) const
{
	GetOwner()->GetSimpleCollisionCylinder(CollisionRadius, CollisionHalfHeight);
}

FVector UNavMovementComponent::GetSimpleCollisionCylinderExtent() const
{
	return GetOwner()->GetSimpleCollisionCylinderExtent();
}

FVector UNavMovementComponent::GetForwardVector() const
{
	return GetOwner()->GetActorForwardVector();
}

void UNavMovementComponent::SetUpdateNavAgentWithOwnersCollisions(bool bUpdateWithOwner)
{
	NavMovementProperties.bUpdateNavAgentWithOwnersCollision = bUpdateWithOwner;
}
