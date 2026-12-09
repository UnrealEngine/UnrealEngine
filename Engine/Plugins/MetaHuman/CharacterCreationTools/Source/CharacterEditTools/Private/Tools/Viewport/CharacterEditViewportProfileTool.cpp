// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/Viewport/CharacterEditViewportProfileTool.h"

#include "Algo/Find.h"
#include "CharacterEditToolsLog.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreGlobals.h"
#include "Math/UnrealMathUtility.h"
#include "ShowFlags.h"
#include "Tools/Viewport/ICharacterViewportProfileController.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"

#if WITH_EDITOR
#include "ScopedTransaction.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditViewportProfileTool)

#define LOCTEXT_NAMESPACE "CharacterEditViewportProfileTool"

namespace
{
	static bool TryNormalizeShowFlagSettings(
		const TArray<FEngineShowFlagsSetting>& InSettings,
		TArray<FEngineShowFlagsSetting>& OutSettings,
		bool bRejectUnknownNames)
	{
		OutSettings.Reset(InSettings.Num());
		TMap<int32, int32> SettingIndices;
		for (const FEngineShowFlagsSetting& Setting : InSettings)
		{
			const int32 FlagIndex = FEngineShowFlags::FindIndexByName(*Setting.ShowFlagName);
			if (FlagIndex < 0)
			{
				if (bRejectUnknownNames)
				{
					OutSettings.Reset();
					return false;
				}
				continue;
			}

			const FString CanonicalName = FEngineShowFlags::FindNameByIndex(static_cast<uint32>(FlagIndex));
			if (int32* ExistingIndex = SettingIndices.Find(FlagIndex))
			{
				OutSettings[*ExistingIndex].Enabled = Setting.Enabled;
			}
			else
			{
				FEngineShowFlagsSetting& NormalizedSetting = OutSettings.AddDefaulted_GetRef();
				NormalizedSetting.ShowFlagName = CanonicalName;
				NormalizedSetting.Enabled = Setting.Enabled;
				SettingIndices.Add(FlagIndex, OutSettings.Num() - 1);
			}
		}
		return true;
	}

	static bool AreShowFlagSettingsSemanticallyEqual(
		const TArray<FEngineShowFlagsSetting>& InA,
		const TArray<FEngineShowFlagsSetting>& InB)
	{
		TArray<FEngineShowFlagsSetting> NormalizedA;
		TArray<FEngineShowFlagsSetting> NormalizedB;
		TryNormalizeShowFlagSettings(InA, NormalizedA, false);
		TryNormalizeShowFlagSettings(InB, NormalizedB, false);
		if (NormalizedA.Num() != NormalizedB.Num())
		{
			return false;
		}

		for (const FEngineShowFlagsSetting& SettingA : NormalizedA)
		{
			const FEngineShowFlagsSetting* SettingB = Algo::FindBy(NormalizedB, SettingA.ShowFlagName, &FEngineShowFlagsSetting::ShowFlagName);
			if (!SettingB || SettingA.Enabled != SettingB->Enabled)
			{
				return false;
			}
		}
		return true;
	}
}

