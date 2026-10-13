// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/Viewport/CharacterEditViewportProfileTool.h"

#include "CharacterEditToolsLog.h"
#include "Containers/Set.h"
#include "Math/UnrealMathUtility.h"
#include "Tools/Viewport/ICharacterViewportProfileController.h"
#include "UObject/UnrealType.h"

#if WITH_EDITOR
#include "ScopedTransaction.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditViewportProfileTool)

#define LOCTEXT_NAMESPACE "CharacterEditViewportProfileTool"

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

	Config = InParams.Config;
	ToolName = InParams.ToolName;
	State = InParams.InitialState;
	State.ActiveProfileName = ResolveProfileName(State.ActiveProfileName);
	SetFlags(RF_Transactional);
	bInitialized = true;
	RestoreAuthoredPostProcessSettings();
	AppliedProfileName = GetActiveProfileName();
	return true;
}

void UCharacterEditViewportProfileTool::SetViewportController(ICharacterViewportProfileController* InController)
{
	if (ViewportController == InController || (!bInitialized && InController))
	{
		return;
	}
	if (ViewportController)
	{
		ViewportController->RestoreViewportSettings();
	}
	ViewportController = InController;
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
		RestoreAuthoredPostProcessSettings();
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

void UCharacterEditViewportProfileTool::SetState(const FCharacterEditViewportProfileState& InState)
{
	if (!bInitialized)
	{
		return;
	}
	State = InState;
	State.ActiveProfileName = ResolveProfileName(State.ActiveProfileName);
	RestoreAuthoredPostProcessSettings();
	ApplyToViewport();
	NotifyChanged();
}

bool UCharacterEditViewportProfileTool::HasViewportProfileChanges() const
{
	if (ViewportController)
	{
		if (const FCharacterEditViewportProfile* Profile = GetActiveProfile())
		{
			return ViewportController->HasViewportProfileChanges(*Profile, GetTextureStreamingBoost());
		}
	}
	return false;
}

const FPostProcessSettings& UCharacterEditViewportProfileTool::GetPostProcessSettings() const
{
	return PostProcessSettings;
}

void UCharacterEditViewportProfileTool::SetPostProcessSettings(const FPostProcessSettings& InSettings)
{
	if (!GetActiveProfile() || FPostProcessSettings::StaticStruct()->CompareScriptStruct(&PostProcessSettings, &InSettings, PPF_None))
	{
		return;
	}
	{
#if WITH_EDITOR
		FScopedTransaction Transaction(LOCTEXT("EditPostProcess", "Edit Viewport Post Process Settings"), !bSuppressCommit);
		if (!bSuppressCommit)
		{
			Modify();
		}
#endif
		PostProcessSettings = InSettings;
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
	{
#if WITH_EDITOR
		const FCharacterEditViewportProfile* Profile = GetActiveProfile();
		const bool bShouldRecordReset = !bSuppressCommit && Profile
			&& !FPostProcessSettings::StaticStruct()->CompareScriptStruct(&PostProcessSettings, &Profile->PostProcessSettings, PPF_None);
		FScopedTransaction Transaction(LOCTEXT("ResetViewportProfile", "Reset Viewport Profile"), bShouldRecordReset);
		if (bShouldRecordReset)
		{
			Modify();
		}
#endif
		RestoreAuthoredPostProcessSettings();
	}
	ApplyToViewport();
	NotifyChanged();
}

void UCharacterEditViewportProfileTool::Shutdown()
{
	if (bShutDown)
	{
		return;
	}
	if (ViewportController)
	{
		ViewportController->RestoreViewportSettings();
		ViewportController = nullptr;
	}
	Config = nullptr;
	PostProcessSettings = FPostProcessSettings();
	AppliedProfileName = NAME_None;
	bInitialized = false;
	bShutDown = true;
	OnChanged.Clear();
	OnCommitted.Clear();
	Super::Shutdown();
}

#if WITH_EDITOR
void UCharacterEditViewportProfileTool::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (bInitialized && PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UCharacterEditViewportProfileTool, PostProcessSettings))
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
	else if (bInitialized)
	{
		UObject::PostEditUndo();
		ApplyPostProcessSettings();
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

void UCharacterEditViewportProfileTool::RestoreAuthoredPostProcessSettings()
{
	const FCharacterEditViewportProfile* Profile = GetActiveProfile();
	PostProcessSettings = Profile ? Profile->PostProcessSettings : FPostProcessSettings();
}

void UCharacterEditViewportProfileTool::ApplyPostProcessSettings()
{
	if (bInitialized && ViewportController && GetActiveProfile())
	{
		ViewportController->SetPostProcessSettings(PostProcessSettings);
	}
}

void UCharacterEditViewportProfileTool::ApplyToViewport()
{
	AppliedProfileName = GetActiveProfileName();
	if (!ViewportController || !bInitialized || !IsValid(Config))
	{
		return;
	}
	if (const FCharacterEditViewportProfile* Profile = GetActiveProfile())
	{
		ViewportController->SetTextureStreamingBoost(GetTextureStreamingBoost());
		FCharacterEditViewportProfile PreviewProfile = *Profile;
		PreviewProfile.PostProcessSettings = PostProcessSettings;
		ViewportController->ApplyViewportProfile(PreviewProfile);
	}
	else
	{
		// A config edited during the session may no longer supply either the selected or default profile.
		ViewportController->RestoreViewportSettings();
		ViewportController->SetTextureStreamingBoost(GetTextureStreamingBoost());
	}
}

#undef LOCTEXT_NAMESPACE
