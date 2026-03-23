// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorTRSGizmoPresets.h"

#include "CoreGlobals.h"
#include "Editor.h"
#include "EditorInteractiveGizmoManager.h"
#include "EditorInteractiveGizmoSubsystem.h"
#include "ScopedTransaction.h"
#include "TransformGizmoEditorSettings.h"

#define LOCTEXT_NAMESPACE "EditorTRSGizmoPresets"

class UTransformGizmoEditorSettings;

const TArray<FTransformGizmoPreset>& FTransformGizmoPreset::GetBuiltInPresets()
{
	static TArray<FTransformGizmoPreset> BuiltInPresets;
	if (BuiltInPresets.IsEmpty())
	{
		FTransformGizmoPreset DefaultPreset(
			TEXT("Default"),
			LOCTEXT("PresetDefaultDisplayName", "Default"),
			LOCTEXT("PresetDefaultToolTip", "The default settings for the transform gizmo."));
		{
			DefaultPreset.bDragDuplicateOnRotation = false;
			DefaultPreset.bIncludeExplicitRotation = false;
			DefaultPreset.bUniformIndirectScale = false;
			DefaultPreset.bPersistHandleSelection = false;
			DefaultPreset.bSequentialIndirectAxesButtons = false;
			DefaultPreset.bAdditiveIndirectAxes = false;
			DefaultPreset.RotateMode = EAxisRotateMode::ScreenArc;
			DefaultPreset.ScaleType = EGizmoTransformScaleType::PercentageBased;
		}

		FTransformGizmoPreset ClassicPreset(
			TEXT("Classic"),
			LOCTEXT("PresetUELegacyDisplayName", "UE Classic"),
			LOCTEXT("PresetUELegacyToolTip", "Unreal Classic settings for the transform gizmo, similar to the original UE editor behavior."));
		{
			ClassicPreset.bDragDuplicateOnRotation = true;
			ClassicPreset.bIncludeExplicitRotation = false;
			ClassicPreset.bUniformIndirectScale = true;
			ClassicPreset.bPersistHandleSelection = false;
			ClassicPreset.bSequentialIndirectAxesButtons = false;
			ClassicPreset.bAdditiveIndirectAxes = false;
			ClassicPreset.RotateMode = EAxisRotateMode::Pull;
			ClassicPreset.ScaleType = EGizmoTransformScaleType::PercentageBased;
		}

		FTransformGizmoPreset MayaPreset(
			TEXT("Maya"),
			LOCTEXT("PresetMayaDisplayName", "Maya-Style Interaction"),
			LOCTEXT("PresetMayaToolTip", "Settings for the transform gizmo that mimic the behavior of Maya."));
		{
			MayaPreset.bDragDuplicateOnRotation = false;
			MayaPreset.bIncludeExplicitRotation = true;
			MayaPreset.bUniformIndirectScale = false;
			MayaPreset.bPersistHandleSelection = true;
			MayaPreset.bSequentialIndirectAxesButtons = true;
			MayaPreset.bAdditiveIndirectAxes = false;
			MayaPreset.RotateMode = EAxisRotateMode::ScreenArc;
			MayaPreset.ScaleType = EGizmoTransformScaleType::PercentageBased;
		}

		BuiltInPresets.Emplace(DefaultPreset);
		BuiltInPresets.Emplace(ClassicPreset);
		BuiltInPresets.Emplace(MayaPreset);
	}

	return BuiltInPresets;
}

const FTransformGizmoPreset* FTransformGizmoPreset::FindPresetByName(FName InName)
{
	const TArray<FTransformGizmoPreset>& Presets = GetBuiltInPresets();
	return Presets.FindByPredicate([InName](const FTransformGizmoPreset& P) { return P.Name == InName; });
}