bool UCharacterEditViewportProfileTool::Initialize(const FCharacterEditViewportProfileToolInitParams& InParams)
{
	if (bInitialized || bShutDown)
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Viewport profile tool: Initialize may only be called once per instance");
		return false;
	}
	if (!IsValid(InParams.Config) || InParams.ToolName.IsNone())
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Viewport profile tool: a valid config and nonempty tool name are required");
		return false;
	}

	TSet<FName> ProfileNames;
	for (const FCharacterEditViewportProfile& Profile : InParams.Config->Profiles)
	{
		if (Profile.ProfileName.IsNone() || ProfileNames.Contains(Profile.ProfileName))
		{
			UE_LOGF(LogCharacterEditTools, Warning,
				"Viewport profile tool: config '%ls' contains an empty or duplicate profile key '%ls'",
				*InParams.Config->GetPathName(), *Profile.ProfileName.ToString());
			return false;
		}
		ProfileNames.Add(Profile.ProfileName);
	}
	if (InParams.Config->DefaultProfileName.IsNone() || !ProfileNames.Contains(InParams.Config->DefaultProfileName))
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Viewport profile tool: config '%ls' must select an existing default profile",
			*InParams.Config->GetPathName());
		return false;
	}

	// Config debug entries are defaults looked up by name; targets themselves come from SetDebugParts.
	TSet<FName> DebugPartNames;
	for (const FCharacterViewportDebugPartDefinition& Part : InParams.Config->DebugParts)
	{
		if (Part.Name.IsNone() || DebugPartNames.Contains(Part.Name))
		{
			UE_LOGF(LogCharacterEditTools, Warning,
				"Viewport profile tool: empty or duplicate debug target name '%ls'", *Part.Name.ToString());
			return false;
		}
		DebugPartNames.Add(Part.Name);
	}

	Config = InParams.Config;
	ToolName = InParams.ToolName;
	State = InParams.InitialState;
	State.ActiveProfileName = ResolveProfileName(State.ActiveProfileName);
	SetFlags(RF_Transactional);
	bInitialized = true;
	RestoreAuthoredPreviewSettings();
	AppliedProfileName = GetActiveProfileName();
	return true;
}

void UCharacterEditViewportProfileTool::SetViewportController(ICharacterViewportProfileController* InController)
{
	if (bShutDown || ViewportController == InController || (!bInitialized && InController))
	{
		return;
	}
	if (ViewportController)
	{
		ViewportController->SetShowFlagOverrideChangedCallback(TFunction<void(const FString&, bool)>());
		ViewportController->RestoreDebugSettings();
		ViewportController->RestoreViewportSettings();
	}
	ViewportController = InController;
	if (ViewportController)
	{
		const TWeakObjectPtr<UCharacterEditViewportProfileTool> WeakTool(this);
		ViewportController->SetShowFlagOverrideChangedCallback([WeakTool](const FString& InShowFlagName, bool bEnabled)
		{
			if (UCharacterEditViewportProfileTool* Tool = WeakTool.Get())
			{
				Tool->SetShowFlagOverride(InShowFlagName, bEnabled);
			}
		});
	}
	ApplyToViewport();
	NotifyChanged();
}

bool UCharacterEditViewportProfileTool::HasViewportController() const
{
	return ViewportController != nullptr;
}

bool UCharacterEditViewportProfileTool::SetActiveProfile(FName InProfileName)
{
	if (!bInitialized || !IsValid(Config) || InProfileName.IsNone() || !Config->FindProfileByName(InProfileName))
	{
		return false;
	}
	if (State.ActiveProfileName == InProfileName)
	{
		return true;
	}

	{
#if WITH_EDITOR
		const FText Label = TransactionSessionName.IsEmpty()
			? LOCTEXT("SelectViewportProfile", "Select Viewport Profile") : TransactionSessionName;
		FScopedTransaction Transaction(Label, !bSuppressCommit);
		if (!bSuppressCommit)
		{
			Modify();
		}
#endif
		State.ActiveProfileName = InProfileName;
		RestoreAuthoredPreviewSettings();
	}
	ApplyToViewport();
	NotifyCommitted();
	return true;
}

bool UCharacterEditViewportProfileTool::ResetToDefaultProfile()
{
	return bInitialized && IsValid(Config) && SetActiveProfile(Config->DefaultProfileName);
}

FName UCharacterEditViewportProfileTool::GetActiveProfileName() const
{
	return bInitialized ? ResolveProfileName(State.ActiveProfileName) : NAME_None;
}

FText UCharacterEditViewportProfileTool::GetActiveDisplayName() const
{
	if (const FCharacterEditViewportProfile* Profile = GetActiveProfile())
	{
		return Profile->DisplayName.IsEmpty() ? FText::FromName(Profile->ProfileName) : Profile->DisplayName;
	}
	return FText::GetEmpty();
}

