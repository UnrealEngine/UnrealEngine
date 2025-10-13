// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeActorFactory.h"

#include "CompositeActor.h"
#include "Layers/CompositeLayerMainRender.h"
#include "Layers/CompositeLayerShadowReflection.h"
#include "Layers/CompositeLayerPlate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CompositeActorFactory)

#define LOCTEXT_NAMESPACE "CompositeActorFactory"

UCompositeActorFactory::UCompositeActorFactory(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
{
	DisplayName = LOCTEXT("DisplayName", "Composite Actor");
	NewActorClass = ACompositeActor::StaticClass();
}

void UCompositeActorFactory::PostSpawnActor(UObject* Asset, AActor* NewActor)
{
	Super::PostSpawnActor(Asset, NewActor);

	ACompositeActor* CompositeActor = Cast<ACompositeActor>(NewActor);

	// Configure newly spawned composite actor instance
	if (IsValid(CompositeActor) && !CompositeActor->IsTemplate())
	{
		// Default layers when creating a new actor
		TArray<TObjectPtr<UCompositeLayerBase>> NewLayers;
		NewLayers.Reserve(3);
		NewLayers.Add(NewObject<UCompositeLayerMainRender>(CompositeActor, TEXT("MainRenderLayer"), RF_Transactional));
		NewLayers.Add(NewObject<UCompositeLayerShadowReflection>(CompositeActor, TEXT("ShadowReflectionLayer"), RF_Transactional));
		NewLayers.Add(NewObject<UCompositeLayerPlate>(CompositeActor, TEXT("PlateLayer"), RF_Transactional));

		// Assign default Name value to all layers
		for (TObjectPtr<UCompositeLayerBase>& Layer : NewLayers)
		{
			Layer->Name = Layer->GetName();
		}

		// By default, we disable the shadow reflection catcher due to its significant added cost.
		NewLayers[1]->SetEnabled(false);

		CompositeActor->SetCompositeLayers(NewLayers);

		// Refresh Composure panel
		FProperty* CompositeLayersProperty = FindFProperty<FProperty>(ACompositeActor::StaticClass(), GET_MEMBER_NAME_CHECKED(ACompositeActor, CompositeLayers));
		FPropertyChangedEvent LayersChangedEvent(CompositeLayersProperty, EPropertyChangeType::ArrayAdd);
		FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(NewActor, LayersChangedEvent);
	}
}

#undef LOCTEXT_NAMESPACE

