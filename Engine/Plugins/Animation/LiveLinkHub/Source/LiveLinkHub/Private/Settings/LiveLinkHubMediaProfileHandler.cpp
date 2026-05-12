// Copyright Epic Games, Inc. All Rights Reserved.

#include "Settings/LiveLinkHubMediaProfileHandler.h"

#include "Editor.h"
#include "Engine/EngineCustomTimeStep.h"
#include "Engine/TimecodeProvider.h"
#include "MediaOutput.h"
#include "MediaProfileMenus.h"
#include "MediaSource.h"
#include "Profile/IMediaProfileManager.h"
#include "Profile/MediaProfile.h"
#include "Profile/MediaProfileSettings.h"
#include "Settings/LiveLinkHubSessionExtraData_MediaProfile.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiveLinkHubMediaProfile, Log, All);

FLiveLinkHubMediaProfileHandler::FLiveLinkHubMediaProfileHandler()
{
	RegisterExtraDataHandler();

	// Bind to the transient profile creation delegate so that we are the single owner
	// of the transient UMediaProfile, avoiding duplicate objects in the transient package.
	UE::MediaProfile::Menus::OnCreateTransientMediaProfile().BindRaw(this, &FLiveLinkHubMediaProfileHandler::GetOrCreateTransientMediaProfile);
}

FLiveLinkHubMediaProfileHandler::~FLiveLinkHubMediaProfileHandler()
{
	UE::MediaProfile::Menus::OnCreateTransientMediaProfile().Unbind();
	UnregisterExtraDataHandler();
}

TSubclassOf<ULiveLinkHubSessionExtraData> FLiveLinkHubMediaProfileHandler::GetExtraDataClass() const
{
	return ULiveLinkHubSessionExtraData_MediaProfile::StaticClass();
}

void FLiveLinkHubMediaProfileHandler::OnExtraDataSessionSaving(ULiveLinkHubSessionExtraData* InExtraData)
{
	ULiveLinkHubSessionExtraData_MediaProfile* MediaProfileData = CastChecked<ULiveLinkHubSessionExtraData_MediaProfile>(InExtraData);

	FLiveLinkHubMediaProfilePreset& Preset = MediaProfileData->MediaProfilePreset;

	// Clear previous preset state.
	Preset.MediaSources.Empty();
	Preset.MediaOutputs.Empty();
	Preset.TimecodeProvider = nullptr;
	Preset.CustomTimeStep = nullptr;
	Preset.bOverrideTimecodeProvider = false;
	Preset.bOverrideCustomTimeStep = false;

	UMediaProfile* Profile = IMediaProfileManager::Get().GetCurrentMediaProfile();
	if (!Profile)
	{
		return;
	}

	// Only snapshot sources/outputs that are OWNED by the media profile (Outer == Profile).
	// Sources injected by external systems (e.g. device streaming capabilities) have a different
	// Outer and are already persisted/restored by their own session extra data handlers.
	for (int32 i = 0; i < Profile->NumMediaSources(); ++i)
	{
		UMediaSource* Source = Profile->GetMediaSource(i);
		if (Source && Source->GetOuter() == Profile)
		{
			if (UMediaSource* DuplicatedSource = DuplicateObject<UMediaSource>(Source, InExtraData))
			{
				Preset.MediaSources.Add(DuplicatedSource);
			}
			else
			{
				UE_LOG(LogLiveLinkHubMediaProfile, Warning, TEXT("Failed to duplicate media source at index %d for session save."), i);
			}
		}
	}

	// Snapshot media outputs owned by the profile.
	for (int32 i = 0; i < Profile->NumMediaOutputs(); ++i)
	{
		UMediaOutput* Output = Profile->GetMediaOutput(i);
		if (Output && Output->GetOuter() == Profile)
		{
			if (UMediaOutput* DuplicatedOutput = DuplicateObject<UMediaOutput>(Output, InExtraData))
			{
				Preset.MediaOutputs.Add(DuplicatedOutput);
			}
			else
			{
				UE_LOG(LogLiveLinkHubMediaProfile, Warning, TEXT("Failed to duplicate media output at index %d for session save."), i);
			}
		}
	}

	// Snapshot timecode provider.
	if (UTimecodeProvider* TC = Profile->GetTimecodeProvider())
	{
		Preset.TimecodeProvider = DuplicateObject<UTimecodeProvider>(TC, InExtraData);
	}

	// Snapshot custom time step.
	if (UEngineCustomTimeStep* CTS = Profile->GetCustomTimeStep())
	{
		Preset.CustomTimeStep = DuplicateObject<UEngineCustomTimeStep>(CTS, InExtraData);
	}

	// Access protected fields directly via friend class relationship.
	Preset.bOverrideTimecodeProvider = Profile->bOverrideTimecodeProvider;
	Preset.bOverrideCustomTimeStep = Profile->bOverrideCustomTimeStep;

	UE_LOG(LogLiveLinkHubMediaProfile, Log, TEXT("Saved media profile: %d sources, %d outputs, TC override=%d, CTS override=%d"),
		Preset.MediaSources.Num(), Preset.MediaOutputs.Num(),
		Preset.bOverrideTimecodeProvider, Preset.bOverrideCustomTimeStep);
}

