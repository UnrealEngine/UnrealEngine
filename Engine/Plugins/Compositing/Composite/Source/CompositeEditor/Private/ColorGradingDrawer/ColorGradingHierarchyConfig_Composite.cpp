// Copyright Epic Games, Inc. All Rights Reserved.

#include "ColorGradingHierarchyConfig_Composite.h"

#include "CompositeActor.h"
#include "CompositeEditorStyle.h"
#include "Layers/CompositeLayerPlate.h"
#include "Layers/CompositeLayerSingleLightShadow.h"
#include "ObjectFilter/ObjectMixerEditorActorSubObject.h"
#include "Passes/CompositePassColorGrading.h"

TArray<FObjectMixerEditorActorSubObject> FColorGradingHierarchyConfig_Composite::GetActorSubObjects(UObject* ParentObject) const
{
	TArray<FObjectMixerEditorActorSubObject> SubObjects;
	
	if (const ACompositeActor* CompositeActor = Cast<ACompositeActor>(ParentObject))
	{
		for (const TObjectPtr<UCompositeLayerBase>& CompositeLayer : CompositeActor->GetCompositeLayers())
		{
			if (const UCompositeLayerSingleLightShadow* SingleLightShadowLayer = Cast<UCompositeLayerSingleLightShadow>(CompositeLayer))
			{
				FObjectMixerEditorActorSubObject SubObject;
				SubObject.Object = CompositeLayer;
				SubObject.DisplayName = FText::FromString(!CompositeLayer->GetDisplayName().IsEmpty() ? CompositeLayer->GetDisplayName() : CompositeLayer->GetName());
				SubObject.bIncludeObjectStack = true;
				
				SubObjects.Add(SubObject);
			}
			else if (const UCompositeLayerPlate* PlateLayer = Cast<UCompositeLayerPlate>(CompositeLayer.Get()))
			{
				for (const TObjectPtr<UCompositePassBase>& Pass : PlateLayer->MediaPasses)
				{
					if (IsValid(Pass) && Pass->IsA<UCompositePassColorGrading>())
					{
						FObjectMixerEditorActorSubObject SubObject;
						SubObject.Object = Pass.Get();
						SubObject.DisplayName = FText::FromString(Pass->GetDisplayName());
						SubObject.bIncludeObjectStack = true;
						SubObject.ContainerProperty.PropertyName = GET_MEMBER_NAME_CHECKED(UCompositeLayerPlate, MediaPasses);
						SubObject.ContainerProperty.PropertyIconOverride = FCompositeEditorStyle::Get().GetBrush("CompositeEditor.Passes.Media");
						
						SubObjects.Add(SubObject);
					}
				}

				for (const TObjectPtr<UCompositePassBase>& Pass : PlateLayer->LayerPasses)
				{
					if (IsValid(Pass) && Pass->IsA<UCompositePassColorGrading>())
					{
						FObjectMixerEditorActorSubObject SubObject;
						SubObject.Object = Pass.Get();
						SubObject.DisplayName = FText::FromString(Pass->GetDisplayName());
						SubObject.bIncludeObjectStack = true;
						SubObject.ContainerProperty.PropertyName = GET_MEMBER_NAME_CHECKED(UCompositeLayerPlate, LayerPasses);
						SubObject.ContainerProperty.PropertyIconOverride = FCompositeEditorStyle::Get().GetBrush("CompositeEditor.Passes.Layer");
						
						SubObjects.Add(SubObject);
					}
				}
			}
		}
	}

	return MoveTemp(SubObjects);
}

TSet<FName> FColorGradingHierarchyConfig_Composite::GetPropertiesThatRequireListRefresh() const
{
	return
	{
		GET_MEMBER_NAME_CHECKED(UCompositeLayerPlate, MediaPasses),
		GET_MEMBER_NAME_CHECKED(UCompositeLayerPlate, LayerPasses),
		GET_MEMBER_NAME_CHECKED(ACompositeActor, CompositeLayers)
	};
}
