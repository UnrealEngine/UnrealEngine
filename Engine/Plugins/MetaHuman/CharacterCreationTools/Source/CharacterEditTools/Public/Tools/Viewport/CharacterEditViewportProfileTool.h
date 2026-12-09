// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Tools/CharacterEditToolBase.h"
#include "Tools/Viewport/CharacterViewportDebugSettings.h"
#include "Tools/Viewport/CharacterViewportProfileConfig.h"
#include "UObject/ObjectPtr.h"
#include "ViewportProfiles/CharacterEditViewportProfileState.h"

#include "CharacterEditViewportProfileTool.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class ICharacterViewportProfileController;

USTRUCT(BlueprintType)
struct FCharacterEditViewportProfileToolInitParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Profile")
	TObjectPtr<UCharacterViewportProfileConfig> Config = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Profile")
	FCharacterEditViewportProfileState InitialState;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Profile")
	FName ToolName = TEXT("ViewportProfile");
};

/** Local preview edits, kept separate from the profile selection saved on the character. */
USTRUCT()
struct FCharacterEditViewportProfileWorkingState
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Post Process")
	FPostProcessSettings PostProcessSettings;

	UPROPERTY()
	TArray<FEngineShowFlagsSetting> ShowFlagSettings;
};

/** Viewport selection and temporary preview settings. Only State is saved on the character. */
UCLASS(BlueprintType, Transient, MinimalAPI)
class UCharacterEditViewportProfileTool : public UCharacterEditToolBase
{
	GENERATED_BODY()

public:
	using FInitParams = FCharacterEditViewportProfileToolInitParams;

	/** Initialize once. Missing saved profiles use the config default. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Profile")
	UE_API bool Initialize(const FCharacterEditViewportProfileToolInitParams& InParams);

	/** The profile a state naming InProfileName shows: that profile if the config has it, otherwise the config's default. */
	UE_API FName ResolveProfileName(FName InProfileName) const;

	/** Null restores and detaches. Detach or shut down before destroying the controller. */
	UE_API void SetViewportController(ICharacterViewportProfileController* InController);

	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Viewport Profile")
	UE_API bool HasViewportController() const;

	/** Select with undo support. Reject unknown keys; leave the config unchanged. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Profile")
	UE_API bool SetActiveProfile(FName InProfileName);

	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Profile")
	UE_API bool ResetToDefaultProfile();

	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Viewport Profile")
	UE_API FName GetActiveProfileName() const;

	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Viewport Profile")
	UE_API FText GetActiveDisplayName() const;

	/** Profiles in config order. The config owns the returned data. */
	UE_API TConstArrayView<FCharacterEditViewportProfile> GetProfiles() const;

	UE_API const FCharacterEditViewportProfile* GetActiveProfile() const;

	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Viewport Profile")
	UE_API UCharacterViewportProfileConfig* GetConfig() const;

	/** Shared texture streaming boost, clamped to 1-5. */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Viewport Profile")
	UE_API int32 GetTextureStreamingBoost() const;

	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Viewport Profile")
	UE_API const FCharacterEditViewportProfileState& GetState() const;

	/** Restore selection without undo or commit. Missing profiles use the default. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Profile")
	UE_API void SetState(const FCharacterEditViewportProfileState& InState);

	/**
	 * Targets last supplied through SetDebugParts, in host order, with defaults resolved from the config by name.
	 * Unaffected by profile changes or undo.
	 */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Viewport Debug")
	UE_API const TArray<FCharacterViewportDebugPartDefinition>& GetDebugParts() const;

	/**
	 * Replace the host's debug targets. Targets matching a config entry by name use its defaults and label;
	 * others use default settings and the host label. Settings of targets that remain are preserved, removed
	 * targets are dropped. Empty or duplicate names are skipped. Not recorded in the undo history.
	 */
	UE_API void SetDebugParts(TConstArrayView<FCharacterViewportDebugPart> InParts);

	/** Is a configured target currently available through the attached viewport? */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Viewport Debug")
	UE_API bool IsDebugPartAvailable(FName InPart) const;

	/** Does the attached viewport's global Bones flag override selective bone drawing? */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Viewport Debug")
	UE_API bool AreGlobalBonesEnabled() const;

	/** Current transient debug settings; these are not saved to character state or config. */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Viewport Debug")
	UE_API const FCharacterViewportDebugSettings& GetDebugSettings() const;

