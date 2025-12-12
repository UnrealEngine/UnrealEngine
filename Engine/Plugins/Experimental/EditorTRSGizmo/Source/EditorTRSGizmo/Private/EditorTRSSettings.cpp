// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorTRSSettings.h"

#include "Editor.h"
#include "EditorInteractiveGizmoManager.h"
#include "EditorInteractiveGizmoSubsystem.h"
#include "TransformGizmoEditorSettings.h"
#include "EditorGizmos/EditorTransformGizmoBuilder.h"
#include "EditorGizmos/EditorTRSGizmoBuilder.h"

UEditorTRSSettings::UEditorTRSSettings()
{
	GetMutableDefault<UTransformGizmoEditorSettings>()->OnSettingChanged().AddUObject(this, &UEditorTRSSettings::OnTransformSettingChanged);
}

void UEditorTRSSettings::PostInitProperties()
{
	Super::PostInitProperties();

	// Freeze Camera CVar
	{
		constexpr const TCHAR* CVarName = TEXT("Gizmos.FreezeView");
		if (IConsoleVariable* FoundCVar = IConsoleManager::Get().FindConsoleVariable(CVarName, false))
		{
			FoundCVar->Set(Debug.bFreezeCamera);
		}
	}

	// Debug Toggle CVar
	{
		constexpr const TCHAR* CVarName = TEXT("Gizmos.DebugDraw");
		if (IConsoleVariable* FoundCVar = IConsoleManager::Get().FindConsoleVariable(CVarName, false))
		{
			FoundCVar->Set(Debug.bDrawDebug);
			FoundCVar->OnChangedDelegate().AddWeakLambda(this, [WeakThis = MakeWeakObjectPtr(this)](IConsoleVariable* InCVar)
			{
				if (WeakThis.IsValid())
				{
					WeakThis->Debug.bDrawDebug = InCVar->GetBool();
					WeakThis->SaveConfig();
				}
			});
		}
	}
}

void UEditorTRSSettings::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// We specifically intercept some properties here to modify corresponding externals (ie. cvars)
	const FName PropertyName = PropertyChangedEvent.Property ? PropertyChangedEvent.Property->GetFName() : NAME_None;
	if (PropertyName == GET_MEMBER_NAME_CHECKED(FGizmoDebugSettings, bFreezeCamera))
	{
		constexpr const TCHAR* CVarName = TEXT("Gizmos.FreezeView");
		if (IConsoleVariable* FoundCVar = IConsoleManager::Get().FindConsoleVariable(CVarName, false))
		{
			FoundCVar->Set(Debug.bFreezeCamera);
		}
	}

	// This is a catch all - more than just the given parameters are applied below
	const UTransformGizmoEditorSettings* Settings = GetDefault<UTransformGizmoEditorSettings>();
	UEditorInteractiveGizmoManager::OnGizmosParametersChangedDelegate().Broadcast(Settings->GizmosParameters);
}

void UEditorTRSSettings::OnTransformSettingChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent)
{
}

void UEditorTRSEditorSettings::SetEnableExperimentalGizmo58(bool bInEnable)
{
	if (bEnableExperimentalGizmo58 != bInEnable)
	{
		bEnableExperimentalGizmo58 = bInEnable;
		OnToggleExperimentalGizmoInternal();
	}
}

void UEditorTRSEditorSettings::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.Property
		&& PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UEditorTRSEditorSettings, bEnableExperimentalGizmo58))
	{
		OnToggleExperimentalGizmoInternal();
	}
}

void UEditorTRSEditorSettings::OnToggleExperimentalGizmoInternal()
{
	static bool bInitialUseExperimentalGizmo = false;
	
	UTransformGizmoEditorSettings* Settings = GetMutableDefault<UTransformGizmoEditorSettings>();
	
	if (bEnableExperimentalGizmo58)
	{
		bInitialUseExperimentalGizmo = GetDefault<UTransformGizmoEditorSettings>()->bUseExperimentalGizmo;
		// Send a disable message to remove any existing gizmos
		Settings->SetUseExperimentalGizmo(false);
		// Re-enable experimental gizmos
		Settings->SetUseExperimentalGizmo(true);
	}
	else
	{
		// Send a disable message to remove any existing gizmos
		Settings->SetUseExperimentalGizmo(false);
		// Restore the previous value
		Settings->SetUseExperimentalGizmo(bInitialUseExperimentalGizmo);
	}
}
