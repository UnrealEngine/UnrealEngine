// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ContextualAnimPreloadSphereComponent.h"
#include "ContextualAnimSceneActorComponent.h"
#include "ContextualAnimTypes.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ContextualAnimPreloadSphereComponent)

UContextualAnimPreloadSphereComponent::UContextualAnimPreloadSphereComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = false;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	SetIsReplicatedByDefault(false);
 
	Mobility = EComponentMobility::Stationary;

	SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	SetCollisionObjectType(ECC_WorldDynamic);
	SetCollisionResponseToAllChannels(ECR_Ignore);
	SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	SetGenerateOverlapEvents(true);
	SetCanEverAffectNavigation(false);

	InitSphereRadius(500.f);
}

void UContextualAnimPreloadSphereComponent::BeginPlay()
{
	Super::BeginPlay();

	AActor* Owner = GetOwner();
	SceneActorComponent = Owner ? Owner->FindComponentByClass<UContextualAnimSceneActorComponent>() : nullptr;
	if (!SceneActorComponent.IsValid())
	{
		UE_LOGF(LogContextualAnim, Warning, "UContextualAnimPreloadSphereComponent on %ls has no sibling UContextualAnimSceneActorComponent.", *GetNameSafe(Owner));
		return;
	}

	OnComponentBeginOverlap.AddDynamic(this, &UContextualAnimPreloadSphereComponent::OnSphereBeginOverlap);
	OnComponentEndOverlap.AddDynamic(this, &UContextualAnimPreloadSphereComponent::OnSphereEndOverlap);

	// Collect pawns already inside the sphere
	TArray<AActor*> AlreadyOverlapping;
	GetOverlappingActors(AlreadyOverlapping, APawn::StaticClass());
	for (AActor* Actor : AlreadyOverlapping)
	{
		AddPawn(Cast<APawn>(Actor));
	}
}

void UContextualAnimPreloadSphereComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	OnComponentBeginOverlap.RemoveDynamic(this, &UContextualAnimPreloadSphereComponent::OnSphereBeginOverlap);
	OnComponentEndOverlap.RemoveDynamic(this, &UContextualAnimPreloadSphereComponent::OnSphereEndOverlap);

	if (OverlappingPawns.Num() > 0 && SceneActorComponent.IsValid())
	{
		SceneActorComponent->ReleasePreloadedAnims();
	}
	OverlappingPawns.Reset();

	Super::EndPlay(EndPlayReason);
}

void UContextualAnimPreloadSphereComponent::OnSphereBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult)
{
	AddPawn(Cast<APawn>(OtherActor));
}

void UContextualAnimPreloadSphereComponent::OnSphereEndOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex)
{
	// A pawn can overlap the sphere with more than one component, so only treat it as leaving once none of its components overlap anymore.
	if (!IsOverlappingActor(OtherActor))
	{
		RemovePawn(Cast<APawn>(OtherActor));
	}
}

void UContextualAnimPreloadSphereComponent::AddPawn(APawn* Pawn)
{
	if (Pawn == nullptr || !SceneActorComponent.IsValid())
	{
		return;
	}

	const bool bWasEmpty = OverlappingPawns.Num() == 0;

	bool bAlreadyInSet = false;
	OverlappingPawns.Add(Pawn, &bAlreadyInSet);

	if (bWasEmpty && !bAlreadyInSet)
	{
		UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimPreloadSphereComponent::AddPawn. Requesting PreloadAnims Pawn: %ls Owner: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), Pawn->GetLocalRole()), *GetNameSafe(Pawn), *GetNameSafe(GetOwner()));

		SceneActorComponent->RequestPreloadAnims();
	}
}

void UContextualAnimPreloadSphereComponent::RemovePawn(APawn* Pawn)
{
	if (Pawn == nullptr || !SceneActorComponent.IsValid())
	{
		return;
	}

	if (OverlappingPawns.Remove(Pawn) > 0 && OverlappingPawns.Num() == 0)
	{
		UE_LOGF(LogContextualAnim, Verbose, "%-21ls UContextualAnimPreloadSphereComponent::RemovePawn. Releasing PreloadAnims Pawn: %ls Owner: %ls",
			*UEnum::GetValueAsString(TEXT("Engine.ENetRole"), Pawn->GetLocalRole()), *GetNameSafe(Pawn), *GetNameSafe(GetOwner()));

		SceneActorComponent->ReleasePreloadedAnims();
	}
}