TConstArrayView<FCharacterEditViewportProfile> UCharacterEditViewportProfileTool::GetProfiles() const
{
	if (bInitialized && IsValid(Config))
	{
		return MakeArrayView(Config->Profiles);
	}
	return TConstArrayView<FCharacterEditViewportProfile>();
}

const FCharacterEditViewportProfile* UCharacterEditViewportProfileTool::GetActiveProfile() const
{
	return bInitialized && IsValid(Config) ? Config->FindProfileByName(GetActiveProfileName()) : nullptr;
}

UCharacterViewportProfileConfig* UCharacterEditViewportProfileTool::GetConfig() const
{
	return Config;
}

int32 UCharacterEditViewportProfileTool::GetTextureStreamingBoost() const
{
	return IsValid(Config) ? FMath::Clamp(Config->TextureStreamingBoost, 1, 5) : 1;
}

const FCharacterEditViewportProfileState& UCharacterEditViewportProfileTool::GetState() const
{
	return State;
}

const TArray<FCharacterViewportDebugPartDefinition>& UCharacterEditViewportProfileTool::GetDebugParts() const
{
	return DebugParts;
}

void UCharacterEditViewportProfileTool::SetDebugParts(TConstArrayView<FCharacterViewportDebugPart> InParts)
{
	if (!bInitialized || bShutDown)
	{
		return;
	}

	TArray<FCharacterViewportDebugPartDefinition> NewDebugParts;
	NewDebugParts.Reserve(InParts.Num());
	for (const FCharacterViewportDebugPart& Part : InParts)
	{
		if (Part.Name.IsNone() || Algo::FindBy(NewDebugParts, Part.Name, &FCharacterViewportDebugPartDefinition::Name))
		{
			UE_LOGF(LogCharacterEditTools, Warning,
				"Viewport profile tool: skipping empty or duplicate debug target name '%ls'", *Part.Name.ToString());
			continue;
		}

		FCharacterViewportDebugPartDefinition& Definition = NewDebugParts.AddDefaulted_GetRef();
		const FCharacterViewportDebugPartDefinition* ConfigDefinition = IsValid(Config)
			? Algo::FindBy(Config->DebugParts, Part.Name, &FCharacterViewportDebugPartDefinition::Name)
			: nullptr;
		if (ConfigDefinition)
		{
			Definition = *ConfigDefinition;
			Definition.DefaultSettings = SanitizeDebugPartSettings(Definition.DefaultSettings);
		}
		else
		{
			Definition.Name = Part.Name;
		}

		if (Definition.DisplayName.IsEmpty())
		{
			Definition.DisplayName = Part.FallbackDisplayName;
		}
	}

	// A target that was absent from the previous list is a new incarnation, even if an earlier one had the same name.
	TMap<FName, int32> NewGenerations;
	NewGenerations.Reserve(NewDebugParts.Num());
	for (const FCharacterViewportDebugPartDefinition& Part : NewDebugParts)
	{
		const int32* ExistingGeneration = DebugPartGenerations.Find(Part.Name);
		NewGenerations.Add(Part.Name, ExistingGeneration ? *ExistingGeneration : ++LastDebugPartGeneration);
	}
	DebugPartGenerations = MoveTemp(NewGenerations);

	DebugParts = MoveTemp(NewDebugParts);
	ReconcileDebugSettingsWithParts();
	ApplyDebugSettings();
	NotifyChanged();
}

