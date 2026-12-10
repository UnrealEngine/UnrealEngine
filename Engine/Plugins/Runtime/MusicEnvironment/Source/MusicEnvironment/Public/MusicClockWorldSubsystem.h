// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "GameplayTagContainer.h"
#include "MusicEnvironmentClockSource.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/Function.h"
#include "UObject/ObjectKey.h"
#include "UObject/ScriptInterface.h"
#include "UObject/WeakInterfacePtr.h"

#include "MusicClockWorldSubsystem.generated.h"

#define UE_API MUSICENVIRONMENT_API

USTRUCT(BlueprintType)
struct FTaggedMusicClock
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Music|Clock")
	FGameplayTag Tag;

	UPROPERTY(BlueprintReadOnly, Category = "Music|Clock")
	TScriptInterface<IMusicEnvironmentClockSource> Clock;
};

DECLARE_MULTICAST_DELEGATE_TwoParams(FOnTaggedClockChanged, const FGameplayTag& /*Tag*/, const TScriptInterface<IMusicEnvironmentClockSource>& /*Clock*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnMusicClockAuthorityChanged, const TScriptInterface<IMusicEnvironmentClockSource>& /*Clock*/);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnTaggedMusicClockAddedDynamic, FGameplayTag, Tag, TScriptInterface<IMusicEnvironmentClockSource>, Clock);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnTaggedMusicClockRemovedDynamic, FGameplayTag, Tag);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnMusicClockAuthorityChangedDynamic, TScriptInterface<IMusicEnvironmentClockSource>, Clock);

/**
 * Per-world tagged clocks + global authority stack (top wins).
 * Changes made from a handler apply immediately but broadcast after the current broadcast, in order.
 */
UCLASS(MinimalAPI)
class UMusicClockWorldSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UE_API UMusicClockWorldSubsystem* Get(const UObject* WorldContextObject);

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Music|Clock")
	UE_API TArray<FTaggedMusicClock> GetAllTaggedClocks() const;

	/** A tag holds at most one clock, so an exact match returns at most one. */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Music|Clock")
	UE_API TArray<FTaggedMusicClock> FindClocksMatching(const FGameplayTag& Tag, bool bExactMatch = true) const;

	/** Replaces existing. False if invalid or other world. */
	UFUNCTION(BlueprintCallable, Category = "Music|Clock")
	UE_API bool AddTaggedClock(const FGameplayTag& Tag, TScriptInterface<IMusicEnvironmentClockSource> InClock);
	UE_API bool AddTaggedClock(const FGameplayTag& Tag, UObject* InClock);

	/** Removes from every tag. */
	UFUNCTION(BlueprintCallable, Category = "Music|Clock")
	UE_API void RemoveTaggedClock(TScriptInterface<IMusicEnvironmentClockSource> InClock);
	UE_API void RemoveTaggedClock(UObject* InClock);

	UFUNCTION(BlueprintCallable, Category = "Music|Clock")
	UE_API void RemoveClockWithTag(const FGameplayTag& Tag);

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Music|Clock")
	UE_API TScriptInterface<IMusicEnvironmentClockSource> GetGlobalMusicClockAuthority() const;

	/** False if invalid or other world. */
	UFUNCTION(BlueprintCallable, Category = "Music|Clock")
	UE_API bool PushGlobalMusicClockAuthority(TScriptInterface<IMusicEnvironmentClockSource> InClock);
	UE_API bool PushGlobalMusicClockAuthority(UObject* InClock);

	/** Removes all its stack entries. */
	UFUNCTION(BlueprintCallable, Category = "Music|Clock")
	UE_API void RemoveGlobalClockAuthority(TScriptInterface<IMusicEnvironmentClockSource> InClock);
	UE_API void RemoveGlobalClockAuthority(UObject* InClock);

	UFUNCTION(BlueprintCallable, Category = "Music|Clock")
	UE_API void PopMusicClockAuthority();

	/** Clock null when the tag no longer has one. Dead clocks reported by next Tick. */
	FOnTaggedClockChanged OnTaggedClockChanged;

	/** Clock null when there's no authority. */
	FOnMusicClockAuthorityChanged OnAuthorityChanged;

	/** Changes only, no replay on bind. Find Or Wait For Music Clock also covers existing clocks. */
	UPROPERTY(BlueprintAssignable, Category = "Music|Clock", meta = (DisplayName = "On Tagged Clock Added"))
	FOnTaggedMusicClockAddedDynamic OnTaggedClockAddedBP;

	/** Dead clocks reported by next Tick. */
	UPROPERTY(BlueprintAssignable, Category = "Music|Clock", meta = (DisplayName = "On Tagged Clock Removed"))
	FOnTaggedMusicClockRemovedDynamic OnTaggedClockRemovedBP;

	/** Clock null when there's no authority. No replay on bind. */
	UPROPERTY(BlueprintAssignable, Category = "Music|Clock", meta = (DisplayName = "On Authority Changed"))
	FOnMusicClockAuthorityChangedDynamic OnAuthorityChangedBP;

	FSimpleMulticastDelegate OnDeinitialize;

	/**
	 * Runs Function now, or after queued broadcasts if called from a handler. Changes it makes broadcast after it returns.
	 * Read state and bind in here so broadcasts of earlier changes don't arrive after the read.
	 */
	UE_API void RunInBroadcastOrder(TFunction<void()>&& Function);

	UE_API virtual void Deinitialize() override;
	UE_API virtual void Tick(float DeltaTime) override;
	UE_API virtual bool IsTickable() const override;
	virtual bool IsTickableInEditor() const override { return true; }
	virtual bool IsTickableWhenPaused() const override { return true; }
	UE_API virtual TStatId GetStatId() const override;

protected:
	UE_API virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	bool CanRegisterClock(const UObject* InClock, const TCHAR* Caller) const;
	void BroadcastTaggedClockChanged(const FGameplayTag& Tag, UObject* Clock);
	void BroadcastAuthorityIfChanged();
	UObject* GetLiveTaggedClock(const FGameplayTag& Tag) const;

	TMap<FGameplayTag, TWeakInterfacePtr<IMusicEnvironmentClockSource>> TaggedClocks;
	TArray<TWeakInterfacePtr<IMusicEnvironmentClockSource>> GlobalClockSourceStack;

	TArray<TFunction<void()>> PendingFunctions;
	bool bIsRunningPending = false;

	// Still identifies the authority after it dies, which null-vs-null comparison can't.
	FObjectKey LastAuthority;
};

#undef UE_API
