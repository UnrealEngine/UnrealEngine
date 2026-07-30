// Copyright Epic Games, Inc. All Rights Reserved.

#include "AmbientLightingVolumeDetails.h"

#include "Components/AmbientLightingVolumeComponent.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "PropertyCustomizationHelpers.h"
#include "Styling/AppStyle.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "AmbientLightingVolumeDetails"



TSharedRef<IDetailCustomization> FAmbientLightingVolumeDetails::MakeInstance()
{
	return MakeShareable( new FAmbientLightingVolumeDetails );
}

void FAmbientLightingVolumeDetails::CustomizeDetails( IDetailLayoutBuilder& DetailLayout )
{
	TSharedPtr<IPropertyHandle> PostProcessMaterialHandle = DetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UAmbientLightingVolumeComponent, PostProcessMaterial));
	if (!PostProcessMaterialHandle->IsValidHandle())
	{
		return;
	}

	IDetailCategoryBuilder& RuntimeCaptureCategory = DetailLayout.EditCategory("Runtime Reflection Capture");

	// Explicitly add the runtime capture toggle first to preserve the declaration order when PostProcessMaterial is also added explicitly below.
	TSharedPtr<IPropertyHandle> RuntimeCaptureHandle = DetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UAmbientLightingVolumeComponent, bUseRuntimeReflectionCapture));
	IDetailPropertyRow& RuntimeCaptureRow = RuntimeCaptureCategory.AddProperty(RuntimeCaptureHandle.ToSharedRef());

	IDetailPropertyRow& PropertyRow = RuntimeCaptureCategory.AddProperty(PostProcessMaterialHandle.ToSharedRef());
	TSharedRef<SObjectPropertyEntryBox> ObjectEntryBox =
		SNew(SObjectPropertyEntryBox)
		.PropertyHandle(PostProcessMaterialHandle)
		.AllowedClass(UMaterialInterface::StaticClass())
		.ThumbnailPool(DetailLayout.GetThumbnailPool())
		.CustomButtonSlot()
		[
			PropertyCustomizationHelpers::MakeCustomButton(
				FAppStyle::Get().GetBrush("Icons.ErrorWithColor"),
				FSimpleDelegate(),
				LOCTEXT("InvalidPostProcessMaterial", "Invalid reflection capture post process material.\nConfirm that Blendable Location is Scene Color Before Bloom."),
				false,
				TAttribute<EVisibility>::CreateLambda([PostProcessMaterialHandle]()
				{
					UObject* MaterialObj = nullptr;
					PostProcessMaterialHandle->GetValue(MaterialObj);
					UMaterialInterface* MaterialInterface = Cast<UMaterialInterface>(MaterialObj);
					if (!MaterialInterface)
					{
						return EVisibility::Collapsed;
					}

					UMaterial* BaseMaterial = MaterialInterface->GetMaterial();
					if (BaseMaterial &&
						BaseMaterial->IsPostProcessMaterial() &&
						MaterialInterface->GetUserSceneTextureOutput(BaseMaterial).IsNone() &&
						MaterialInterface->GetBlendableLocation(BaseMaterial) == BL_SceneColorBeforeBloom)
					{
						return EVisibility::Collapsed;
					}

					return EVisibility::Visible;
				}))
		];

	float MinWidth, MaxWidth;
	ObjectEntryBox->GetDesiredWidth(MinWidth, MaxWidth);

	PropertyRow.CustomWidget()
		.NameContent()
		[
			PostProcessMaterialHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MinDesiredWidth(MinWidth)
		.MaxDesiredWidth(MaxWidth)
		[
			ObjectEntryBox
		];
}

#undef LOCTEXT_NAMESPACE
