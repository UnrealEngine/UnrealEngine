// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasSpatialAnnotationComponent.h"
#include "UnrealCanvasSpatialAnnotationActor.h"
#include "UnrealCanvasSpatialAnnotationRegistry.h"

UUnrealCanvasSpatialAnnotationComponent::UUnrealCanvasSpatialAnnotationComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	Id = FGuid::NewGuid();
	ApplyGroupColor();
}

void UUnrealCanvasSpatialAnnotationComponent::OnRegister()
{
	Super::OnRegister();
	UUnrealCanvasSpatialAnnotationRegistry::Add(this);
}

void UUnrealCanvasSpatialAnnotationComponent::OnUnregister()
{
	UUnrealCanvasSpatialAnnotationRegistry::Remove(this);
	Super::OnUnregister();
}

#if WITH_EDITOR
void UUnrealCanvasSpatialAnnotationComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	ApplyGroupColor();
	if (AUnrealCanvasSpatialAnnotationActor* Proxy = Cast<AUnrealCanvasSpatialAnnotationActor>(GetOwner()))
	{
		Proxy->SetColor(Color);
	}
}

void UUnrealCanvasSpatialAnnotationComponent::PostEditImport()
{
	Super::PostEditImport();
	Id = FGuid::NewGuid();
	ObjectId = 0;
}
#endif
