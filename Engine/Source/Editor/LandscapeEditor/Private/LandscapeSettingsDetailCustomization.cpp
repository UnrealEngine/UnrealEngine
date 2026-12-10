// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LandscapeSettingsDetailCustomization.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "Engine/DeveloperSettings.h"
#include "LandscapeEditorModule.h"
#include "Modules/ModuleManager.h"

TSharedRef<IDetailCustomization> FLandscapeSettingsDetailCustomization::MakeInstance()
{
	return MakeShared<FLandscapeSettingsDetailCustomization>();
}

void FLandscapeSettingsDetailCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	// Inject any settings classes contributed by external modules (e.g. plugins) onto the Landscape settings page,
	// each in its own dedicated category, so they sit alongside the core landscape settings.
	ILandscapeEditorModule& LandscapeEditorModule = FModuleManager::GetModuleChecked<ILandscapeEditorModule>("LandscapeEditor");
	for (UDeveloperSettings* Object : LandscapeEditorModule.QueryLandscapeSettingsExternalObjects())
	{
		if (Object == nullptr)
		{
			continue;
		}

		// These settings must opt out of their own auto-generated project settings page, since we are injecting
		// their properties onto the Landscape page instead. Otherwise they would appear in two places.
		ensureMsgf(!Object->SupportsAutoRegistration(),
			TEXT("Settings class '%s' was registered for injection onto the Landscape settings page but does not ")
			TEXT("disable auto registration; it will also appear as its own project settings page."),
			*Object->GetClass()->GetName());

		// Derive the category and its display name from the settings class itself.
		IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(Object->GetSectionName(), Object->GetSectionText());
		FAddPropertyParams AddPropertyParams;
		Category.AddExternalObjects({ Object }, EPropertyLocation::Default, AddPropertyParams.HideRootObjectNode(true));
	}
}
