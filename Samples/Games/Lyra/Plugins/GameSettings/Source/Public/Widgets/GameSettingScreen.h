// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CommonActivatableWidget.h"
#include "Components/SlateWrapperTypes.h"
#include "GameSettingRegistry.h"
#include "GameSettingRegistryChangeTracker.h"

#include "GameSettingScreen.generated.h"

#define UE_API GAMESETTINGS_API

class UGameSetting;
class UGameSettingCollection;
class UGameSettingPanel;
class UGameSettingSearchBox;
class UObject;
class UWidget;
struct FFrame;

enum class EGameSettingChangeReason : uint8;

/**
 * 
 */
UCLASS(MinimalAPI, Abstract, meta = (Category = "Settings", DisableNativeTick))
class UGameSettingScreen : public UCommonActivatableWidget
{
	GENERATED_BODY()
public:

protected:
	UE_API virtual void NativeOnInitialized() override;
	UE_API virtual void NativeOnActivated() override;
	UE_API virtual void NativeOnDeactivated() override;
	UE_API virtual UWidget* NativeGetDesiredFocusTarget() const override;

	UFUNCTION(BlueprintCallable)
	UE_API void NavigateToSetting(FName SettingDevName);

	UFUNCTION(BlueprintCallable)
	UE_API void NavigateToSettings(const TArray<FName>& SettingDevNames);

	/**
	 * Sets the search text used to filter the settings shown on the panel.  A non-empty search shows every
	 * registered setting (including settings on nested pages) whose name, group, or description matches the
	 * text.  Clearing the search restores whatever the screen was showing before the search began.
	 * Bound automatically to Settings_SearchBox when one exists, but callable directly from any text widget.
	 */
	UFUNCTION(BlueprintCallable)
	UE_API void SetSearchText(const FString& InSearchText);

	/** Gets the search text the settings are currently filtered by.  Empty when no search is active. */
	UFUNCTION(BlueprintCallable)
	FString GetSearchText() const { return SearchText; }

	UFUNCTION(BlueprintNativeEvent)
	UE_API void OnSettingsDirtyStateChanged(bool bSettingsDirty);
	virtual void OnSettingsDirtyStateChanged_Implementation(bool bSettingsDirty) { }

	UFUNCTION(BlueprintCallable)
	UE_API bool AttemptToPopNavigation();

	UFUNCTION(BlueprintCallable)
	UE_API UGameSettingCollection* GetSettingCollection(FName SettingDevName, bool& HasAnySettings); 

protected:
	virtual UGameSettingRegistry* CreateRegistry() PURE_VIRTUAL(, return nullptr;);

	template <typename GameSettingRegistryT = UGameSettingRegistry>
	GameSettingRegistryT* GetRegistry() const { return Cast<GameSettingRegistryT>(const_cast<UGameSettingScreen*>(this)->GetOrCreateRegistry()); }

	UFUNCTION(BlueprintCallable)
	UE_API virtual void CancelChanges();

	UFUNCTION(BlueprintCallable)
	UE_API virtual void ApplyChanges();

	UFUNCTION(BlueprintCallable)
	bool HaveSettingsBeenChanged() const { return ChangeTracker.HaveSettingsBeenChanged(); }

	UE_API void ClearDirtyState();

	UE_API void HandleSettingChanged(UGameSetting* Setting, EGameSettingChangeReason Reason);

	FGameSettingRegistryChangeTracker ChangeTracker;

private:
	UE_API UGameSettingRegistry* GetOrCreateRegistry();

	UFUNCTION()
	UE_API void HandleSearchTextChanged(const FText& InSearchText);

	/** The filter applied by the most recent navigation, restored when a search is cleared. */
	UPROPERTY(Transient)
	FGameSettingFilterState NavigationFilterState;

	/** The search text the settings are currently filtered by. */
	FString SearchText;

	/** The search box's authored visibility, reapplied on activation while Lyra.GameSettings.EnableSearch is on. */
	ESlateVisibility SearchBoxDefaultVisibility = ESlateVisibility::Visible;

private:	// Bound Widgets
	UPROPERTY(BlueprintReadOnly, meta = (BindWidget, BlueprintProtected = true, AllowPrivateAccess = true))
	TObjectPtr<UGameSettingPanel> Settings_Panel;

	/** Optional search bar.  When bound, typing filters the visible settings live. */
	UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional, BlueprintProtected = true, AllowPrivateAccess = true))
	TObjectPtr<UGameSettingSearchBox> Settings_SearchBox;

	UPROPERTY(Transient)
	mutable TObjectPtr<UGameSettingRegistry> Registry;
};

#undef UE_API
