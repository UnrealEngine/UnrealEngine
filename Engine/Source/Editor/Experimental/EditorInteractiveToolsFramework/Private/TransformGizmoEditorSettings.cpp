// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TransformGizmoEditorSettings.h"
#include "EditorInteractionEditorContext.h"
#include "EditorInteractiveGizmoManager.h"
#include "Engine/Engine.h"
#include "Misc/CoreDelegates.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TransformGizmoEditorSettings)

UTransformGizmoEditorSettings::UTransformGizmoEditorSettings(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// ULevelEditorViewportSettings is reached through IEditorInteractionEditorAccess, which UnrealEd installs
	// during UEditorEngine::Init() — i.e. before FCoreDelegates PostEngineInit broadcasts. This CDO is
	// constructed earlier (config/CDO creation), so the initial sync + change subscription are deferred to
	// PostEngineInit (mirroring the module's own guard); subscribing here would run before the provider exists
	// and silently drop the subscription and initial sync.
	if (GEngine && GEngine->IsInitialized())
	{
		RegisterLevelEditorSettingsSync();
	}
	else
	{
		FCoreDelegates::GetOnPostEngineInit().AddUObject(this, &UTransformGizmoEditorSettings::RegisterLevelEditorSettingsSync);
	}
}

void UTransformGizmoEditorSettings::PostInitProperties()
{
	Super::PostInitProperties();
	
	// Freeze Camera CVar
	{
		constexpr const TCHAR* CVarName = TEXT("Gizmos.FreezeView");
		if (IConsoleVariable* FoundCVar = IConsoleManager::Get().FindConsoleVariable(CVarName, false))
		{
			FoundCVar->Set(GizmosParameters.Debug.bFreezeCamera);
		}
	}

	// Debug Toggle CVar
	{
		constexpr const TCHAR* CVarName = TEXT("Gizmos.DebugDraw");
		if (IConsoleVariable* FoundCVar = IConsoleManager::Get().FindConsoleVariable(CVarName, false))
		{
			FoundCVar->Set(GizmosParameters.Debug.bDrawDebug);
			FoundCVar->OnChangedDelegate().AddWeakLambda(this, [WeakThis = MakeWeakObjectPtr(this)](IConsoleVariable* InCVar)
			{
				if (WeakThis.IsValid())
				{
					WeakThis->GizmosParameters.Debug.bDrawDebug = InCVar->GetBool();
					WeakThis->SaveConfig();
				}
			});
		}
	}
}

#if WITH_EDITOR
void UTransformGizmoEditorSettings::PostEditChangeChainProperty(FPropertyChangedChainEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeChainProperty(InPropertyChangedEvent);

	if (InPropertyChangedEvent.PropertyChain.GetHead())
	{
		if (const FProperty* const Property = InPropertyChangedEvent.PropertyChain.GetHead()->GetValue())
		{
			const FName ChangedPropertyName = Property->GetFName();
			static const FName GizmosParametersName = GET_MEMBER_NAME_CHECKED(UTransformGizmoEditorSettings, GizmosParameters);

			if (GizmosParametersName == ChangedPropertyName)
			{
				// Sync FreezeView CVar when debug settings change
				if (const FEditPropertyChain& Chain = InPropertyChangedEvent.PropertyChain;
					Chain.Num() >= 2)
				{
					static const FName FreezeCameraName = GET_MEMBER_NAME_CHECKED(FGizmoDebugSettings, bFreezeCamera);
					if (const FProperty* LeafProperty = Chain.GetTail()->GetValue();
						LeafProperty && LeafProperty->GetFName() == FreezeCameraName)
					{
						constexpr const TCHAR* CVarName = TEXT("Gizmos.FreezeView");
						if (IConsoleVariable* FoundCVar = IConsoleManager::Get().FindConsoleVariable(CVarName, false))
						{
							FoundCVar->Set(GizmosParameters.Debug.bFreezeCamera);
						}
					}
				}

				BroadcastGizmosParametersChange();
			}
		}
	}
}