void FLiveLinkHubMediaProfileHandler::OnExtraDataSessionLoaded(const ULiveLinkHubSessionExtraData* InExtraData)
{
	// Close any open editor for the current profile before swapping it out.
	// Track whether one was open so we can reopen after restore. This is persisted as a member
	// because ClearSession() and RestoreSession() trigger separate OnExtraDataSessionLoaded calls.
	if (UMediaProfile* OldProfile = IMediaProfileManager::Get().GetCurrentMediaProfile())
	{
		if (GEditor)
		{
			if (GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->CloseAllEditorsForAsset(OldProfile) > 0)
			{
				bEditorWasOpenBeforeClear = true;
			}
		}
	}

	// Reset the current profile.
	IMediaProfileManager::Get().SetCurrentMediaProfile(nullptr);
	TransientMediaProfile.Reset();

	if (!InExtraData)
	{
		// New/empty session — no media profile to restore.
		bEditorWasOpenBeforeClear = false;
		return;
	}

	const ULiveLinkHubSessionExtraData_MediaProfile* MediaProfileData =
		Cast<ULiveLinkHubSessionExtraData_MediaProfile>(InExtraData);

	if (!MediaProfileData)
	{
		bEditorWasOpenBeforeClear = false;
		return;
	}

	const FLiveLinkHubMediaProfilePreset& Preset = MediaProfileData->MediaProfilePreset;

	// Only restore if the preset has any meaningful content.
	if (Preset.MediaSources.Num() == 0 && Preset.MediaOutputs.Num() == 0
		&& !Preset.TimecodeProvider && !Preset.CustomTimeStep)
	{
		bEditorWasOpenBeforeClear = false;
		return;
	}

	// Create a fresh transient profile.
	UMediaProfile* Profile = CreateTransientMediaProfile();

	// Restore only profile-owned sources. Device-injected sources will be re-added
	// by their own session restore handlers (e.g. LiveLinkDevice streaming capability).
	for (UMediaSource* Source : Preset.MediaSources)
	{
		if (Source)
		{
			if (UMediaSource* DuplicatedSource = DuplicateObject<UMediaSource>(Source, Profile))
			{
				Profile->AddMediaSource(DuplicatedSource);
			}
			else
			{
				UE_LOG(LogLiveLinkHubMediaProfile, Warning, TEXT("Failed to duplicate media source '%s' during session restore."), *Source->GetName());
			}
		}
	}

	// Restore profile-owned outputs.
	for (UMediaOutput* Output : Preset.MediaOutputs)
	{
		if (Output)
		{
			if (UMediaOutput* DuplicatedOutput = DuplicateObject<UMediaOutput>(Output, Profile))
			{
				Profile->AddMediaOutput(DuplicatedOutput);
			}
			else
			{
				UE_LOG(LogLiveLinkHubMediaProfile, Warning, TEXT("Failed to duplicate media output '%s' during session restore."), *Output->GetName());
			}
		}
	}

	// Access protected fields directly via friend class relationship.
	if (Preset.TimecodeProvider)
	{
		Profile->TimecodeProvider = DuplicateObject<UTimecodeProvider>(Preset.TimecodeProvider, Profile);
	}
	Profile->bOverrideTimecodeProvider = Preset.bOverrideTimecodeProvider;

	if (Preset.CustomTimeStep)
	{
		Profile->CustomTimeStep = DuplicateObject<UEngineCustomTimeStep>(Preset.CustomTimeStep, Profile);
	}
	Profile->bOverrideCustomTimeStep = Preset.bOverrideCustomTimeStep;

	// Ensure the proxy arrays match the restored source/output counts BEFORE Apply() runs.
	// Apply() calls FixNumSourcesAndOutputs() which resizes MediaSources/MediaOutputs to match
	// the proxy count — if proxies aren't set up first, our restored arrays get wiped to zero.
	GetMutableDefault<UMediaProfileSettings>()->FillDefaultMediaSourceProxies(Profile->NumMediaSources(), false);
	GetMutableDefault<UMediaProfileSettings>()->FillDefaultMediaOutputProxies(Profile->NumMediaOutputs(), false);

	// Set as the current media profile — this calls Apply().
	IMediaProfileManager::Get().SetCurrentMediaProfile(Profile);

	UE_LOG(LogLiveLinkHubMediaProfile, Log, TEXT("Restored media profile: %d sources, %d outputs"),
		Profile->NumMediaSources(), Profile->NumMediaOutputs());

	// If an editor was open for the previous profile (closed during clear), reopen for the new one.
	if (bEditorWasOpenBeforeClear && GEditor)
	{
		bEditorWasOpenBeforeClear = false;
		GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Profile);
	}
}

UMediaProfile* FLiveLinkHubMediaProfileHandler::GetOrCreateTransientMediaProfile()
{
	if (!TransientMediaProfile.IsValid())
	{
		CreateTransientMediaProfile();

		// Also set it as the current profile.
		IMediaProfileManager::Get().SetCurrentMediaProfile(TransientMediaProfile.Get());
	}

	return TransientMediaProfile.Get();
}

UMediaProfile* FLiveLinkHubMediaProfileHandler::GetTransientMediaProfile() const
{
	return TransientMediaProfile.Get();
}

UMediaProfile* FLiveLinkHubMediaProfileHandler::CreateTransientMediaProfile()
{
	TransientMediaProfile.Reset();
	
	UMediaProfile* Profile = NewObject<UMediaProfile>(GetTransientPackage());

	TransientMediaProfile = TStrongObjectPtr<UMediaProfile>(Profile);
	return Profile;
}