FText FTransformGizmoPreset::BuildDescription() const
{
	const FText CheckedText = FText::FromString(TEXT("✔"));
	const FText UncheckedText = FText::FromString(TEXT("✘"));

	return FText::Format(
		LOCTEXT("PresetDescriptionFormat",
			"Rotate Mode: {0}\n"
			"Additive Indirect Manipulation: {1}\n"
			"Sequential Indirect Axes Buttons: {2}\n"
			"Indirect Scale is always Uniform: {3}\n"
			"Persist Handle Selection: {4}\n"
			"Include Explicit Rotation: {5}\n"
			"Drag Duplicate on Rotation: {6}\n"
			"Scale Type: {7}"),
		RotateMode == EAxisRotateMode::Pull 
		? LOCTEXT("RotateModePull", "Pull") 
		: RotateMode == EAxisRotateMode::Arc 
		? LOCTEXT("RotateModeArc", "Arc")
		: LOCTEXT("RotateModeScreenArc", "Screen Arc"),
		bAdditiveIndirectAxes ? CheckedText : UncheckedText,
		bSequentialIndirectAxesButtons ? CheckedText : UncheckedText,
		bUniformIndirectScale ? CheckedText : UncheckedText,
		bPersistHandleSelection ? CheckedText : UncheckedText,
		bIncludeExplicitRotation ? CheckedText : UncheckedText,
		bDragDuplicateOnRotation ? CheckedText : UncheckedText,
		ScaleType == EGizmoTransformScaleType::PercentageBased ? LOCTEXT("ScaleTypePercentageBased", "Percentage Based") : LOCTEXT("ScaleTypeDefault", "Default"));
}

namespace UE::Editor::InteractiveToolsFramework
{
	bool FTransformGizmoPresetAccessor::CurrentSettingsMatchPreset(const FTransformGizmoPreset& InPreset) const
	{
		return GetDragDuplicateOnRotation() == InPreset.bDragDuplicateOnRotation
			&& GetIncludeExplicitRotation() == InPreset.bIncludeExplicitRotation
			&& GetUniformIndirectScale() == InPreset.bUniformIndirectScale
			&& GetPersistHandleSelection() == InPreset.bPersistHandleSelection
			&& GetSequentialIndirectAxesButtons() == InPreset.bSequentialIndirectAxesButtons
			&& GetAdditiveIndirectAxes() == InPreset.bAdditiveIndirectAxes
			&& GetRotateMode() == InPreset.RotateMode
			&& GetScaleType() == InPreset.ScaleType;
	}

	void FTransformGizmoPresetAccessor::ApplyPreset(const FTransformGizmoPreset& InPreset) const
	{
		FScopedTransaction Transaction(LOCTEXT("ApplyGizmoPreset", "Apply Transform Gizmo Preset"));

		SetDragDuplicateOnRotation(InPreset.bDragDuplicateOnRotation);
		SetIncludeExplicitRotation(InPreset.bIncludeExplicitRotation);
		SetUniformIndirectScale(InPreset.bUniformIndirectScale);
		SetPersistHandleSelection(InPreset.bPersistHandleSelection);
		SetSequentialIndirectAxesButtons(InPreset.bSequentialIndirectAxesButtons);
		SetAdditiveIndirectAxes(InPreset.bAdditiveIndirectAxes);
		SetRotateMode(InPreset.RotateMode);
		SetScaleType(InPreset.ScaleType);
	}

	bool FTransformGizmoPresetAccessor::GetDragDuplicateOnRotation() const
	{
		const UTransformGizmoEditorSettings* Settings = GetDefault<UTransformGizmoEditorSettings>();
		return Settings->GizmosParameters.bDragDuplicateOnRotation;
	}

	void FTransformGizmoPresetAccessor::SetDragDuplicateOnRotation(bool bInValue) const
	{
		UTransformGizmoEditorSettings* Settings = GetMutableDefault<UTransformGizmoEditorSettings>();
		Settings->GizmosParameters.bDragDuplicateOnRotation = bInValue;

		BroadcastPropertyChanged<UTransformGizmoEditorSettings>(Settings, "GizmosParameters");
	}

	bool FTransformGizmoPresetAccessor::GetIncludeExplicitRotation() const
	{
		const UTransformGizmoEditorSettings* Settings = GetDefault<UTransformGizmoEditorSettings>();
		return Settings->GizmosParameters.bEnableExplicit;
	}

	void FTransformGizmoPresetAccessor::SetIncludeExplicitRotation(bool bInValue) const
	{
		UTransformGizmoEditorSettings* Settings = GetMutableDefault<UTransformGizmoEditorSettings>();
		Settings->GizmosParameters.bEnableExplicit = bInValue;

		BroadcastPropertyChanged<UTransformGizmoEditorSettings>(Settings, "GizmosParameters");
	}

