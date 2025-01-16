// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/EngineSubsystem.h"
#include "UObject/Class.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakInterfacePtr.h"

#include "MusicEnvironmentSubsystem.generated.h"

// Forward Declarations
class IMusicEnvironmentMetronome;
class UMusicClockSourceManager;

UCLASS(BlueprintType, Category = "Music", DisplayName = "MusicEnvironmentSubsystem")
class MUSICENVIRONMENT_API UMusicEnvironmentSubsystem : public UEngineSubsystem
{
	GENERATED_BODY()
public:
	static UMusicEnvironmentSubsystem& Get();
	
	UFUNCTION(BlueprintCallable, Category = "Music|Clock")
	UMusicClockSourceManager* GetClockSourceManager();

	bool SetMetronomeClass(const UClass* InMetronomeType);

	UFUNCTION(BlueprintCallable, Category = "Music|Clock")
	bool CanSpawnMetronome() const;

	UFUNCTION(BlueprintCallable, Category = "Music|Clock")
	virtual TScriptInterface<IMusicEnvironmentMetronome> SpawnMetronome(UObject* Outer, FName Name = NAME_None);

private:
	UPROPERTY(Transient)
	TObjectPtr<UMusicClockSourceManager> ClockSourceManager;

	UPROPERTY(Transient)
	TSoftClassPtr<UObject> MetronomeType;
};

MUSICENVIRONMENT_API DECLARE_LOG_CATEGORY_EXTERN(LogMusicEnvironment, Log, All);
