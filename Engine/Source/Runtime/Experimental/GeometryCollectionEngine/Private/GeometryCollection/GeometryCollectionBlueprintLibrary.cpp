// Copyright Epic Games, Inc. All Rights Reserved.

#include "GeometryCollection/GeometryCollectionBlueprintLibrary.h"

#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollectionExternalRenderInterface.h"
#if WITH_EDITOR
#include "Engine/SCS_Node.h"
#include "Editor/EditorEngine.h"
#include "Engine/SimpleConstructionScript.h"
#endif
#include UE_INLINE_GENERATED_CPP_BY_NAME(GeometryCollectionBlueprintLibrary)

void UGeometryCollectionBlueprintLibrary::SetCustomInstanceDataByIndex(UGeometryCollectionComponent* GeometryCollectionComponent, int32 CustomDataIndex, float CustomDataValue)
{
	if (GeometryCollectionComponent == nullptr)
	{
		return;
	}

	IGeometryCollectionCustomDataInterface* CustomRenderer = Cast<IGeometryCollectionCustomDataInterface>(GeometryCollectionComponent->GetCustomRenderer());
	if (CustomRenderer == nullptr)
	{
		return;
	}

	CustomRenderer->SetCustomInstanceData(CustomDataIndex, CustomDataValue);
}

void UGeometryCollectionBlueprintLibrary::SetCustomInstanceDataByName(UGeometryCollectionComponent* GeometryCollectionComponent, FName CustomDataName, float CustomDataValue)
{
	if (GeometryCollectionComponent == nullptr)
	{
		return;
	}

	IGeometryCollectionCustomDataInterface* CustomRenderer = Cast<IGeometryCollectionCustomDataInterface>(GeometryCollectionComponent->GetCustomRenderer());
	if (CustomRenderer == nullptr)
	{
		return;
	}

	CustomRenderer->SetCustomInstanceData(CustomDataName, CustomDataValue);
}

void UGeometryCollectionBlueprintLibrary::SetISMPoolCustomInstanceData(UGeometryCollectionComponent* GeometryCollectionComponent, int32 CustomDataIndex, float CustomDataValue)
{
	SetCustomInstanceDataByIndex(GeometryCollectionComponent, CustomDataIndex, CustomDataValue);
}


bool UGeometryCollectionBlueprintLibrary::AddGeometryCollectionsToBlueprint(UBlueprint* Blueprint, const TArray<UObject*>& Collections)
{
#if WITH_EDITOR
	for (UObject* Collection : Collections)
	{
		USCS_Node* NewNode = Blueprint->SimpleConstructionScript->CreateNode(Collection->GetClass(), Collection->GetFName());
		TArray<USCS_Node*> AllNodes = Blueprint->SimpleConstructionScript->GetAllNodes();
		if (AllNodes.Num() == 0)
		{
			Blueprint->SimpleConstructionScript->AddNode(NewNode);
		}
		else 
		{
			AllNodes[0]->AddChildNode(NewNode);
		}
		UEditorEngine::CopyPropertiesForUnrelatedObjects(Collection, NewNode->ComponentTemplate);
	}
	Blueprint->Modify();
#endif
	return true;
}