	/** Read one target's current settings. Returns false and leaves OutSettings unchanged for unknown names. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Debug")
	UE_API bool GetDebugPartSettings(FName InPart, FCharacterViewportDebugPartSettings& OutSettings) const;

	/** Update a configured target with undo support. Unknown names are rejected. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Debug")
	UE_API bool SetDebugPartSettings(FName InPart, const FCharacterViewportDebugPartSettings& InSettings);

	/** Restore each target's initialization defaults. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Debug")
	UE_API void ResetDebugSettings();

	/** Has the viewport changed from the selected profile's defaults? */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Viewport Profile")
	UE_API bool HasViewportProfileChanges() const;

	UFUNCTION(BlueprintPure, Category = "CharacterEdit|Viewport Profile")
	UE_API const FPostProcessSettings& GetPostProcessSettings() const;

	/** Edit preview post processing; do not change the config or save character state. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Profile")
	UE_API void SetPostProcessSettings(const FPostProcessSettings& InSettings);

	/** Current working show-flag overrides, including the selected profile's authored values. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Profile")
	UE_API const TArray<FEngineShowFlagsSetting>& GetShowFlagSettings() const;

	/** Replace working show-flag overrides. Unknown names are rejected; duplicate names use the last value. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Profile")
	UE_API bool SetShowFlagSettings(const TArray<FEngineShowFlagsSetting>& InSettings);

	/** Set or remove one working show-flag override. These are transient preview edits, never character commits. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Profile")
	UE_API bool SetShowFlagOverride(const FString& InShowFlagName, bool bEnabled);

	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Profile")
	UE_API bool RemoveShowFlagOverride(const FString& InShowFlagName);

	/** Read the effective viewport value, or the working override when detached. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Profile")
	UE_API bool TryGetEffectiveShowFlag(const FString& InShowFlagName, bool& bOutEnabled) const;

	/** Restore selected profile show flags without changing post processing or selection. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Profile")
	UE_API void ResetShowFlagSettings();

	/** Restore the current profile's defaults without changing selection. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Profile")
	UE_API void RefreshViewport();

	/** Restore and detach the viewport. This tool cannot be restarted. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Viewport Profile")
	UE_API virtual void Shutdown() override;

#if WITH_EDITOR
	UE_API virtual void PreEditChange(FProperty* PropertyAboutToChange) override;
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	UE_API virtual void PostEditUndo() override;
#endif

protected:
	UE_API virtual void ReconcileAfterUndo() override;

private:
	void ApplyToViewport();
	void ApplyPostProcessSettings();
	void ApplyShowFlagSettings();
	void RestoreAuthoredPreviewSettings();
	void ApplyDebugSettings();
	void ReconcileDebugSettingsWithParts();
	static FCharacterViewportDebugPartSettings SanitizeDebugPartSettings(const FCharacterViewportDebugPartSettings& InSettings);

	/** Transactional preview edits; only post processing is exposed in the details UI. */
	UPROPERTY(EditAnywhere, Transient, Category = "State", meta = (ShowOnlyInnerProperties))
	FCharacterEditViewportProfileWorkingState WorkingState;

	/** Transient debug overrides; not saved on the character or profile config. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "State")
	FCharacterViewportDebugSettings DebugSettings;

	/**
	 * The generation of the target each DebugSettings entry was stored for. Transactional like DebugSettings, so an
	 * undo restores both and ReconcileDebugSettingsWithParts can tell entries that belong to a previous incarnation
	 * of a target (removed, then added again) from entries of the current one.
	 */
	UPROPERTY(Transient)
	TMap<FName, int32> DebugSettingsGenerations;

	/** The current generation of each target; a target that leaves the host's list and returns gets a new one. */
	UPROPERTY(Transient, NonTransactional)
	TMap<FName, int32> DebugPartGenerations;

	UPROPERTY(Transient, NonTransactional)
	int32 LastDebugPartGeneration = 0;

	/** Resolved host targets; see SetDebugParts. */
	UPROPERTY(Transient, NonTransactional)
	TArray<FCharacterViewportDebugPartDefinition> DebugParts;

	UPROPERTY(Transient, NonTransactional)
	FName AppliedProfileName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "State", meta = (AllowPrivateAccess = "true"))
	FCharacterEditViewportProfileState State;

	UPROPERTY(Transient, NonTransactional)
	TObjectPtr<UCharacterViewportProfileConfig> Config;

	UPROPERTY(Transient, NonTransactional)
	bool bInitialized = false;

	UPROPERTY(Transient, NonTransactional)
	bool bShutDown = false;

	ICharacterViewportProfileController* ViewportController = nullptr;
};

#undef UE_API
