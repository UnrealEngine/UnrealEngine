// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "EditorConfigBase.h"
#include "Misc/NotifyHook.h"
#include "NiagaraDebuggerCommon.h"
#include "NiagaraEditorConfig.generated.h"

#define UE_API NIAGARAEDITOR_API

USTRUCT()
struct FNiagaraActionIdentifier
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FName> Names;

	UPROPERTY()
	TArray<FGuid> Guids;

	bool IsValid() const
	{
		return Guids.Num() > 0 || Names.Num() > 0;
	}

	bool operator==(const FNiagaraActionIdentifier& OtherIdentity) const
	{
		if(Guids.Num() != OtherIdentity.Guids.Num() || Names.Num() != OtherIdentity.Names.Num())
		{
			return false;
		}

		for(int32 GuidIndex = 0; GuidIndex < Guids.Num(); GuidIndex++)
		{
			if(Guids[GuidIndex] != OtherIdentity.Guids[GuidIndex])
			{
				return false;
			}
		}

		for(int32 NameIndex = 0; NameIndex < Names.Num(); NameIndex++)
		{
			if(!Names[NameIndex].IsEqual(OtherIdentity.Names[NameIndex]))
			{
				return false;
			}
		}

		return true;
	}

	bool operator!=(const FNiagaraActionIdentifier& OtherIdentity) const
	{
		return !(*this == OtherIdentity);
	}
};

inline uint32 GetTypeHash(const FNiagaraActionIdentifier& Identity)
{
	uint32 Hash = 0;

	for(const FGuid& Guid : Identity.Guids)
	{
		Hash = HashCombine(Hash, GetTypeHash(Guid));
	}

	for(const FName& Name : Identity.Names)
	{
		Hash = HashCombine(Hash, GetTypeHash(Name));
	}

	return Hash;
}

struct FNiagaraFavoritesActionData
{
	FNiagaraActionIdentifier ActionIdentifier;
	bool bFavoriteByDefault = false;
};

USTRUCT()
struct FNiagaraFavoriteActionsProfile
{
	GENERATED_BODY()
public:

	UE_API bool IsFavorite(FNiagaraFavoritesActionData InAction);
	UE_API void ToggleFavoriteAction(FNiagaraFavoritesActionData InAction);

private:
	/** Explicitly favorited actions */
	UPROPERTY()
	TSet<FNiagaraActionIdentifier> FavoriteActions;

	/** For unfavorited actions */
	UPROPERTY()
	TSet<FNiagaraActionIdentifier> UnfavoriteActions;
};

/** Favorite-action profiles, grouped so the rest of the Niagara editor config stays uncluttered. */
USTRUCT()
struct FNiagaraFavoritesConfig
{
	GENERATED_BODY()

	bool HasActionsProfile(FName ProfileName) const { return Profiles.Contains(ProfileName); }
	FNiagaraFavoriteActionsProfile& GetActionsProfile(FName ProfileName) { return Profiles.FindOrAdd(ProfileName); }

private:
	UPROPERTY()
	TMap<FName, FNiagaraFavoriteActionsProfile> Profiles;
};

/** Which sim cache buffer the Attribute Spreadsheet is viewing. */
UENUM()
enum class ENiagaraSimCacheBufferSelection : uint8
{
	SystemInstance,
	Emitter,
	DataInterface,
	DebugData
};

/** Hidden (unchecked) attributes for one sim cache buffer; anything not listed stays visible, matching the all-visible default. */
USTRUCT()
struct FNiagaraSimCacheBufferViewState
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FName> HiddenAttributes;
};

/** Persisted Attribute Spreadsheet state for one source asset: selected buffer, sort, and per-buffer attribute visibility. */
USTRUCT()
struct FNiagaraSimCacheViewState
{
	GENERATED_BODY()

	UPROPERTY()
	ENiagaraSimCacheBufferSelection SelectedBufferType = ENiagaraSimCacheBufferSelection::SystemInstance;

	/** Emitter name (Emitter) or data interface variable name (DataInterface); unused for the other buffer types. */
	UPROPERTY()
	FName SelectedBufferName;

	/** NAME_None keeps the default instance order. */
	UPROPERTY()
	FName SortColumn;

	UPROPERTY()
	bool bSortAscending = true;

