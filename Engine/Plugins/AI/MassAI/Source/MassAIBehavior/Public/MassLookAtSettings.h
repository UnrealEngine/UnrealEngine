// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Delegates/DelegateCombinations.h"
#include "Engine/DeveloperSettings.h"
#include "MassLookAtTypes.h"
#include "MassLookAtSettings.generated.h"

DECLARE_MULTICAST_DELEGATE(FOnMassLookAtPrioritiesChanged);

/**
 * Implements the settings for the MassLookAt module.
 */
UCLASS(MinimalAPI, config = Plugins, defaultconfig, DisplayName = "Mass LookAt")
class UMassLookAtSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	explicit UMassLookAtSettings(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

#if WITH_EDITOR
	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
#endif

	MASSAIBEHAVIOR_API void GetValidPriorityInfos(TArray<FMassLookAtPriorityInfo>& OutInfos) const;

	static MASSAIBEHAVIOR_API FOnMassLookAtPrioritiesChanged OnMassLookAtPrioritiesChanged;

protected:

	UPROPERTY(EditAnywhere, config, Category = LookAt)
	FMassLookAtPriorityInfo Priorities[static_cast<int32>(EMassLookAtPriorities::MaxPriorities)];
};