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
	virtual void PostLoad() override;
	void ToggleCategory(FName Category);

	UE_DEPRECATED(5.8, "Use DisplayCategoryVerbosities via Get/SetCategoryVerbosity instead.")
	UPROPERTY(Config, meta = (DeprecatedProperty, DeprecationMessage = "Use DisplayCategoryVerbosities instead."))
	uint8 DisplayVerbosity = ELogVerbosity::Display;

	/** Display Visual Logger shapes in these categories. */
	UPROPERTY(EditAnywhere, Config, Category = VisualLogger)
	TSet<FName> DisplayCategories;

	/** Per-category display verbosity. Categories without an entry default to ELogVerbosity::Display. */
	UPROPERTY(EditAnywhere, Config, Category = VisualLogger)
	TMap<FName, uint8> DisplayCategoryVerbosities;

	/**
	 * When true (default), live immediate-render only draws shapes whose owner is selected in the RewindDebugger track tree.
	 * Set to 'false' to render every VLog entry regardless of selection - useful when debugging without first configuring track selection.
	 */
	UPROPERTY(EditAnywhere, Config, Category = VisualLogger, meta = (DisplayName = "Selected Objects Only"))
	bool bSelectedObjectsOnly = true;

	void SetCategoryVerbosity(FName Category, ELogVerbosity::Type Verbosity);
	ELogVerbosity::Type GetCategoryVerbosity(FName Category) const;

	static TNotNull<URewindDebuggerVLogSettings*> Get();
};
