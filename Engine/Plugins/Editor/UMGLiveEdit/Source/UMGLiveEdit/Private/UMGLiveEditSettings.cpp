// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGLiveEditSettings.h"

#include "Editor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "WidgetBlueprintLiveEditSubsystem.h"

namespace UE::UMGLiveEdit
{
	bool bLiveEditInPIE = false;

	const TCHAR* ConfigSection = TEXT("UMGLiveEdit");
	const TCHAR* ConfigKey = TEXT("bLiveEditInPIE");

	static FAutoConsoleVariableRef CVarLiveEditInPIE(
		TEXT("UMG.Editor.LiveEditInPIE"),
		bLiveEditInPIE,
		TEXT("Applies widget blueprint designer edits to running PIE widget instances. Tree edits apply on commit; property, animation, graph and binding changes apply after Compile."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
		{
			if (UWidgetBlueprintLiveEditSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UWidgetBlueprintLiveEditSubsystem>() : nullptr)
			{
				Subsystem->UpdateListening();
			}
		}),
		ECVF_Default);

	void SetLiveEditInPIE(bool bEnabled)
	{
		CVarLiveEditInPIE->Set(bEnabled, ECVF_SetByConsole);
		GConfig->SetBool(ConfigSection, ConfigKey, bEnabled, GEditorPerProjectIni);
		GConfig->Flush(false, GEditorPerProjectIni);
	}

	void ApplySavedLiveEditInPIE()
	{
		bool bSavedValue = false;
		if (GConfig->GetBool(ConfigSection, ConfigKey, bSavedValue, GEditorPerProjectIni))
		{
			CVarLiveEditInPIE->Set(bSavedValue, ECVF_SetByProjectSetting);
		}
	}
}
