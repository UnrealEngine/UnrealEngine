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
		ConstructorHelpers::FObjectFinder<UStaticMesh> BackgroundCube;
		ConstructorHelpers::FObjectFinder<UMaterial> DefaultMaterial;
		FConstructorStatics()
			: BackgroundCube(TEXT("/Engine/EngineMeshes/BackgroundCube.BackgroundCube"))
			, DefaultMaterial(TEXT("/Composite/Materials/M_Composite_KeyedProjection.M_Composite_KeyedProjection"))
		{
		}
	};

	static FConstructorStatics ConstructorStatics;
	if (ensure(ConstructorStatics.BackgroundCube.Object != nullptr))
	{
		SetStaticMesh(ConstructorStatics.BackgroundCube.Object);
		SetMaterial(0, ConstructorStatics.DefaultMaterial.Object);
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