void UTransformGizmoEditorSettings::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	static const FName UseExperimentalGizmoName = GET_MEMBER_NAME_CHECKED(UTransformGizmoEditorSettings, bUseExperimentalGizmo);
	static const FName UseEditorTRSGizmoName = GET_MEMBER_NAME_CHECKED(UTransformGizmoEditorSettings, bUseEditorTRSGizmo);
	static const FName EnableArcballRotateName = GET_MEMBER_NAME_CHECKED(UTransformGizmoEditorSettings, bEnableArcballRotate);
	static const FName EnableScreenRotateName = GET_MEMBER_NAME_CHECKED(UTransformGizmoEditorSettings, bEnableScreenRotate);
	static const FName EnableAxisDrawingName = GET_MEMBER_NAME_CHECKED(UTransformGizmoEditorSettings, bEnableAxisDrawing);
	static const FName EnableCombinedTranslateRotateName = GET_MEMBER_NAME_CHECKED(UTransformGizmoEditorSettings, bEnableCombinedTranslateRotate);

	if (!InPropertyChangedEvent.Property)
	{
		BroadcastGizmosParametersChange();
		return;
	}

	const FName ChangedPropertyName = InPropertyChangedEvent.Property->GetFName();

	if (ChangedPropertyName == UseExperimentalGizmoName)
	{
		BroadcastNewTRSGizmoChange();
	}
	else if (ChangedPropertyName == UseEditorTRSGizmoName)
	{
		// Force gizmo rebuild by cycling experimental gizmos off/on.
		// This tears down existing gizmos and recreates them with the new builder path.
		const bool bWasUsingExperimental = bUseExperimentalGizmo;
		SetUseExperimentalGizmo(false);
		SetUseExperimentalGizmo(bWasUsingExperimental);
	}
	else if (ChangedPropertyName == EnableArcballRotateName)
	{
		IEditorInteractionEditorAccess::GetChecked()->SetAllowArcballRotate(bEnableArcballRotate);
	}
	else if (ChangedPropertyName == EnableScreenRotateName)
	{
		IEditorInteractionEditorAccess::GetChecked()->SetAllowScreenRotate(bEnableScreenRotate);
	}
	else if (ChangedPropertyName == EnableAxisDrawingName)
	{
		IEditorInteractionEditorAccess::GetChecked()->SetAllowEditWidgetAxisDisplay(bEnableAxisDrawing);
	}
	else if (ChangedPropertyName == EnableCombinedTranslateRotateName)
	{
		IEditorInteractionEditorAccess* const EditorAccess = IEditorInteractionEditorAccess::GetChecked();
		EditorAccess->SetAllowTranslateRotateZWidget(bEnableCombinedTranslateRotate);

		// Mirror behavior in ULevelEditorViewportSettings::PostEditChangeProperty() for responding to this property
		if (bEnableCombinedTranslateRotate)
		{
			// The combined gizmo only works with the legacy gizmo stack
			UEditorInteractiveGizmoManager::SetTransformGizmoVersion(0);
			EditorAccess->SetLevelEditorWidgetMode(UE::Widget::WM_TranslateRotateZ);
		}
		else if (EditorAccess->GetLevelEditorWidgetMode() == UE::Widget::WM_TranslateRotateZ)
		{
			EditorAccess->SetLevelEditorWidgetMode(UE::Widget::WM_Translate);
		}
		EditorAccess->SaveViewportSettingsConfig();
	}
}


void UTransformGizmoEditorSettings::PostReloadConfig(FProperty* PropertyThatWasLoaded)
{
	Super::PostReloadConfig(PropertyThatWasLoaded);

	SyncFromLevelEditorSettings();

	BroadcastNewTRSGizmoChange();
	BroadcastGizmosParametersChange();

	if (IEditorInteractionEditorAccess* const EditorAccess = IEditorInteractionEditorAccess::Get())
	{
		EditorAccess->RedrawAllViewports();
	}
}
#endif // WITH_EDITOR

void UTransformGizmoEditorSettings::SetUseExperimentalGizmo(bool bInUseExperimentalGizmo)
{
	if (bUseExperimentalGizmo != bInUseExperimentalGizmo)
	{
		bUseExperimentalGizmo = bInUseExperimentalGizmo;
		SaveConfig();

		BroadcastNewTRSGizmoChange();

		if (IEditorInteractionEditorAccess* const EditorAccess = IEditorInteractionEditorAccess::Get())
		{
			EditorAccess->RedrawAllViewports();
		}
	}
}

void UTransformGizmoEditorSettings::SetUseNewTRSGizmo(bool bInUseNewTRSGizmo)
{
	if (bInUseNewTRSGizmo != bUseEditorTRSGizmo)
	{
		bUseEditorTRSGizmo = bInUseNewTRSGizmo;
		SaveConfig();

		BroadcastNewTRSGizmoChange();

		if (IEditorInteractionEditorAccess* const EditorAccess = IEditorInteractionEditorAccess::Get())
		{
			EditorAccess->RedrawAllViewports();
		}
	}
}

bool UTransformGizmoEditorSettings::UsesLegacyGizmo() const
{
	return !(UsesExperimentalGizmo() || UsesNewTRSGizmo());
}

bool UTransformGizmoEditorSettings::UsesExperimentalGizmo() const
{
	return bUseExperimentalGizmo;
}

bool UTransformGizmoEditorSettings::UsesNewTRSGizmo() const
{
	return bUseEditorTRSGizmo;
}

void UTransformGizmoEditorSettings::SetGizmosParameters(const FGizmosParameters& InGizmosParameters)
{
	GizmosParameters = InGizmosParameters;
	SaveConfig();

	BroadcastGizmosParametersChange();
}

