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
			UMaterialEditorValidatorBase* Validator = NewObject<UMaterialEditorValidator_Permutation>();
			Subsystem->AddValidator(Validator);
			MaterialEditorValidators.Add(Validator);
		}

		if (UEditorValidatorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UEditorValidatorSubsystem>())
		{
			UEditorValidatorBase* ValidatorMaterialInstance = NewObject<UEditorValidator_MaterialInstancePermutation>();
			Subsystem->AddValidator(ValidatorMaterialInstance);
			EditorValidators.Add(ValidatorMaterialInstance);

			UEditorValidatorBase* ValidatorMaterial = NewObject<UEditorValidator_MaterialPermutation>();
			Subsystem->AddValidator(ValidatorMaterial);
			EditorValidators.Add(ValidatorMaterial);
		}
	}
}

void FMaterialValidationModule::OnEditorPreExit()
{
	if (GEditor != nullptr)
	{
		if (UMaterialEditorValidationSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMaterialEditorValidationSubsystem>())
		{
			for (TWeakObjectPtr<UMaterialEditorValidatorBase>& Validator : MaterialEditorValidators)
			{
				if (Validator.IsValid())
				{
					Subsystem->RemoveValidator(Validator.Get());
				}
			}
		}

		if (UEditorValidatorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UEditorValidatorSubsystem>())
		{
			for (TWeakObjectPtr<UEditorValidatorBase>& Validator : EditorValidators)
			{
				if (Validator.IsValid())
				{
					Subsystem->RemoveValidator(Validator.Get());
				}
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
