// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Subsystems/EngineSubsystem.h"

#include "LocalizationSubsystem.generated.h"

/** Fired whenever active localization data changes (culture switch, or loc data mounted/unmounted, e.g. by game feature plugins). */
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnLocalizationDataChangedDelegate);

UCLASS(MinimalAPI)
class ULocalizationSubsystem final : public UEngineSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem Interface
	ENGINE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	ENGINE_API virtual void Deinitialize() override;
	//~ End USubsystem Interface

	/** Broadcast on the game thread each time active localization data changes. */
	UPROPERTY(BlueprintAssignable, Category = "Utilities|Localization")
	FOnLocalizationDataChangedDelegate OnLocalizationDataChanged;

private:
	void HandleTextRevisionChanged();

	/** Handle for our subscription to OnTextRevisionChangedEvent, kept so we can unsubscribe on Deinitialize. */
	FDelegateHandle TextRevisionChangedHandle;
};
