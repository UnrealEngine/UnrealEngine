// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Config/NiagaraEditorConfig.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditorConfig)

TStrongObjectPtr<UNiagaraEditorConfig> UNiagaraEditorConfig::Instance = nullptr;

bool FNiagaraFavoriteActionsProfile::IsFavorite(FNiagaraFavoritesActionData InAction)
{
	if(InAction.ActionIdentifier.IsValid() == false)
	{
		return false;
	}

	if(InAction.bFavoriteByDefault)
	{
		return UnfavoriteActions.Contains(InAction.ActionIdentifier) == false;
	}

	return FavoriteActions.Contains(InAction.ActionIdentifier);
}

void FNiagaraFavoriteActionsProfile::ToggleFavoriteAction(FNiagaraFavoritesActionData InAction)
{
	if(InAction.bFavoriteByDefault)
	{
		if(UnfavoriteActions.Contains(InAction.ActionIdentifier))
		{
			UnfavoriteActions.Remove(InAction.ActionIdentifier);
		}
		else
		{
			UnfavoriteActions.Add(InAction.ActionIdentifier);
		}
	}
	else
	{
		if(FavoriteActions.Contains(InAction.ActionIdentifier))
		{
			FavoriteActions.Remove(InAction.ActionIdentifier);
		}
		else
		{
			FavoriteActions.Add(InAction.ActionIdentifier);
		}
	}
}

FNiagaraFavoriteActionsProfile& UNiagaraEditorConfig::GetActionsProfile(FName ProfileName)
{
	return Favorites.GetActionsProfile(ProfileName);
}

UNiagaraEditorConfig* UNiagaraEditorConfig::Get()
{
	if(Instance.IsValid() == false)
	{
		Instance.Reset(NewObject<UNiagaraEditorConfig>());
		Instance->LoadEditorConfig();

		// EditorConfig serializes the whole Data struct and, unlike the old config-ini path, does not honor `transient`,
		// so restore session-only state by hand after loading.
		FNiagaraDebugHUDSettingsData Defaults;

		// Transient struct fields (e.g. bWidgetEnabled) reflect live runtime state; reset them generically off the struct's own flags so this stays correct as fields are added.
		for (TFieldIterator<FProperty> PropertyIt(FNiagaraDebugHUDSettingsData::StaticStruct()); PropertyIt; ++PropertyIt)
		{
			if (PropertyIt->HasAnyPropertyFlags(CPF_Transient))
			{
				PropertyIt->CopyCompleteValue(PropertyIt->ContainerPtrToValuePtr<void>(&Instance->Data), PropertyIt->ContainerPtrToValuePtr<void>(&Defaults));
			}
		}

		// Playback transport state is deliberately not sticky across sessions even though these fields persist.
		Instance->Data.PlaybackMode = Defaults.PlaybackMode;
		Instance->Data.bPlaybackRateEnabled = Defaults.bPlaybackRateEnabled;
		Instance->Data.bLoopEnabled = Defaults.bLoopEnabled;
	}

	return Instance.Get();
}

void UNiagaraEditorConfig::Shutdown()
{
	if(Instance != nullptr)
	{
		Instance->SaveEditorConfig();
		Instance.Reset();
	}
}

void UNiagaraEditorConfig::NotifyPropertyChanged()
{
	OnChangedDelegate.Broadcast();
	SaveEditorConfig();
}

void UNiagaraEditorConfig::RequestPlaybackStep()
{
	// The step request is momentary: pause, broadcast the frame count to the clients, then clear it so it does not re-trigger on later updates.
	Data.PlaybackMode = ENiagaraDebugPlaybackMode::Paused;
	Data.SetPlaybackStepFrames(FMath::Max(1, PlaybackStepFrameCount));
	NotifyPropertyChanged();
	Data.SetPlaybackStepFrames(0);
}