void UCharacterEditViewportProfileTool::ReconcileDebugSettingsWithParts()
{
	// Settings of targets that persist are kept, so a re-assembly does not reset the user's toggles. Settings
	// restored by an undo only count if they were stored for the current incarnation of the target: the history
	// can predate a removal and re-addition, which resets the target to its defaults.
	TMap<FName, FCharacterViewportDebugPartSettings> ReconciledParts;
	ReconciledParts.Reserve(DebugParts.Num());
	for (const FCharacterViewportDebugPartDefinition& Part : DebugParts)
	{
		const FCharacterViewportDebugPartSettings* ExistingSettings = DebugSettings.Parts.Find(Part.Name);
		const int32* StoredGeneration = DebugSettingsGenerations.Find(Part.Name);
		const int32* CurrentGeneration = DebugPartGenerations.Find(Part.Name);
		const bool bIsCurrentIncarnation = StoredGeneration && CurrentGeneration && *StoredGeneration == *CurrentGeneration;
		ReconciledParts.Add(Part.Name, ExistingSettings && bIsCurrentIncarnation ? *ExistingSettings : Part.DefaultSettings);
	}
	DebugSettings.Parts = MoveTemp(ReconciledParts);
	DebugSettingsGenerations = DebugPartGenerations;
}

bool UCharacterEditViewportProfileTool::IsDebugPartAvailable(FName InPart) const
{
	return bInitialized && !bShutDown && ViewportController && DebugSettings.Parts.Contains(InPart)
		&& ViewportController->IsDebugPartAvailable(InPart);
}

bool UCharacterEditViewportProfileTool::AreGlobalBonesEnabled() const
{
	return bInitialized && !bShutDown && ViewportController && ViewportController->AreGlobalBonesEnabled();
}

const FCharacterViewportDebugSettings& UCharacterEditViewportProfileTool::GetDebugSettings() const
{
	return DebugSettings;
}

bool UCharacterEditViewportProfileTool::GetDebugPartSettings(
	FName InPart, FCharacterViewportDebugPartSettings& OutSettings) const
{
	const FCharacterViewportDebugPartSettings* PartSettings = DebugSettings.Parts.Find(InPart);
	if (!PartSettings)
	{
		return false;
	}

	OutSettings = *PartSettings;
	return true;
}

bool UCharacterEditViewportProfileTool::SetDebugPartSettings(
	FName InPart, const FCharacterViewportDebugPartSettings& InSettings)
{
	if (!bInitialized || bShutDown)
	{
		return false;
	}

	FCharacterViewportDebugPartSettings* PartSettings = DebugSettings.Parts.Find(InPart);
	if (!PartSettings)
	{
		return false;
	}

	const FCharacterViewportDebugPartSettings SanitizedSettings = SanitizeDebugPartSettings(InSettings);
	if (FCharacterViewportDebugPartSettings::StaticStruct()->CompareScriptStruct(
			PartSettings, &SanitizedSettings, PPF_None))
	{
		return true;
	}

	{
#if WITH_EDITOR
		FScopedTransaction Transaction(LOCTEXT("EditViewportDebugSettings", "Edit Viewport Debug Settings"), !bSuppressCommit);
		if (!bSuppressCommit)
		{
			ModifyToolOnly();
		}
#endif
		*PartSettings = SanitizedSettings;
	}

	ApplyDebugSettings();
	NotifyChanged();
	return true;
}

void UCharacterEditViewportProfileTool::ResetDebugSettings()
{
	if (!bInitialized || bShutDown)
	{
		return;
	}

	FCharacterViewportDebugSettings DefaultSettings;
	for (const FCharacterViewportDebugPartDefinition& Part : DebugParts)
	{
		DefaultSettings.Parts.Add(Part.Name, Part.DefaultSettings);
	}
	if (FCharacterViewportDebugSettings::StaticStruct()->CompareScriptStruct(&DebugSettings, &DefaultSettings, PPF_None))
	{
		return;
	}

	{
#if WITH_EDITOR
		FScopedTransaction Transaction(LOCTEXT("ResetViewportDebugSettings", "Reset Viewport Debug Settings"), !bSuppressCommit);
		if (!bSuppressCommit)
		{
			ModifyToolOnly();
		}
#endif
		DebugSettings = DefaultSettings;
	}

	ApplyDebugSettings();
	NotifyChanged();
}

