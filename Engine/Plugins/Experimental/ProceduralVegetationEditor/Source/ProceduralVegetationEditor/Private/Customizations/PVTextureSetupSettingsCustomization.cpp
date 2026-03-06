// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVTextureSetupSettingsCustomization.h"

#include "ClassIconFinder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "PropertyHandle.h"

#include "ActorFactories/ActorFactoryBasicShape.h"

#include "AssetRegistry/IAssetRegistry.h"

#include "Nodes/PVTextureSetupSettings.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "PVTextureSetupSettingsCustomization"

TSharedRef<IDetailCustomization> FPVTextureSetupSettingsCustomization::MakeInstance()
{
	return MakeShareable(new FPVTextureSetupSettingsCustomization());
}

void FPVTextureSetupSettingsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	SelectedSettings.Empty();
	
	const FName CategoryName("Baked Textures");
	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(CategoryName);

	FDetailWidgetRow& NewRow = Category.AddCustomRow(FText::GetEmpty());
	
	TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
	DetailBuilder.GetObjectsBeingCustomized(ObjectsBeingCustomized);

	for (const TWeakObjectPtr<UObject>& Object : ObjectsBeingCustomized)
	{
		UPVTextureSetupSettings* Settings = Cast<UPVTextureSetupSettings>(Object.Get());
		if (ensure(Settings))
		{
			SelectedSettings.Add(Settings);
		}
	}

	if (SelectedSettings.Num() == 1)
	{
		NewRow.ValueContent()
		.MaxDesiredWidth(120.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.0f)
			[
				SNew(SButton)
				.OnClicked(this, &FPVTextureSetupSettingsCustomization::OnBakeTexturesClicked)
				.IsEnabled_Raw(this, &FPVTextureSetupSettingsCustomization::BakeTexturesButtonEnabled)
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text(LOCTEXT("BakeTexturesButton", "Bake Textures"))
				]
			]
		];
	}
}

bool FPVTextureSetupSettingsCustomization::BakeTexturesButtonEnabled() const
{
	UPVTextureSetupSettings* Settings = !SelectedSettings.IsEmpty() ? SelectedSettings[0].Get() : nullptr;
	if (Settings)
	{
		return !Settings->GetTextureBaked();
	}
	
	return true;
}

FReply FPVTextureSetupSettingsCustomization::OnBakeTexturesClicked()
{
	UPVTextureSetupSettings* Settings = !SelectedSettings.IsEmpty() ? SelectedSettings[0].Get() : nullptr;

	if (!Settings || !IsValid(Settings))
	{
		return FReply::Handled();
	}

	Settings->BakeTextures();

	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE

