// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/EnumAsByte.h"
#include "Delegates/Delegate.h"
#include "Engine/DeveloperSettings.h"
#include "Framework/Text/TextLayout.h"
#include "Settings/SoundDashboardSettings.h"
#include "Settings/VisibleColumnsSettings.h"

#include "AudioModulationInsightsSettings.generated.h"

// Field-toggle state for the Destinations search box
USTRUCT()
struct FAudioModulationDestinationSearchFields
{
	GENERATED_BODY()

	UPROPERTY(config)
	bool bAsset = true;

	UPROPERTY(config)
	bool bDestination = true;
};

// Controls which columns are visible in the modulator tables
USTRUCT()
struct FAudioModulationVisibleColumns : public FVisibleColumnsSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	bool bModulatorID = false;

	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	bool bModulatorName = true;

	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	bool bModulatorType = true;

	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	bool bModulatorValue = true;

	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	bool bBypassed = true;

	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	bool bSoloed = true;

	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	bool bMuted = true;

	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	bool bAsset = true;

	virtual const FProperty* FindProperty(const FName& PropertyName) const override
	{
		return StaticStruct()->FindPropertyByName(PropertyName);
	}
};

// Controls which columns are visible in the Destinations table
USTRUCT()
struct FAudioModulationDestinationVisibleColumns : public FVisibleColumnsSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	bool bModulationDestinationAsset = true;

	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	bool bModulationDestinationType = true;

	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	bool bModulationDestination = true;

	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	bool bModulationDestinationValue = true;

	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	bool bModulationDestinationReference = true;

	virtual const FProperty* FindProperty(const FName& PropertyName) const override
	{
		return StaticStruct()->FindPropertyByName(PropertyName);
	}
};

UCLASS(MinimalAPI, config = EditorPerProjectUserSettings)
class UAudioModulationInsightsSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override;

#if WITH_EDITOR
	virtual FText GetSectionText() const override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;

	// Broadcast when a property is edited via the Editor Preferences panel so live views can refresh
	static inline FSimpleMulticastDelegate OnSettingsChanged;
#endif // WITH_EDITOR

	// Persists a single config property of this class to the per-user config file
	void SavePropertyToConfigFile(const FName InPropertyName);

	// Text justification of the name columns across the Modulation dashboard tables
	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard", meta = (DisplayName = "Name Justification", ValidEnumValues = "Left, Right"))
	TEnumAsByte<ETextJustify::Type> NameJustification = ETextJustify::Left;

	// Whether volume values in the Destinations table are shown in decibels or linear scale
	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard", meta = (DisplayName = "Volume Display Mode"))
	EAudioAmplitudeDisplayMode VolumeDisplayMode = EAudioAmplitudeDisplayMode::Decibels;

	// Which fields the Destinations search box filters against
	UPROPERTY(config)
	FAudioModulationDestinationSearchFields DestinationsSearchFields;

	// Which columns are visible in the main Modulation table
	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	FAudioModulationVisibleColumns ModulatorsVisibleColumns;

	// Which columns are visible in the Contributors table
	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	FAudioModulationVisibleColumns ContributorsVisibleColumns;

	// Which columns are visible in the Destinations table
	UPROPERTY(EditAnywhere, config, Category = "Modulation Dashboard")
	FAudioModulationDestinationVisibleColumns DestinationsVisibleColumns;
};