	bool FTransformGizmoPresetAccessor::GetUniformIndirectScale() const
	{
		const UTransformGizmoEditorSettings* Settings = GetDefault<UTransformGizmoEditorSettings>();
		return Settings->GizmosParameters.bUniformIndirectScale;
	}

	void FTransformGizmoPresetAccessor::SetUniformIndirectScale(bool bInValue) const
	{
		UTransformGizmoEditorSettings* Settings = GetMutableDefault<UTransformGizmoEditorSettings>();
		Settings->GizmosParameters.bUniformIndirectScale = bInValue;

		BroadcastPropertyChanged<UTransformGizmoEditorSettings>(Settings, "GizmosParameters");
	}

	bool FTransformGizmoPresetAccessor::GetAdditiveIndirectAxes() const
	{
		const UTransformGizmoEditorSettings* Settings = GetDefault<UTransformGizmoEditorSettings>();
		return Settings->GizmosParameters.bAdditiveIndirectAxes;
	}

	void FTransformGizmoPresetAccessor::SetAdditiveIndirectAxes(bool bInValue) const
	{
		UTransformGizmoEditorSettings* Settings = GetMutableDefault<UTransformGizmoEditorSettings>();
		Settings->GizmosParameters.bAdditiveIndirectAxes = bInValue;

		BroadcastPropertyChanged<UTransformGizmoEditorSettings>(Settings, "GizmosParameters");
	}

	bool FTransformGizmoPresetAccessor::GetPersistHandleSelection() const
	{
		const UTransformGizmoEditorSettings* Settings = GetDefault<UTransformGizmoEditorSettings>();
		return Settings->GizmosParameters.bPersistHandleSelection;
	}

	void FTransformGizmoPresetAccessor::SetPersistHandleSelection(bool bInValue) const
	{
		UTransformGizmoEditorSettings* Settings = GetMutableDefault<UTransformGizmoEditorSettings>();
		Settings->GizmosParameters.bPersistHandleSelection = bInValue;
		
		BroadcastPropertyChanged<UTransformGizmoEditorSettings>(Settings, "GizmosParameters");
	}

	bool FTransformGizmoPresetAccessor::GetSequentialIndirectAxesButtons() const
	{
		const UTransformGizmoEditorSettings* Settings = GetDefault<UTransformGizmoEditorSettings>();
		return Settings->GizmosParameters.bSequentialIndirectAxesButtons;
	}

	void FTransformGizmoPresetAccessor::SetSequentialIndirectAxesButtons(bool bInValue) const
	{
		UTransformGizmoEditorSettings* Settings = GetMutableDefault<UTransformGizmoEditorSettings>();
		Settings->GizmosParameters.bSequentialIndirectAxesButtons = bInValue;
		
		BroadcastPropertyChanged<UTransformGizmoEditorSettings>(Settings, "GizmosParameters");
	}

	EAxisRotateMode::Type FTransformGizmoPresetAccessor::GetRotateMode() const
	{
		const UTransformGizmoEditorSettings* Settings = GetDefault<UTransformGizmoEditorSettings>();
		return Settings->GizmosParameters.RotateMode;
	}

	void FTransformGizmoPresetAccessor::SetRotateMode(EAxisRotateMode::Type InRotateMode) const
	{
		UTransformGizmoEditorSettings* Settings = GetMutableDefault<UTransformGizmoEditorSettings>();
		Settings->GizmosParameters.RotateMode = InRotateMode;

		BroadcastPropertyChanged<UTransformGizmoEditorSettings>(Settings, "GizmosParameters");
	}

	EGizmoTransformScaleType FTransformGizmoPresetAccessor::GetScaleType() const
	{
		const UTransformGizmoEditorSettings* Settings = GetDefault<UTransformGizmoEditorSettings>();
		return Settings->GizmosParameters.Interaction.ScaleInteraction.ScaleType.Get(EGizmoTransformScaleType::Default);
	}

	void FTransformGizmoPresetAccessor::SetScaleType(EGizmoTransformScaleType InScaleType) const
	{
		UTransformGizmoEditorSettings* Settings = GetMutableDefault<UTransformGizmoEditorSettings>();
		Settings->GizmosParameters.Interaction.ScaleInteraction.ScaleType = InScaleType;

		BroadcastPropertyChanged<UTransformGizmoEditorSettings>(Settings, "GizmosParameters");
	}
}

#undef LOCTEXT_NAMESPACE
