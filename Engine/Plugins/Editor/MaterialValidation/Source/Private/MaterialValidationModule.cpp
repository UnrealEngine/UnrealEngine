// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialValidationModule.h"

#include "Editor.h"
#include "EditorValidatorSubsystem.h"
#include "MaterialValidationConfig.h"
#include "MaterialValidators.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"

DEFINE_LOG_CATEGORY(LogMaterialValidation);

void FMaterialValidationModule::StartupModule()
{
	if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
	{
		FPropertyEditorModule& Module = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		Module.RegisterCustomClassLayout(
			UDataValidationSettings::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FDataValidationSettingsCustomization::MakeInstance));
	}

	// We defer the parts of startup that depend on GEditor until after Editor Init.
	// Alternatively we could use the PostEngineInit LoadingPhase for this module.
	// But if we change the LoadingPhase we will need to use 2 modules for this plugin, because the Commandlet must be registered in LoadingPhase Default.
	FEditorDelegates::OnEditorInitialized.AddRaw(this, &FMaterialValidationModule::OnEditorInitialized);
	FEditorDelegates::OnEditorPreExit.AddRaw(this, &FMaterialValidationModule::OnEditorPreExit);
}

void FMaterialValidationModule::OnEditorInitialized(double Duration)
{
	if (GEditor != nullptr)
	{
		if (UMaterialEditorValidationSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMaterialEditorValidationSubsystem>())
		{
			UMaterialEditorValidator_Permutation* Obj = NewObject<UMaterialEditorValidator_Permutation>();
			Subsystem->AddValidator(Obj);
			MaterialEditorValidator = Obj;
		}

		if (UEditorValidatorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UEditorValidatorSubsystem>())
		{
			UEditorValidator_MaterialPermutation* Obj = NewObject<UEditorValidator_MaterialPermutation>();
			Subsystem->AddValidator(Obj);
			EditorValidator = Obj;
		}
	}
}

void FMaterialValidationModule::OnEditorPreExit()
{
	if (GEditor != nullptr)
	{
		if (UMaterialEditorValidationSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMaterialEditorValidationSubsystem>())
		{
			if (MaterialEditorValidator.IsValid())
			{
				Subsystem->RemoveValidator(MaterialEditorValidator.Get());
			}
		}

		if (UEditorValidatorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UEditorValidatorSubsystem>())
		{
			if (EditorValidator.IsValid())
			{
				Subsystem->RemoveValidator(EditorValidator.Get());
			}
		}
	}
}

void FMaterialValidationModule::ShutdownModule()
{
	if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
	{
		FPropertyEditorModule& Module = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		Module.UnregisterCustomClassLayout(UDataValidationSettings::StaticClass()->GetFName());
	}

	FEditorDelegates::OnEditorInitialized.RemoveAll(this);
	FEditorDelegates::OnEditorPreExit.RemoveAll(this);
}

IMPLEMENT_MODULE(FMaterialValidationModule, MaterialValidation)
