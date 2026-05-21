// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Engine/DeveloperSettings.h"
#include "Logging/LogVerbosity.h"
#include "UObject/NameTypes.h"
#include "RewindDebuggerVLogSettings.generated.h"

/**
 * Settings for the Rewind Debugger Visual Logger integration.
 */
UCLASS(Config=EditorPerProjectUserSettings, meta=(DisplayName="Rewind Debugger - Visual Logging"))
class URewindDebuggerVLogSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	URewindDebuggerVLogSettings();

#if WITH_EDITOR
	virtual FText GetSectionText() const override;
	virtual FText GetSectionDescription() const override;
#endif

	virtual FName GetCategoryName() const override;
	virtual void PostInitProperties() override;

	UE_DEPRECATED(5.8, "Use DisplayCategoryVerbosities via Get/SetCategoryVerbosity instead.")
	UPROPERTY(Config, meta = (DeprecatedProperty, DeprecationMessage = "Use DisplayCategoryVerbosities instead."))
	uint8 DisplayVerbosity = ELogVerbosity::Display;

	UE_DEPRECATED(5.9, "Use UVisualLoggerUserSettings::DisplayCategoryStates instead.")
	UPROPERTY(Config, meta = (DeprecatedProperty, DeprecationMessage = "Use UVisualLoggerUserSettings::DisplayCategoryStates instead."))
	TSet<FName> DisplayCategories;

	UE_DEPRECATED(5.9, "Use UVisualLoggerUserSettings::DisplayCategoryStates instead.")
	UPROPERTY(Config, meta = (DeprecatedProperty, DeprecationMessage = "Use UVisualLoggerUserSettings::DisplayCategoryStates instead."))
	TMap<FName, uint8> DisplayCategoryVerbosities;

	/**
	 * When true (default), live immediate-render only draws shapes whose owner is selected in the RewindDebugger track tree.
	 * Set to 'false' to render every VLog entry regardless of selection - useful when debugging without first configuring track selection.
	 */
	UPROPERTY(EditAnywhere, Config, Category = VisualLogger, meta = (DisplayName = "Selected Objects Only"))
	bool bSelectedObjectsOnly = true;

	static TNotNull<URewindDebuggerVLogSettings*> Get();
};
