// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/Elements/PCGSpawnActorNestedComponentTestActors.h"

#include "PCGComponent.h"
#include "PCGComponentLite.h"

#include "Components/BoxComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSpawnActorNestedComponentTestActors)

namespace PCGSpawnActorNestedComponentTestActors
{
	UBoxComponent* CreateBoundsRoot(AActor* InActor)
	{
		UBoxComponent* Bounds = InActor->CreateDefaultSubobject<UBoxComponent>(TEXT("Bounds"));
		Bounds->SetBoxExtent(FVector(100.0));
		Bounds->SetMobility(EComponentMobility::Static);
		InActor->SetRootComponent(Bounds);
		return Bounds;
	}
}

APCGSpawnActorTestActorWithLiteComponent::APCGSpawnActorTestActorWithLiteComponent(const FObjectInitializer& InObjectInitializer)
	: Super(InObjectInitializer)
{
	Bounds = PCGSpawnActorNestedComponentTestActors::CreateBoundsRoot(this);
	PCGComponent = CreateDefaultSubobject<UPCGComponentLite>(TEXT("PCGComponent"));
}

APCGSpawnActorTestActorWithLegacyComponent::APCGSpawnActorTestActorWithLegacyComponent(const FObjectInitializer& InObjectInitializer)
	: Super(InObjectInitializer)
{
	Bounds = PCGSpawnActorNestedComponentTestActors::CreateBoundsRoot(this);
	PCGComponent = CreateDefaultSubobject<UPCGComponent>(TEXT("PCGComponent"));
}
