// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "Engine/CancellableAsyncAction.h"
#include "GameplayTagContainer.h"
#include "Containers/Map.h"
#include "MusicEnvironmentClockSource.h"
#include "UObject/ObjectKey.h"
#include "UObject/ScriptInterface.h"
#include "UObject/WeakObjectPtr.h"

#include "MusicClockAsyncActions.generated.h"

#define UE_API MUSICENVIRONMENT_API

class UMusicClockWorldSubsystem;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FMusicClockFoundPin, FGameplayTag, Tag, TScriptInterface<IMusicEnvironmentClockSource>, Clock);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMusicClockAuthorityFoundPin, TScriptInterface<IMusicEnvironmentClockSource>, Clock);

/**
 * Reports what the registry holds now, then listens until it is done. Ends silently if the subsystem deinitializes first.
 * Listening needs a game instance to keep the action alive, so editor worlds only get the immediate report.
 */
UCLASS(Abstract, MinimalAPI)
class UMusicClockAsyncAction : public UCancellableAsyncAction
{
	GENERATED_BODY()

public:
	UE_API virtual void Activate() override;
	UE_API virtual void Cancel() override;

protected:
	/** Broadcasts Found for what the registry holds now. Returns true when the action is done. */
	virtual bool ReportMatches(UMusicClockWorldSubsystem& InSubsystem) PURE_VIRTUAL(UMusicClockAsyncAction::ReportMatches, return false;);
	virtual void StartListening(UMusicClockWorldSubsystem& InSubsystem) PURE_VIRTUAL(UMusicClockAsyncAction::StartListening, );
	virtual void StopListening(UMusicClockWorldSubsystem& InSubsystem) PURE_VIRTUAL(UMusicClockAsyncAction::StopListening, );

	UE_API void SetSubsystemFromContext(const UObject* WorldContextObject);

	/** Re-reads the registry instead of trusting the event, which a later queued change may have made stale. */
	UE_API void HandleRegistryChanged();

	/** True once cancelled or ended, including from inside a Found handler. */
	UE_API bool HasFinished() const;

private:
	void FindOrStartListening();
	void Finish();
	void FinishAndDestroy();

	TWeakObjectPtr<UMusicClockWorldSubsystem> Subsystem;
	FDelegateHandle DeinitializeHandle;
};

UCLASS(MinimalAPI)
class UAsyncAction_WaitForMusicClocksMatchingTag : public UMusicClockAsyncAction
{
	GENERATED_BODY()

public:
	/**
	 * Fires Found for each clock already registered under a matching tag, then for each one registered later, including a
	 * replacement under the same tag. Runs until cancelled unless bOnlyTriggerOnce.
	 * @param bExactMatch		Match Tag only, not its child tags.
	 * @param bOnlyTriggerOnce	End after the first Found. With child tags, which of several existing matches comes first is unspecified.
	 */
	UFUNCTION(BlueprintCallable, Category = "Music|Clock", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject"))
	static UE_API UAsyncAction_WaitForMusicClocksMatchingTag* WaitForMusicClocksMatchingTag(const UObject* WorldContextObject, FGameplayTag Tag, bool bExactMatch = true, bool bOnlyTriggerOnce = false);

	UE_API virtual void Activate() override;

	UPROPERTY(BlueprintAssignable)
	FMusicClockFoundPin Found;

protected:
	UE_API virtual bool ReportMatches(UMusicClockWorldSubsystem& InSubsystem) override;
	UE_API virtual void StartListening(UMusicClockWorldSubsystem& InSubsystem) override;
	UE_API virtual void StopListening(UMusicClockWorldSubsystem& InSubsystem) override;

private:
	void HandleClockChanged(const FGameplayTag& InTag, const TScriptInterface<IMusicEnvironmentClockSource>& InClock);

	FGameplayTag ListenTag;
	bool bListenExactMatch = true;
	bool bListenOnlyOnce = false;
	FDelegateHandle ClockChangedHandle;

	/** Each event re-reads every match, so only a tag whose clock changed is reported again. */
	TMap<FGameplayTag, FObjectKey> ReportedClocks;
};

UCLASS(MinimalAPI)
class UAsyncAction_FindOrWaitForGlobalMusicClockAuthority : public UMusicClockAsyncAction
{
	GENERATED_BODY()

public:
	/** Fires Found once, then ends. */
	UFUNCTION(BlueprintCallable, Category = "Music|Clock", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject"))
	static UE_API UAsyncAction_FindOrWaitForGlobalMusicClockAuthority* FindOrWaitForGlobalMusicClockAuthority(const UObject* WorldContextObject);

	UPROPERTY(BlueprintAssignable)
	FMusicClockAuthorityFoundPin Found;

protected:
	UE_API virtual bool ReportMatches(UMusicClockWorldSubsystem& InSubsystem) override;
	UE_API virtual void StartListening(UMusicClockWorldSubsystem& InSubsystem) override;
	UE_API virtual void StopListening(UMusicClockWorldSubsystem& InSubsystem) override;

private:
	void HandleAuthorityChanged(const TScriptInterface<IMusicEnvironmentClockSource>& InClock);

	FDelegateHandle AuthorityChangedHandle;
};

#undef UE_API
