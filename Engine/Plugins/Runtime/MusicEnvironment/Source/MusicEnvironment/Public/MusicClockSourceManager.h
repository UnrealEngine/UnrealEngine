// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameplayTagContainer.h"
#include "MusicEnvironmentClockSource.h"
#include "UObject/WeakInterfacePtr.h"

#include "MusicClockSourceManager.generated.h"

UCLASS(BlueprintType)
class MUSICENVIRONMENT_API UMusicClockSourceManager : public UObject
{
	GENERATED_BODY()
public:
	
	UFUNCTION(BlueprintCallable, Category="Music|Clock")
	TScriptInterface<IMusicEnvironmentClockSource> FindClock(const FGameplayTag& Tag, bool bExactMatch = true);

	UFUNCTION(BlueprintCallable, Category="Music|Clock")
	void AddTaggedClock(const FGameplayTag& Tag, TScriptInterface<IMusicEnvironmentClockSource> InClock);
	void AddTaggedClock(const FGameplayTag& Tag, UObject* InClock);

	UFUNCTION(BlueprintCallable, Category="Music|Clock")
	void RemoveTaggedClock(TScriptInterface<IMusicEnvironmentClockSource> InClock);
	void RemoveTaggedClock(UObject* InClock);

	UFUNCTION(BlueprintCallable, Category="Music|Clock")
	void RemoveClockWithTag(const FGameplayTag& Tag);

	UFUNCTION(BlueprintCallable, Category="Music|Clock")
	TScriptInterface<IMusicEnvironmentClockSource> GetGlobalMusicClockAuthority();

	UFUNCTION(BlueprintCallable, Category = "Music|Clock")
	bool PushGlobalMusicClockAuthority(TScriptInterface<IMusicEnvironmentClockSource> InClock);
	bool PushGlobalMusicClockAuthority(UObject* InClock);

	UFUNCTION(BlueprintCallable, Category = "Music|Clock")
	void RemoveGlobalClockAuthority(TScriptInterface<IMusicEnvironmentClockSource> InClock);
	void RemoveGlobalClockAuthority(UObject* InClock);

	UFUNCTION(BlueprintCallable, Category = "Music|Clock")
	void PopMusicClockAuthority();

private:
	TMap<FGameplayTag, TWeakInterfacePtr<IMusicEnvironmentClockSource>> TaggedClocks;
	TArray<TWeakInterfacePtr<IMusicEnvironmentClockSource>> GlobalClockSourceStack;

	void CleanMap();
	void CleanStack();
};