	/** Attribute visibility keyed by buffer name (the system buffer and each emitter). */
	UPROPERTY()
	TMap<FName, FNiagaraSimCacheBufferViewState> BufferVisibility;
};

/** Attribute Spreadsheet / Sim Cache view persistence, grouped to keep the rest of the editor config uncluttered: per-source-asset view state plus global capture preferences. */
USTRUCT()
struct FNiagaraSimCacheConfig
{
	GENERATED_BODY()

	const FNiagaraSimCacheViewState* FindViewState(const FSoftObjectPath& SourceAsset) const { return ViewStateByAsset.Find(SourceAsset); }
	FNiagaraSimCacheViewState& FindOrAddViewState(const FSoftObjectPath& SourceAsset) { return ViewStateByAsset.FindOrAdd(SourceAsset); }

	/** Global capture preferences (capture workflow, not per asset). */
	UPROPERTY()
	bool bMultiFrameCapture = false;

	UPROPERTY()
	int32 CaptureFrameCount = 5;

private:
	UPROPERTY()
	TMap<FSoftObjectPath, FNiagaraSimCacheViewState> ViewStateByAsset;
};

/**
 * The single home for editor-only Niagara configuration persisted via the EditorConfig system.
 * Owns the action-favorites profiles and the debug HUD settings. The debug HUD data is also the
 * payload broadcast to debugger clients (defined in the runtime module as FNiagaraDebugHUDSettingsData);
 * this object just persists/edits the editor-side copy and notifies listeners on change.
 */
UCLASS(MinimalAPI, EditorConfig="NiagaraEditor")
class UNiagaraEditorConfig : public UEditorConfigBase, public FNotifyHook
{
	GENERATED_BODY()

public:
	static UE_API UNiagaraEditorConfig* Get();
	/** Returns the existing instance without creating one. Use on teardown paths so we don't resurrect the singleton after Shutdown(). */
	static UNiagaraEditorConfig* GetIfValid() { return Instance.Get(); }
	static UE_API void Shutdown();

	// Action favorites.
	bool HasActionsProfile(FName ProfileName) const { return Favorites.HasActionsProfile(ProfileName); }
	UE_API FNiagaraFavoriteActionsProfile& GetActionsProfile(FName ProfileName);

	// Attribute Spreadsheet / Sim Cache view state.
	FNiagaraSimCacheConfig& GetSimCacheConfig() { return SimCache; }
	/** Persists the config to disk; call after mutating the sim cache config. */
	void SaveSimCacheConfig() { SaveEditorConfig(); }

	// Debug HUD settings.
	DECLARE_MULTICAST_DELEGATE(FOnChanged);
	FOnChanged OnChangedDelegate;

	/** Broadcasts OnChangedDelegate and persists the config. Call after mutating Data. */
	UE_API void NotifyPropertyChanged();

	/** Pause and queue a one-shot advance of PlaybackStepFrameCount frames; encapsulates the momentary set/broadcast/reset of the step request. */
	UE_API void RequestPlaybackStep();

	// FNotifyHook, so the debug HUD details view auto-saves edits.
	virtual void NotifyPreChange(FProperty*) override {}
	virtual void NotifyPostChange(const FPropertyChangedEvent&, FProperty*) override { NotifyPropertyChanged(); }
	virtual void NotifyPreChange(class FEditPropertyChain*) override {}
	virtual void NotifyPostChange(const FPropertyChangedEvent&, class FEditPropertyChain*) override { NotifyPropertyChanged(); }

	// Edited via a details view scoped to this struct (FStructOnScope over Data), so sibling config such as Favorites never shows in the debug HUD panel.
	UPROPERTY(EditAnywhere, Category = "Settings", meta=(EditorConfig, ShowOnlyInnerProperties))
	FNiagaraDebugHUDSettingsData Data;

	// How many frames the debugger Step control advances per use. Editor-only preference, not part of the debug HUD message payload.
	UPROPERTY(meta=(EditorConfig))
	int32 PlaybackStepFrameCount = 1;

private:
	UPROPERTY(meta=(EditorConfig))
	FNiagaraFavoritesConfig Favorites;

	UPROPERTY(meta=(EditorConfig))
	FNiagaraSimCacheConfig SimCache;

	static UE_API TStrongObjectPtr<UNiagaraEditorConfig> Instance;
};

#undef UE_API