void UTransformGizmoEditorSettings::SetTransformGizmoSize(float InTransformGizmoSize)
{
	if (TransformGizmoSize != InTransformGizmoSize)
	{
		TransformGizmoSize = InTransformGizmoSize;

		// Fire off BroadcastGizmosParametersChange 
		BroadcastGizmosParametersChange();

		SaveConfig();

		if (IEditorInteractionEditorAccess* const EditorAccess = IEditorInteractionEditorAccess::Get())
		{
			EditorAccess->RedrawAllViewports();
		}
	}
}

void UTransformGizmoEditorSettings::SetTransformGizmoAxisMultiplier(float InAxisMultiplier, bool bInteractive)
{
	if (GizmosParameters.Style.AxisSizeMultiplier != InAxisMultiplier)
	{
		GizmosParameters.Style.AxisSizeMultiplier = InAxisMultiplier;
		BroadcastGizmosParametersChange();
		if (IEditorInteractionEditorAccess* const EditorAccess = IEditorInteractionEditorAccess::Get())
		{
			EditorAccess->RedrawAllViewports();
		}
	}

	// Always save when non-interactive
	if (!bInteractive)
	{
		SaveConfig();
	}
}

float UTransformGizmoEditorSettings::GetTransformGizmoAxisMultiplier() const
{
	return GizmosParameters.Style.AxisSizeMultiplier;
}

void UTransformGizmoEditorSettings::BroadcastNewTRSGizmoChange() const
{
	UEditorInteractiveGizmoManager::OnUsesNewTRSGizmosChangedDelegate().Broadcast(!UsesLegacyGizmo());
}

void UTransformGizmoEditorSettings::BroadcastGizmosParametersChange() const
{
	UEditorInteractiveGizmoManager::OnGizmosParametersChangedDelegate().Broadcast(GizmosParameters);
}

void UTransformGizmoEditorSettings::SyncFromLevelEditorSettings()
{
	if (IEditorInteractionEditorAccess* const EditorAccess = IEditorInteractionEditorAccess::Get())
	{
		bEnableArcballRotate = EditorAccess->GetAllowArcballRotate();
		bEnableScreenRotate = EditorAccess->GetAllowScreenRotate();
		bEnableAxisDrawing = EditorAccess->GetAllowEditWidgetAxisDisplay();
		bEnableCombinedTranslateRotate = EditorAccess->GetAllowTranslateRotateZWidget();
	}
}

void UTransformGizmoEditorSettings::RegisterLevelEditorSettingsSync()
{
	IEditorInteractionEditorAccess* const EditorAccess = IEditorInteractionEditorAccess::Get();
	if (!EditorAccess || ViewportSettingsChangedHandle.IsValid())
	{
		return;
	}

	// Registration-time initial sync (replaces the former CDO-ctor sync).
	SyncFromLevelEditorSettings();

	ViewportSettingsChangedHandle = EditorAccess->RegisterViewportSettingsChangedHandler(
		[WeakThis = MakeWeakObjectPtr(this)](int32 InChangeId)
		{
			if (UTransformGizmoEditorSettings* const Strong = WeakThis.Get())
			{
				Strong->OnLegacySettingChanged(InChangeId);
			}
		});
}

void UTransformGizmoEditorSettings::BeginDestroy()
{
	if (ViewportSettingsChangedHandle.IsValid())
	{
		// Provider may already be unregistered during editor exit (PreExit) — tolerate its absence.
		if (IEditorInteractionEditorAccess* const EditorAccess = IEditorInteractionEditorAccess::Get())
		{
			EditorAccess->UnregisterViewportSettingsChangedHandler(ViewportSettingsChangedHandle);
		}
		ViewportSettingsChangedHandle.Reset();
	}

	Super::BeginDestroy();
}

void UTransformGizmoEditorSettings::OnLegacySettingChanged(int32 InChangeId)
{
	IEditorInteractionEditorAccess* const EditorAccess = IEditorInteractionEditorAccess::Get();
	if (!EditorAccess)
	{
		return;
	}

	switch (static_cast<IEditorInteractionEditorAccess::EViewportSettingChange>(InChangeId))
	{
	case IEditorInteractionEditorAccess::EViewportSettingChange::AllowArcballRotate:
		bEnableArcballRotate = EditorAccess->GetAllowArcballRotate();
		break;

	case IEditorInteractionEditorAccess::EViewportSettingChange::AllowScreenRotate:
		bEnableScreenRotate = EditorAccess->GetAllowScreenRotate();
		break;

	case IEditorInteractionEditorAccess::EViewportSettingChange::AllowEditWidgetAxisDisplay:
		bEnableAxisDrawing = EditorAccess->GetAllowEditWidgetAxisDisplay();
		break;

	case IEditorInteractionEditorAccess::EViewportSettingChange::AllowTranslateRotateZWidget:
		bEnableCombinedTranslateRotate = EditorAccess->GetAllowTranslateRotateZWidget();

		// The combined translate/rotate widget is a legacy-gizmo feature. Enabling it should disable the new gizmo stack.
		if (bEnableCombinedTranslateRotate)
		{
			UEditorInteractiveGizmoManager::SetTransformGizmoVersion(0);
		}
		break;
	}
}
