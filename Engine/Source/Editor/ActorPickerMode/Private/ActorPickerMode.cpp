// Copyright Epic Games, Inc. All Rights Reserved.

#include "ActorPickerMode.h"
#include "Modules/ModuleManager.h"
#include "EditorModeRegistry.h"
#include "EditorModeManager.h"
#include "EditorModes.h"
#include "EditorModeActorPicker.h" 
#include "Framework/Application/SlateApplication.h"
#include "LevelEditor.h"

IMPLEMENT_MODULE( FActorPickerModeModule, ActorPickerMode );

void FActorPickerModeModule::StartupModule()
{
	// Ensure the level editor module is loaded for grabbing the mode manager later
	FModuleManager::Get().LoadModuleChecked("LevelEditor");
	FEditorModeRegistry::Get().RegisterMode<FEdModeActorPicker>(FBuiltinEditorModes::EM_ActorPicker);

	IActorPickerMode::Set(this);

	if (FSlateApplication::IsInitialized())
	{
		OnApplicationDeactivatedHandle = FSlateApplication::Get().OnApplicationActivationStateChanged().Add(TDelegate<void(const bool)>::CreateRaw(this, &FActorPickerModeModule::OnApplicationDeactivated));
	}
}

void FActorPickerModeModule::ShutdownModule()
{
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(OnApplicationDeactivatedHandle);
		OnApplicationDeactivatedHandle.Reset();
	}

	IActorPickerMode::Set(nullptr);

	FEditorModeRegistry::Get().UnregisterMode(FBuiltinEditorModes::EM_ActorPicker);
}

FEdModeActorPicker* FActorPickerModeModule::ActivatePickerMode() const
{
	if (FEditorModeTools* ModeTools = GetLevelEditorModeManager())
	{
		ModeTools->ActivateMode(FBuiltinEditorModes::EM_ActorPicker);
		FEdModeActorPicker* Mode = ModeTools->GetActiveModeTyped<FEdModeActorPicker>(FBuiltinEditorModes::EM_ActorPicker);
		ensure(Mode);
		return Mode;
	}
	return nullptr;
}

void FActorPickerModeModule::BeginActorPickingMode(FOnGetAllowedClasses InOnGetAllowedClasses, FOnShouldFilterActor InOnShouldFilterActor, FOnActorSelected InOnActorSelected) const
{
	if (FEdModeActorPicker* Mode = ActivatePickerMode())
	{
		// Picking actors and picking elements are mutually exclusive: replace any element pick in progress (its callback would take priority).
		Mode->OnElementSelected.Unbind();
		Mode->OnActorSelected = InOnActorSelected;
		Mode->OnGetAllowedClasses = InOnGetAllowedClasses;
		Mode->OnShouldFilterActor = InOnShouldFilterActor;
	}
}

void FActorPickerModeModule::BeginElementPickingMode(FOnElementSelected InOnElementSelected) const
{
	if (FEdModeActorPicker* Mode = ActivatePickerMode())
	{
		// Cancels any actor pick in progress, as IActorPickerMode documents: release its callback and drop its filters, which would otherwise still apply to hovered actors.
		Mode->OnActorSelected.Unbind();
		Mode->OnGetAllowedClasses.Unbind();
		Mode->OnShouldFilterActor.Unbind();
		Mode->OnElementSelected = InOnElementSelected;
	}
}

void FActorPickerModeModule::OnApplicationDeactivated(const bool IsActive) const
{
	if (!IsActive) 
	{ 
		EndActorPickingMode();
	}
}

void FActorPickerModeModule::EndActorPickingMode() const
{
	if (FEditorModeTools* ModeTools = GetLevelEditorModeManager())
	{
		ModeTools->DeactivateMode(FBuiltinEditorModes::EM_ActorPicker);
	}
}

bool FActorPickerModeModule::IsInActorPickingMode() const
{
	if (FEditorModeTools* ModeTools = GetLevelEditorModeManager())
	{
		return ModeTools->IsModeActive(FBuiltinEditorModes::EM_ActorPicker);
	}
	return false;
}

FEditorModeTools* FActorPickerModeModule::GetLevelEditorModeManager()
{
	FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
	TSharedPtr<ILevelEditor> FirstLevelEditor = LevelEditorModule.GetFirstLevelEditor();
	if (FirstLevelEditor.IsValid())
	{
		return &FirstLevelEditor->GetEditorModeManager();
	}

	return nullptr;
}
