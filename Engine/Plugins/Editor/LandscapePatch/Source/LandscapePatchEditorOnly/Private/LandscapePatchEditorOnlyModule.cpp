// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LandscapePatchEditorOnlyModule.h"

#include "Editor/UnrealEdEngine.h"
#include "LandscapeEditorModule.h"
#include "LandscapePatchSettings.h"
#include "LandscapePatchUIStyle.h"
#include "LandscapeTexturePatch.h"
#include "LandscapeTexturePatchVisualizer.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "UnrealEdGlobals.h"

#define LOCTEXT_NAMESPACE "FLandscapePatchEditorOnlyModule"

void FLandscapePatchEditorOnlyModule::StartupModule()
{
	FLandscapePatchUIStyle::Initialize();

	if (GUnrealEd)
	{

		TSharedPtr<FLandscapeTexturePatchVisualizer> Visualizer = MakeShared<FLandscapeTexturePatchVisualizer>();
		GUnrealEd->RegisterComponentVisualizer(ULandscapeTexturePatch::StaticClass()->GetFName(), Visualizer);
		// This call should maybe be inside the RegisterComponentVisualizer call above, but since it's not,
		// we'll put it here.
		Visualizer->OnRegister();
		VisualizersToUnregisterOnShutdown.Add(ULandscapeTexturePatch::StaticClass()->GetFName());
	}

	// Inject the landscape patch settings onto the existing Landscape settings page, so they sit alongside the
	// other landscape edit layer settings rather than getting their own project settings page. The LandscapeEditor
	// module owns the ULandscapeSettings detail customization and merges in any external settings classes that have
	// been registered here, in their own category. ULandscapePatchSettings disables auto registration so it does not
	// also get its own project settings page.
	ILandscapeEditorModule& LandscapeEditorModule = FModuleManager::LoadModuleChecked<ILandscapeEditorModule>("LandscapeEditor");
	LandscapeEditorModule.RegisterLandscapeSettingsExternalClass(ULandscapePatchSettings::StaticClass()->GetFName(),
		FOnGetLandscapeSettingsExternalObjectInstance::CreateLambda([]() -> UDeveloperSettings*
		{
			return GetMutableDefault<ULandscapePatchSettings>();
		}));

	LandscapeSettingsToUnregisterOnShutdown.Add(ULandscapePatchSettings::StaticClass()->GetFName());
}

void FLandscapePatchEditorOnlyModule::ShutdownModule()
{
	if (GUnrealEd)
	{
		for (const FName& Name : VisualizersToUnregisterOnShutdown)
		{
			GUnrealEd->UnregisterComponentVisualizer(Name);
		}
	}

	// Unregister customizations
	FPropertyEditorModule* PropertyEditorModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor");
	if (PropertyEditorModule)
	{
		for (const FName& ClassName : ClassesToUnregisterOnShutdown)
		{
			PropertyEditorModule->UnregisterCustomClassLayout(ClassName);
		}
	}

	if (ILandscapeEditorModule* LandscapeEditorModule = FModuleManager::GetModulePtr<ILandscapeEditorModule>("LandscapeEditor"))
	{
		for (const FName& ClassName : LandscapeSettingsToUnregisterOnShutdown)
		{
			LandscapeEditorModule->UnregisterLandscapeSettingsExternalClass(ClassName);
		}
	}

	FLandscapePatchUIStyle::Shutdown();
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FLandscapePatchEditorOnlyModule, LandscapePatchEditorOnly)
