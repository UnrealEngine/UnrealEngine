// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InterchangeImportDialogLog.h"
#include "InterchangeImportDialogPipelinesCustomization.h"
#include "InterchangeImportDialogStyle.h"
#include "InterchangeImportDialogUtils.h"
#include "InterchangeImportDialogWithPreset.h"

#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"

DEFINE_LOG_CATEGORY(LogInterchangeImportDialog);

/**
 * Implements the Interchange module.
 */
class FInterchangeImportDialogModule : public IModuleInterface
{
public:
	// IModuleInterface interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	virtual bool SupportsDynamicReloading() override
	{
		return false;
	}

private:
	FDelegateHandle ModuleCompleteHandle;

	TArray<FName> ClassesToUnregisterOnShutdown;
};

void FInterchangeImportDialogModule::StartupModule()
{
	if (IsEngineStartupModuleLoadingComplete())
	{
		UE::Interchange::ImportDialog::FSectionHelper::LoadSettings();
	}
	else
	{
		ModuleCompleteHandle = FCoreDelegates::OnAllModuleLoadingPhasesComplete.AddLambda(
			[]()
			{
				UE::Interchange::ImportDialog::FSectionHelper::LoadSettings();
			}
		);
	}

	ClassesToUnregisterOnShutdown.Reset();
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));

	ClassesToUnregisterOnShutdown.Add(UInterchangeImportDialogPipelines::StaticClass()->GetFName());
	PropertyEditorModule.RegisterCustomClassLayout(ClassesToUnregisterOnShutdown.Last(), FOnGetDetailCustomizationInstance::CreateStatic(&FInterchangeImportDialogPipelinesCustomization::MakeInstance));
}

void FInterchangeImportDialogModule::ShutdownModule()
{
	if (ModuleCompleteHandle.IsValid())
	{
		FCoreDelegates::OnAllModuleLoadingPhasesComplete.Remove(ModuleCompleteHandle);
	}

	if (FPropertyEditorModule* PropertyEditorModule = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
	{
		for (FName ClassName : ClassesToUnregisterOnShutdown)
		{
			PropertyEditorModule->UnregisterCustomClassLayout(ClassName);
		}
	}
	ClassesToUnregisterOnShutdown.Empty();
	FInterchangeImportDialogStyle::Shutdown();
}

IMPLEMENT_MODULE(FInterchangeImportDialogModule, InterchangeImportDialog);
