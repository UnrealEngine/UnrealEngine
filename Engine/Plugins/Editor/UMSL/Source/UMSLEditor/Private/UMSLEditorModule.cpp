// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreGlobals.h"
#include "MaterialUMSLEditorExtensions.h"
#include "MaterialUMSLToolset.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

// Registers what the material editor shows of UMSL expressions (see UE::MaterialEditor::RegisterUMSLEditorExtensions),
// and the tools agents edit them with.
class FUMSLEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE::MaterialEditor::RegisterUMSLEditorExtensions();

		// The toolset registry starts in the same loading phase as this module, maybe after it. Loaded after startup (or
		// reloaded), the module registers at once: the delegate doesn't fire again.
		if (IsEngineStartupModuleLoadingComplete())
		{
			RegisterToolset();
			return;
		}
		FCoreDelegates::OnAllModuleLoadingPhasesComplete.AddRaw(this, &FUMSLEditorModule::RegisterToolset);
	}

	virtual void ShutdownModule() override
	{
		FCoreDelegates::OnAllModuleLoadingPhasesComplete.RemoveAll(this);
		if (UToolsetRegistry::IsAvailable() && UObjectInitialized())
		{
			UToolsetRegistry::UnregisterToolsetClass(UMaterialUMSLToolset::StaticClass());
		}
		UE::MaterialEditor::UnregisterUMSLEditorExtensions();
	}

private:
	void RegisterToolset()
	{
		UToolsetRegistry::RegisterToolsetClass(UMaterialUMSLToolset::StaticClass());
	}
};

IMPLEMENT_MODULE(FUMSLEditorModule, UMSLEditor);
