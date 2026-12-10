// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameplayTagContainer.h"
#include "MusicEnvironmentClockSource.h"
#include "UObject/WeakInterfacePtr.h"

#include "MusicClockSourceManager.generated.h"

#define UE_API MUSICENVIRONMENT_API

/** Deprecated: use UMusicClockWorldSubsystem, which doesn't share this registry. */
UCLASS(MinimalAPI, BlueprintType)
class UMusicClockSourceManager : public UObject
{
	GENERATED_BODY()
public:

	UE_DEPRECATED(6.0, "Use UMusicClockWorldSubsystem::FindClocksMatching.")
	UFUNCTION(BlueprintCallable, Category="Music|Clock", meta = (DeprecatedFunction, DeprecationMessage = "Use FindClocksMatching on the Music Clock World Subsystem."))
	UE_API TScriptInterface<IMusicEnvironmentClockSource> FindClock(const FGameplayTag& Tag, bool bExactMatch = true);

	UE_DEPRECATED(6.0, "Use UMusicClockWorldSubsystem::AddTaggedClock.")
	UFUNCTION(BlueprintCallable, Category="Music|Clock", meta = (DeprecatedFunction, DeprecationMessage = "Use AddTaggedClock on the Music Clock World Subsystem."))
	UE_API void AddTaggedClock(const FGameplayTag& Tag, TScriptInterface<IMusicEnvironmentClockSource> InClock);
	UE_DEPRECATED(6.0, "Use UMusicClockWorldSubsystem::AddTaggedClock.")
	UE_API void AddTaggedClock(const FGameplayTag& Tag, UObject* InClock);

	UE_DEPRECATED(6.0, "Use UMusicClockWorldSubsystem::RemoveTaggedClock.")
	UFUNCTION(BlueprintCallable, Category="Music|Clock", meta = (DeprecatedFunction, DeprecationMessage = "Use RemoveTaggedClock on the Music Clock World Subsystem."))
	UE_API void RemoveTaggedClock(TScriptInterface<IMusicEnvironmentClockSource> InClock);
	UE_DEPRECATED(6.0, "Use UMusicClockWorldSubsystem::RemoveTaggedClock.")
	UE_API void RemoveTaggedClock(UObject* InClock);

	UE_DEPRECATED(6.0, "Use UMusicClockWorldSubsystem::RemoveClockWithTag.")
	UFUNCTION(BlueprintCallable, Category="Music|Clock", meta = (DeprecatedFunction, DeprecationMessage = "Use RemoveClockWithTag on the Music Clock World Subsystem."))
	UE_API void RemoveClockWithTag(const FGameplayTag& Tag);

	UE_DEPRECATED(6.0, "Use UMusicClockWorldSubsystem::GetGlobalMusicClockAuthority.")
	UFUNCTION(BlueprintCallable, Category="Music|Clock", meta = (DeprecatedFunction, DeprecationMessage = "Use GetGlobalMusicClockAuthority on the Music Clock World Subsystem."))
	UE_API TScriptInterface<IMusicEnvironmentClockSource> GetGlobalMusicClockAuthority();

	UE_DEPRECATED(6.0, "Use UMusicClockWorldSubsystem::PushGlobalMusicClockAuthority.")
	UFUNCTION(BlueprintCallable, Category = "Music|Clock", meta = (DeprecatedFunction, DeprecationMessage = "Use PushGlobalMusicClockAuthority on the Music Clock World Subsystem."))
	UE_API bool PushGlobalMusicClockAuthority(TScriptInterface<IMusicEnvironmentClockSource> InClock);
	UE_DEPRECATED(6.0, "Use UMusicClockWorldSubsystem::PushGlobalMusicClockAuthority.")
	UE_API bool PushGlobalMusicClockAuthority(UObject* InClock);

	UE_DEPRECATED(6.0, "Use UMusicClockWorldSubsystem::RemoveGlobalClockAuthority.")
	UFUNCTION(BlueprintCallable, Category = "Music|Clock", meta = (DeprecatedFunction, DeprecationMessage = "Use RemoveGlobalClockAuthority on the Music Clock World Subsystem."))
	UE_API void RemoveGlobalClockAuthority(TScriptInterface<IMusicEnvironmentClockSource> InClock);
	UE_DEPRECATED(6.0, "Use UMusicClockWorldSubsystem::RemoveGlobalClockAuthority.")
	UE_API void RemoveGlobalClockAuthority(UObject* InClock);

	UE_DEPRECATED(6.0, "Use UMusicClockWorldSubsystem::PopMusicClockAuthority.")
	UFUNCTION(BlueprintCallable, Category = "Music|Clock", meta = (DeprecatedFunction, DeprecationMessage = "Use PopMusicClockAuthority on the Music Clock World Subsystem."))
	UE_API void PopMusicClockAuthority();

private:
	TMap<FGameplayTag, TWeakInterfacePtr<IMusicEnvironmentClockSource>> TaggedClocks;
	TArray<TWeakInterfacePtr<IMusicEnvironmentClockSource>> GlobalClockSourceStack;

	void CleanMap();
	void CleanStack();
};

#undef UE_API