void UCharacterEditViewportProfileTool::SetState(const FCharacterEditViewportProfileState& InState)
{
	if (!bInitialized)
	{
		return;
	}
	State = InState;
	State.ActiveProfileName = ResolveProfileName(State.ActiveProfileName);
	RestoreAuthoredPreviewSettings();
	ApplyToViewport();
	NotifyChanged();
}

bool UCharacterEditViewportProfileTool::HasViewportProfileChanges() const
{
	const FCharacterEditViewportProfile* Profile = GetActiveProfile();
	if (!Profile)
	{
		return false;
	}
	if (!AreShowFlagSettingsSemanticallyEqual(WorkingState.ShowFlagSettings, Profile->ShowFlagSettings))
	{
		return true;
	}
	if (ViewportController)
	{
		return ViewportController->HasViewportProfileChanges(*Profile, GetTextureStreamingBoost());
	}
	return !FPostProcessSettings::StaticStruct()->CompareScriptStruct(&WorkingState.PostProcessSettings, &Profile->PostProcessSettings, PPF_None);
}

const FPostProcessSettings& UCharacterEditViewportProfileTool::GetPostProcessSettings() const
{
	return WorkingState.PostProcessSettings;
}

const TArray<FEngineShowFlagsSetting>& UCharacterEditViewportProfileTool::GetShowFlagSettings() const
{
	return WorkingState.ShowFlagSettings;
}

bool UCharacterEditViewportProfileTool::SetShowFlagSettings(const TArray<FEngineShowFlagsSetting>& InSettings)
{
	if (!bInitialized || !GetActiveProfile())
	{
		return false;
	}

	TArray<FEngineShowFlagsSetting> NormalizedSettings;
	if (!TryNormalizeShowFlagSettings(InSettings, NormalizedSettings, true))
	{
		return false;
	}
	if (AreShowFlagSettingsSemanticallyEqual(WorkingState.ShowFlagSettings, NormalizedSettings))
	{
		return true;
	}

	{
#if WITH_EDITOR
		FScopedTransaction Transaction(LOCTEXT("EditShowFlagSettings", "Edit Viewport Show Flags"), !bSuppressCommit);
		if (!bSuppressCommit)
		{
			ModifyToolOnly();
		}
#endif
		WorkingState.ShowFlagSettings = MoveTemp(NormalizedSettings);
	}
	ApplyShowFlagSettings();
	NotifyChanged();
	return true;
}

bool UCharacterEditViewportProfileTool::SetShowFlagOverride(const FString& InShowFlagName, bool bEnabled)
{
	const int32 FlagIndex = FEngineShowFlags::FindIndexByName(*InShowFlagName);
	if (FlagIndex < 0)
	{
		return false;
	}

	TArray<FEngineShowFlagsSetting> UpdatedSettings = WorkingState.ShowFlagSettings;
	const FString CanonicalName = FEngineShowFlags::FindNameByIndex(static_cast<uint32>(FlagIndex));
	if (FEngineShowFlagsSetting* ExistingSetting = UpdatedSettings.FindByPredicate([FlagIndex](const FEngineShowFlagsSetting& Setting)
		{
			return FEngineShowFlags::FindIndexByName(*Setting.ShowFlagName) == FlagIndex;
		}))
	{
		ExistingSetting->ShowFlagName = CanonicalName;
		ExistingSetting->Enabled = bEnabled;
	}
	else
	{
		FEngineShowFlagsSetting& NewSetting = UpdatedSettings.AddDefaulted_GetRef();
		NewSetting.ShowFlagName = CanonicalName;
		NewSetting.Enabled = bEnabled;
	}
	return SetShowFlagSettings(UpdatedSettings);
}

