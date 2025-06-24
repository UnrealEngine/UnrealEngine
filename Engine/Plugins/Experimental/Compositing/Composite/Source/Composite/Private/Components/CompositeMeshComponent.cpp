// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/CompositeMeshComponent.h"

#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "UObject/ConstructorHelpers.h"

#define LOCTEXT_NAMESPACE "Composite"

UCompositeMeshComponent::UCompositeMeshComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	struct FConstructorStatics
	{
		ConstructorHelpers::FObjectFinder<UStaticMesh> DefaultMesh;
		FConstructorStatics()
			: DefaultMesh(TEXT("/Composite/Meshes/SM_DefaultCompositeMesh.SM_DefaultCompositeMesh"))
		{
		}
	};

	static FConstructorStatics ConstructorStatics;
	if (ensure(ConstructorStatics.DefaultMesh.Object != nullptr))
	{
		SetStaticMesh(ConstructorStatics.DefaultMesh.Object);
		SetCastShadow(false);
	}
}

void UCompositeMeshComponent::PostInitProperties()
{
	Super::PostInitProperties();
}

void UCompositeMeshComponent::OnRegister()
{
	Super::OnRegister();
}

void UCompositeMeshComponent::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);
}

void UCompositeMeshComponent::PostEditImport()
{
	Super::PostEditImport();
}

void UCompositeMeshComponent::PostLoad()
{
	Super::PostLoad();
}

void UCompositeMeshComponent::OnUnregister()
{
	Super::OnUnregister();
}

#if WITH_EDITOR
void UCompositeMeshComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif

#undef LOCTEXT_NAMESPACE
