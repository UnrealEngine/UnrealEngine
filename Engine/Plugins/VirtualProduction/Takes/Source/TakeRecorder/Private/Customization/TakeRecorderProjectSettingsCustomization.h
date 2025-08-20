// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Customization/TakeRecorderAudioSettingsCustomization.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailCustomization.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "Modules/ModuleManager.h"
#include "TakeRecorderSettings.h"
#include "TakeRecorderSourceProperty.h"

class FTakeRecorderProjectSettingsCustomization : public IDetailCustomization
{
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override
	{
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

		// Register audio device details customization for the project settings window
		PropertyEditorModule.RegisterCustomPropertyTypeLayout(FName(TEXT("AudioInputDeviceProperty")), FOnGetPropertyTypeCustomizationInstance::CreateLambda(&MakeShared<FAudioInputDevicePropertyCustomization>));

		// Pop the take recorder category to the top
		DetailLayout.EditCategory("Take Recorder");
		// Show the Hitch Protection category after "Take Recorder"
		CustomizeHitchProtection(DetailLayout);

		TArray<TWeakObjectPtr<UObject>> CustomizedObjects;
		DetailLayout.GetObjectsBeingCustomized(CustomizedObjects);

		for (TWeakObjectPtr<UObject> EditObject : CustomizedObjects)
		{
			UTakeRecorderProjectSettings* Settings = Cast<UTakeRecorderProjectSettings>(EditObject.Get());
			if (!Settings)
			{
				continue;
			}

			for (TWeakObjectPtr<UObject> WeakAdditionalSettings : Settings->AdditionalSettings)
			{
				UObject* AdditionalSettings = WeakAdditionalSettings.Get();
				if (!AdditionalSettings)
				{
					continue;
				}

				UClass* Class = AdditionalSettings->GetClass();

				TArray<FProperty*> EditProperties;
				for (FProperty* Property : TFieldRange<FProperty>(Class))
				{
					if (Property && Property->HasAllPropertyFlags(CPF_Edit | CPF_Config))
					{
						EditProperties.Add(Property);
					}
				}

				if (EditProperties.Num() > 0)
				{
					IDetailCategoryBuilder& Category = DetailLayout.EditCategory(*Class->GetDisplayNameText().ToString());

					TArray<UObject*> SettingAsArray = { AdditionalSettings };
					for (FProperty* Property : EditProperties)
					{
						Category.AddExternalObjectProperty(SettingAsArray, Property->GetFName());
					}
				}
			}
		}
	}

private:

	void CustomizeHitchProtection(IDetailLayoutBuilder& DetailLayout)
	{
		// Create a separate "Hitch Protection" category right under.
		// ShowOnlyInnerProperties does not work correctly... we need to manually add the children ... otherwise they end up under the Take Recorder category.
		IDetailCategoryBuilder& HitchProtectionCategory = DetailLayout.EditCategory("Hitch Protection");
		const TSharedRef<IPropertyHandle> HitchProtectionSettings = DetailLayout.GetProperty(
			GET_MEMBER_NAME_CHECKED(UTakeRecorderProjectSettings, HitchProtectionSettings)
		);
		
		// Structs have a root node, under which their properties are nested. Since we're promoting them up, we need to hide this node.
		HitchProtectionCategory.AddProperty(HitchProtectionSettings).EditCondition(false, {}).EditConditionHides(true);
		
		uint32 NumChildren = 0;
		HitchProtectionSettings->GetNumChildren(NumChildren);
		for (uint32 Index = 0; Index < NumChildren; ++Index)
		{
			HitchProtectionCategory.AddProperty(HitchProtectionSettings->GetChildHandle(Index));
		}
	}
};