bool UCharacterEditViewportProfileTool::RemoveShowFlagOverride(const FString& InShowFlagName)
{
	if (!bInitialized)
	{
		return false;
	}

	const int32 FlagIndex = FEngineShowFlags::FindIndexByName(*InShowFlagName);
	if (FlagIndex < 0)
	{
		return false;
	}

	TArray<FEngineShowFlagsSetting> UpdatedSettings = WorkingState.ShowFlagSettings;
	const int32 ExistingIndex = UpdatedSettings.IndexOfByPredicate([FlagIndex](const FEngineShowFlagsSetting& Setting)
	{
		return FEngineShowFlags::FindIndexByName(*Setting.ShowFlagName) == FlagIndex;
	});
	if (ExistingIndex == INDEX_NONE)
	{
		return true;
	}
	UpdatedSettings.RemoveAt(ExistingIndex);
	return SetShowFlagSettings(UpdatedSettings);
}

bool UCharacterEditViewportProfileTool::TryGetEffectiveShowFlag(const FString& InShowFlagName, bool& bOutEnabled) const
{
	const int32 FlagIndex = FEngineShowFlags::FindIndexByName(*InShowFlagName);
	if (FlagIndex < 0)
	{
		return false;
	}
	if (ViewportController && ViewportController->TryGetEffectiveShowFlag(InShowFlagName, bOutEnabled))
	{
		return true;
	}
	if (const FEngineShowFlagsSetting* Setting = WorkingState.ShowFlagSettings.FindByPredicate([FlagIndex](const FEngineShowFlagsSetting& Candidate)
		{
			return FEngineShowFlags::FindIndexByName(*Candidate.ShowFlagName) == FlagIndex;
		}))
	{
		bOutEnabled = Setting->Enabled;
		return true;
	}
	return false;
}

void UCharacterEditViewportProfileTool::ResetShowFlagSettings()
{
	if (const FCharacterEditViewportProfile* Profile = GetActiveProfile())
	{
		TArray<FEngineShowFlagsSetting> AuthoredSettings;
		TryNormalizeShowFlagSettings(Profile->ShowFlagSettings, AuthoredSettings, false);
		const bool bSettingsChanged = !AreShowFlagSettingsSemanticallyEqual(WorkingState.ShowFlagSettings, AuthoredSettings);
		{
#if WITH_EDITOR
			FScopedTransaction Transaction(LOCTEXT("ResetViewportShowFlags", "Reset Viewport Show Flags"), !bSuppressCommit && bSettingsChanged);
			if (!bSuppressCommit && bSettingsChanged)
			{
				ModifyToolOnly();
			}
#endif
			WorkingState.ShowFlagSettings = MoveTemp(AuthoredSettings);
		}
		const bool bViewportFlagsChanged = ViewportController
			&& ViewportController->ResetShowFlagOverrides(WorkingState.ShowFlagSettings);
		if (bSettingsChanged || bViewportFlagsChanged)
		{
			NotifyChanged();
		}
	}
}

void UCharacterEditViewportProfileTool::SetPostProcessSettings(const FPostProcessSettings& InSettings)
{
	if (!GetActiveProfile() || FPostProcessSettings::StaticStruct()->CompareScriptStruct(&WorkingState.PostProcessSettings, &InSettings, PPF_None))
	{
		return;
	}
	{
#if WITH_EDITOR
		FScopedTransaction Transaction(LOCTEXT("EditPostProcess", "Edit Viewport Post Process Settings"), !bSuppressCommit);
		if (!bSuppressCommit)
		{
			ModifyToolOnly();
		}
#endif
		WorkingState.PostProcessSettings = InSettings;
	}
	ApplyPostProcessSettings();
	NotifyChanged();
}

void UCharacterEditViewportProfileTool::RefreshViewport()
{
	if (!bInitialized)
	{
		return;
	}

	const bool bHadChanges = HasViewportProfileChanges();
	{
#if WITH_EDITOR
		const FCharacterEditViewportProfile* Profile = GetActiveProfile();
		const bool bShouldRecordReset = !bSuppressCommit && Profile
			&& (!FPostProcessSettings::StaticStruct()->CompareScriptStruct(&WorkingState.PostProcessSettings, &Profile->PostProcessSettings, PPF_None)
				|| !AreShowFlagSettingsSemanticallyEqual(WorkingState.ShowFlagSettings, Profile->ShowFlagSettings));
		FScopedTransaction Transaction(LOCTEXT("ResetViewportProfile", "Reset Viewport Profile"), bShouldRecordReset);
		if (bShouldRecordReset)
		{
			ModifyToolOnly();
		}
#endif
		RestoreAuthoredPreviewSettings();
	}
	ApplyToViewport();
	if (bHadChanges)
	{
		NotifyChanged();
	}
}

