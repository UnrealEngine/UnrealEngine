// Copyright Epic Games, Inc. All Rights Reserved.

#include "ReflectionCaptureDetails.h"

#include "Components/ReflectionCaptureComponent.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Materials/Material.h"
#include "PropertyCustomizationHelpers.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "ReflectionCaptureDetails"



TSharedRef<IDetailCustomization> FReflectionCaptureDetails::MakeInstance()
{
	return MakeShareable( new FReflectionCaptureDetails );
}

void FReflectionCaptureDetails::CustomizeDetails( IDetailLayoutBuilder& DetailLayout )
{
	TSharedPtr<IPropertyHandle> PostProcessMaterialHandle = DetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UReflectionCaptureComponent, PostProcessMaterial));
	if (!PostProcessMaterialHandle->IsValidHandle())
	{
		return;
	}

	IDetailCategoryBuilder& RuntimeCaptureCategory = DetailLayout.EditCategory("RuntimeCapture");

	// Explicitly add bRuntimeCapture first to preserve the declaration order when PostProcessMaterial is also added explicitly below.
	RuntimeCaptureCategory.AddProperty(DetailLayout.GetProperty(GET_MEMBER_NAME_CHECKED(UReflectionCaptureComponent, bRuntimeCapture)));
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
				LOCTEXT("InvalidPostProcessMaterial", "Invalid post process material"),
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
