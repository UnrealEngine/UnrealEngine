// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "CoreMinimal.h"

#include "InterchangeEngineLogPrivate.h"
#include "InterchangePresetProjectSettings.h"

#include "Misc/CoreDelegates.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#if WITH_EDITOR
#include "ISettingsCategory.h"
#include "ISettingsContainer.h"
#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#endif

DEFINE_LOG_CATEGORY(LogInterchangeEngine);

/**
 * Implements the Interchange module.
 */
class FInterchangeEngineModule
	: public IModuleInterface
{
public:
	// IModuleInterface interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	virtual bool SupportsDynamicReloading() override
	{
		return false;
	}

	FDelegateHandle ModuleCompleteHandle;

#if WITH_EDITOR
	static void ResetProjectSettingsToDefault();
	static void OnProjectSettingsToDefault();
#endif
};

#if WITH_EDITOR
// Copied from FSettingsSection::ResetDefaults to be able to apply specific logic
// if default values are gathered from BaseEngine.ini
void FInterchangeEngineModule::ResetProjectSettingsToDefault()
{
	static UClass* SettingsClass = UInterchangePresetProjectSettings::StaticClass();

	UInterchangePresetProjectSettings* SettingsObject = GetMutableDefault<UInterchangePresetProjectSettings>();

	const FString ConfigName = SettingsClass->GetConfigName();

	// Remove the section from the standard config
	GConfig->EmptySection(*SettingsClass->GetPathName(), ConfigName);
	GConfig->Flush(false);

	// Reload the same config, leaving the cache with whatever defaults remain for those same values
	FConfigContext::ForceReloadIntoGConfig().Load(*FPaths::GetBaseFilename(ConfigName));

	// Create a temporary default object to get default property values from
	UObject* TempDefaultObject;
	{
		UClass* ParentClass = SettingsClass->GetSuperClass();
		UObject* ParentDefaultObject = nullptr;
		if (ParentClass)
		{
			UObjectForceRegistration(ParentClass);
			ParentDefaultObject = ParentClass->GetDefaultObject();
		}
		TempDefaultObject = StaticAllocateObject(SettingsClass, GetTransientPackage(), NAME_None, RF_ClassDefaultObject);
		ensure(SettingsObject != TempDefaultObject);

		EObjectInitializerOptions InitOptions = EObjectInitializerOptions::None;
		(*SettingsClass->ClassConstructor)(FObjectInitializer(TempDefaultObject, ParentDefaultObject, InitOptions));
		TempDefaultObject->Rename(nullptr, nullptr, REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
	}

	// Copy config property values from the temporary default object back into the actual CDO
	for (const FProperty* Property = SettingsClass->PropertyLink; Property; Property = Property->PropertyLinkNext)
	{
		if (!Property->HasAnyPropertyFlags(CPF_Config | CPF_GlobalConfig))
		{
			continue;
		}

		Property->CopyCompleteValue_InContainer(SettingsObject, TempDefaultObject);
	}

	TempDefaultObject->MarkAsGarbage();
	TempDefaultObject = nullptr;

	// Propagate the changes system-wide
	SettingsObject->ReloadConfig(nullptr, nullptr, UE::LCPF_PropagateToInstances | UE::LCPF_PropagateToChildDefaultObjects);
}

void FInterchangeEngineModule::OnProjectSettingsToDefault()
{
	static FString SectionName("/Script/InterchangeEngine.InterchangePresetProjectSettings");

	// Perform regular reset
	ResetProjectSettingsToDefault();

	// Load <Project>/Config/DefaultEngine.ini
	FConfigFile ProjectEngine;
	ProjectEngine.Read(FPaths::SourceConfigDir() / TEXT("DefaultEngine.ini"));

	// Remove potential duplicates and add potential extensions only if the user does not have saved
	// their default for the current project, Section 'SectionName' is in the project's DefaultEngine.ini
	if (ProjectEngine.FindSection(*SectionName) == nullptr)
	{
		UInterchangePresetProjectSettings* SettingsObject = GetMutableDefault<UInterchangePresetProjectSettings>();

		SettingsObject->PreEditChange(nullptr);

		SettingsObject->PostLoadConfig();

		SettingsObject->PostEditChange();

		// Refresh the UI after the array is final
		SettingsObject->OnSettingsReloaded().Broadcast();
	}
}
#endif

void FInterchangeEngineModule::StartupModule()
{
	ModuleCompleteHandle = FCoreDelegates::OnAllModuleLoadingPhasesComplete.AddLambda(
		[]()
		{
			if (UInterchangePresetProjectSettings* PresetProjectSettings = GetMutableDefault<UInterchangePresetProjectSettings>())
			{
				// Remove potential duplicates and add potential extensions
				PresetProjectSettings->PostLoadConfig();
			}

#if WITH_EDITOR
			// Bypass FSettingsSection::ResetDefaults's default behavior which only reload settings from BaseEngine.ini
			if (UInterchangePresetProjectSettings* PresetProjectSettings = GetMutableDefault<UInterchangePresetProjectSettings>())
			{
				if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
				{
					if (TSharedPtr<ISettingsContainer> SettingsContainer = SettingsModule->GetContainer(PresetProjectSettings->GetContainerName()))
					{
						if (TSharedPtr<ISettingsCategory> SettingsCategory = SettingsContainer->GetCategory(PresetProjectSettings->GetCategoryName()))
						{
							if (TSharedPtr<ISettingsSection> Section = SettingsCategory->GetSection(PresetProjectSettings->GetSectionName()))
							{
								Section->OnResetDefaults().BindLambda([]()
									{
										FInterchangeEngineModule::OnProjectSettingsToDefault();
										return true;
									});
							}
						}
					}
				}
			}
#endif
		});

}

void FInterchangeEngineModule::ShutdownModule()
{
	if (ModuleCompleteHandle.IsValid())
	{
		FCoreDelegates::OnAllModuleLoadingPhasesComplete.Remove(ModuleCompleteHandle);
	}
}

IMPLEMENT_MODULE(FInterchangeEngineModule, InterchangeEngine);
