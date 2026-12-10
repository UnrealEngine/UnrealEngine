// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		if (ensure(Mode))
		{
			// ActivateMode returns without exiting an already active mode, so a session that is still running is ended
			// here, both to tell it and so OnTrySelectActor cannot route through its delegates.
			Mode->NotifyPickingCancelled();
			ensureMsgf(!Mode->OnElementSelected.IsBound() && !Mode->OnActorSelected.IsBound(),
				TEXT("Starting a picking session from inside a picking callback is not supported: the session being started here would overwrite it."));

			if (!ModeTools->IsModeActive(FBuiltinEditorModes::EM_ActorPicker))
			{
				// The cancelled callback ended the picker, which leaves the mode pending a deferred Exit that would cancel the
				// session being started. Reactivating takes the mode out of that state without running Enter again.
				ModeTools->ActivateMode(FBuiltinEditorModes::EM_ActorPicker);
				Mode = ModeTools->GetActiveModeTyped<FEdModeActorPicker>(FBuiltinEditorModes::EM_ActorPicker);
			}
		}
		return Mode;
	}
	return nullptr;
}

void FActorPickerModeModule::BeginActorPickingMode(FOnGetAllowedClasses InOnGetAllowedClasses, FOnShouldFilterActor InOnShouldFilterActor, FOnActorSelected InOnActorSelected) const
{
	if (FEdModeActorPicker* Mode = ActivatePickerMode())
	{
		Mode->OnActorSelected = InOnActorSelected;
		Mode->OnGetAllowedClasses = InOnGetAllowedClasses;
		Mode->OnShouldFilterActor = InOnShouldFilterActor;
	}
}

void FActorPickerModeModule::BeginElementPickingMode(FOnShouldFilterElement InOnShouldFilterElement, FOnElementSelected InOnElementSelected) const
{
	if (FEdModeActorPicker* Mode = ActivatePickerMode())
	{
		Mode->OnShouldFilterElement = MoveTemp(InOnShouldFilterElement);
		Mode->OnElementSelected = MoveTemp(InOnElementSelected);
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