void UCharacterEditViewportProfileTool::Shutdown()
{
	if (bShutDown)
	{
		return;
	}
	if (ViewportController)
	{
		ViewportController->SetShowFlagOverrideChangedCallback(TFunction<void(const FString&, bool)>());
		ViewportController->RestoreDebugSettings();
		ViewportController->RestoreViewportSettings();
		ViewportController = nullptr;
	}
	Config = nullptr;
	WorkingState = FCharacterEditViewportProfileWorkingState();
	AppliedProfileName = NAME_None;
	bInitialized = false;
	bShutDown = true;
	OnChanged.Clear();
	OnCommitted.Clear();
	Super::Shutdown();
}

#if WITH_EDITOR
void UCharacterEditViewportProfileTool::PreEditChange(FProperty* PropertyAboutToChange)
{
	// Replaces UObject's PreEditChange, whose only work is Modify: the details panel edits only WorkingState, a preview
	// the character doesn't store, so only the tool is recorded. As there, undo and a non-serialized property don't dirty.
	const bool bIsSerialized = !PropertyAboutToChange || !PropertyAboutToChange->HasAnyPropertyFlags(CPF_SkipSerialization);
	ModifyToolOnly(!GIsTransacting && bIsSerialized);
}

void UCharacterEditViewportProfileTool::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (bInitialized && PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UCharacterEditViewportProfileTool, WorkingState))
	{
		ApplyPostProcessSettings();
		NotifyChanged();
	}
}

void UCharacterEditViewportProfileTool::PostEditUndo()
{
	if (bInitialized && GetActiveProfileName() != AppliedProfileName)
	{
		Super::PostEditUndo();
	}
	else if (bInitialized && !bShutDown)
	{
		// Debug and post-process edits are preview-only; do not emit the base tool's commit notification.
		UObject::PostEditUndo();
		// The restored settings may predate the current targets, which are not part of the undo history.
		ReconcileDebugSettingsWithParts();
		ApplyDebugSettings();
		ApplyPostProcessSettings();
		ApplyShowFlagSettings();
		NotifyChanged();
	}
	else
	{
		// Transactions may retain the tool after its host session has ended.
		UObject::PostEditUndo();
	}
}
#endif

void UCharacterEditViewportProfileTool::ReconcileAfterUndo()
{
	State.ActiveProfileName = ResolveProfileName(State.ActiveProfileName);
	ReconcileDebugSettingsWithParts();
	ApplyToViewport();
	NotifyChanged();
}

FName UCharacterEditViewportProfileTool::ResolveProfileName(FName InProfileName) const
{
	if (!IsValid(Config))
	{
		return NAME_None;
	}
	if (!InProfileName.IsNone() && Config->FindProfileByName(InProfileName))
	{
		return InProfileName;
	}
	return !Config->DefaultProfileName.IsNone() && Config->FindProfileByName(Config->DefaultProfileName)
		? Config->DefaultProfileName : NAME_None;
}

void UCharacterEditViewportProfileTool::RestoreAuthoredPreviewSettings()
{
	const FCharacterEditViewportProfile* Profile = GetActiveProfile();
	WorkingState.PostProcessSettings = Profile ? Profile->PostProcessSettings : FPostProcessSettings();
	WorkingState.ShowFlagSettings.Reset();
	if (Profile)
	{
		TryNormalizeShowFlagSettings(Profile->ShowFlagSettings, WorkingState.ShowFlagSettings, false);
	}
}

