// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/AudioToolkitUMGMaterialHelpers.h"

#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Styling/SlateBrush.h"

namespace UE::Audio::WidgetToolkit::UMGMaterialHelpers
{
	UMaterialInstanceDynamic* WrapBrushMaterial(FSlateBrush& InOutBrush, UMaterialInstanceDynamic* const InExistingInstance, UObject* const InOuter)
	{
		UMaterialInterface* const Material = Cast<UMaterialInterface>(InOutBrush.GetResourceObject());
		if (Material == nullptr)
		{
			return nullptr;
		}

		UMaterialInstanceDynamic* DynamicInstance = InExistingInstance;

		if (DynamicInstance == nullptr || DynamicInstance->Parent != Material)
		{
			DynamicInstance = UMaterialInstanceDynamic::Create(Material, InOuter);
		}

		// Feed the dynamic instance (not the source material) to the widget so parameter changes stay isolated per widget.
		InOutBrush.SetResourceObject(DynamicInstance);

		return DynamicInstance;
	}

	void SetHorizontalMaterialParameter(std::initializer_list<UMaterialInstanceDynamic*> InInstances, EOrientation InOrientation)
	{
		const float HorizontalParam = InOrientation == Orient_Horizontal ? 1.0f : 0.0f;

		for (UMaterialInstanceDynamic* const DynamicInstance : InInstances)
		{
			if (DynamicInstance)
			{
				DynamicInstance->SetScalarParameterValue(TEXT("Horizontal"), HorizontalParam);
			}
		}
	}
}
