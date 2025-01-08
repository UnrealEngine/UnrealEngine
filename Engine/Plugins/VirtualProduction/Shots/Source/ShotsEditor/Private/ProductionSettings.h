// Copyright Epic Games, Inc. All Rights Reserved.
#pragma  once

#include "Engine/DeveloperSettings.h"

#include "Misc/FrameRate.h"

#include "ProductionSettings.generated.h"

/**
 * Options for determining the hierarchical bias of subsequences
 */
UENUM()
enum class ESubsequencePriority : uint8
{
	TopDown,
	BottomUp
};

/**
 * Collection of production settings to override the project/editor behavior
 */
USTRUCT()
struct FCinematicProduction
{
	GENERATED_BODY()

public:
	FCinematicProduction();

	UPROPERTY(config, EditAnywhere, Category = "Default")
	FName ProductionName;

	/** The default frame rate to set for new Level Sequences */
	UPROPERTY(config, EditAnywhere, Category = "Default")
	FFrameRate DefaultDisplayRate;

	/** The default frame number (using the default frame rate) that new Level Sequences should start at */
	UPROPERTY(config, EditAnywhere, Category = "Default")
	int32 DefaultStartFrame;

	/** Controls whether subsequences override parent sequences, or vice versa */
	UPROPERTY(config, EditAnywhere, Category = "Default")
	ESubsequencePriority SubsequencePriority = ESubsequencePriority::BottomUp;
};

/**
 * Cinematic Production Settings
 */
UCLASS(config=Engine, defaultconfig)
class UProductionSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UProductionSettings() = default;

	//~ Begin UDeveloperSettings overrides
	virtual FName GetContainerName() const override;
	virtual FName GetCategoryName() const override;
	virtual FName GetSectionName() const override;
	//~ End UDeveloperSettings overrides

	//~ Begin UObject overrides
	virtual void PostInitProperties() override;
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
	//~ End UObject overrides

	/** Sets the active production based on the input production name */
	void SetActiveProduction(FName ProductionName);

private:
	/** Callback when a property of ULevelSequenceProjectSettings has changed */
	void OnLevelSequenceSettingChanged(UObject* Object, struct FPropertyChangedEvent& PropertyChangedEvent);

	/** Applies overrides to various sequencer settings based on the active production settings */
	void ApplySequencerSettingOverrides();

	/** Overrides the DefaultDisplayRate in the level sequence project settings based on the active production setting */
	void OverrideDefaultDisplayRate();

	/** Overrides the DefaultStartTime in the movie scene tools project settings based on the active production settings */
	void OverrideDefaultStartTime();

	/** Writes out the Hierarchical bias value (based on the Subsequence Priority setting) to EditorPerProjectUserSettings.ini */
	void OverrideSubsequenceHierarchicalBias();

	/** Set the active production name and write out the new value to EditorPerProjectUserSettings.ini */
	void SetActiveProductionName();

public:
	/** Name of the active production */
	UPROPERTY(VisibleAnywhere, Category = "Default", meta=(DisplayName="Active Production"))
	FName ActiveProductionName;

	/** List of available productions in this project */
	UPROPERTY(config, EditAnywhere, Category = "Default")
	TArray<FCinematicProduction> Productions;

private:
	/** Pointer to the active production (in the Productions array) */
	FCinematicProduction* ActiveProduction;

	/** Default value of DefaultDisplayRate in the level sequence project setting, used to reset it when there is no active production */
	FString DefaultDisplayRateProjectSetting;

	/** Original tooltip text for sequencer settings */
	FString OriginalDefaultDisplayRateTooltip;
	FString OriginalDefaultStartTimeTooltip;
};