void UCharacterEditViewportProfileTool::ApplyDebugSettings()
{
	if (bInitialized && !bShutDown && ViewportController)
	{
		ViewportController->ApplyDebugSettings(DebugSettings);
	}
}

FCharacterViewportDebugPartSettings UCharacterEditViewportProfileTool::SanitizeDebugPartSettings(
	const FCharacterViewportDebugPartSettings& InSettings)
{
	FCharacterViewportDebugPartSettings Result = InSettings;
	const FCharacterViewportDebugPartSettings Defaults;
	auto SanitizeRange = [](
		float InValue,
		float InDefault,
		float MinValue,
		float MaxValue)
	{
		return FMath::IsFinite(InValue) ? FMath::Clamp(InValue, MinValue, MaxValue) : InDefault;
	};

	// Ranges come from the ClampMin/ClampMax metadata so the menu sliders and sanitization share one definition.
	for (TFieldIterator<FFloatProperty> It(FCharacterViewportDebugPartSettings::StaticStruct()); It; ++It)
	{
		const FFloatProperty* Property = *It;
		float MinValue = TNumericLimits<float>::Lowest();
		float MaxValue = TNumericLimits<float>::Max();
#if WITH_METADATA
		if (Property->HasMetaData(TEXT("ClampMin")))
		{
			MinValue = Property->GetFloatMetaData(TEXT("ClampMin"));
		}
		if (Property->HasMetaData(TEXT("ClampMax")))
		{
			MaxValue = Property->GetFloatMetaData(TEXT("ClampMax"));
		}
#endif
		Property->SetPropertyValue_InContainer(&Result, SanitizeRange(
			Property->GetPropertyValue_InContainer(&InSettings),
			Property->GetPropertyValue_InContainer(&Defaults),
			MinValue,
			MaxValue));
	}

	Result.BoneColor.R = SanitizeRange(InSettings.BoneColor.R, Defaults.BoneColor.R, 0.0f, 1.0f);
	Result.BoneColor.G = SanitizeRange(InSettings.BoneColor.G, Defaults.BoneColor.G, 0.0f, 1.0f);
	Result.BoneColor.B = SanitizeRange(InSettings.BoneColor.B, Defaults.BoneColor.B, 0.0f, 1.0f);
	Result.BoneColor.A = 1.0f;
	return Result;
}

void UCharacterEditViewportProfileTool::ApplyPostProcessSettings()
{
	if (bInitialized && ViewportController && GetActiveProfile())
	{
		ViewportController->SetPostProcessSettings(WorkingState.PostProcessSettings);
	}
}

void UCharacterEditViewportProfileTool::ApplyShowFlagSettings()
{
	if (bInitialized && ViewportController && GetActiveProfile())
	{
		ViewportController->ApplyShowFlagOverrides(WorkingState.ShowFlagSettings);
	}
}

void UCharacterEditViewportProfileTool::ApplyToViewport()
{
	AppliedProfileName = GetActiveProfileName();
	if (!ViewportController || !bInitialized)
	{
		return;
	}
	if (!IsValid(Config))
	{
		ApplyDebugSettings();
		return;
	}
	if (const FCharacterEditViewportProfile* Profile = GetActiveProfile())
	{
		ViewportController->SetTextureStreamingBoost(GetTextureStreamingBoost());
		FCharacterEditViewportProfile PreviewProfile = *Profile;
		PreviewProfile.PostProcessSettings = WorkingState.PostProcessSettings;
		PreviewProfile.ShowFlagSettings = WorkingState.ShowFlagSettings;
		ViewportController->ApplyViewportProfile(PreviewProfile);
	}
	else
	{
		// A config edited during the session may no longer supply either the selected or default profile.
		ViewportController->RestoreViewportSettings();
		ViewportController->SetTextureStreamingBoost(GetTextureStreamingBoost());
	}
	ApplyDebugSettings();
}

#undef LOCTEXT_NAMESPACE
