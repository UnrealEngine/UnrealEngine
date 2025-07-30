// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/DelegateCombinations.h"
#include "Engine/DeveloperSettings.h"

#include "SoundDashboardSettings.generated.h"

#define LOCTEXT_NAMESPACE "AudioInsights"

/** EAudioAmplitudeDisplayMode
 *
 * The units that audio amplitude and volume values are displayed in
 */
UENUM(BlueprintType)
enum class EAudioAmplitudeDisplayMode : uint8
{
	/** Displays amplitude values in decibels. */
	Decibels		UMETA(DisplayName = "dB"),

	/** Displays amplitude values in linear scale. */
	Linear			UMETA(DisplayName = "Linear")
};

/** ESoundDashboardTreeViewingOptions
*
* Change how sounds are organized within the Sound Dashboard tab in Audio Insights.
*/
UENUM(BlueprintType)
enum class ESoundDashboardTreeViewingOptions : uint8
{
	/** Organize sounds into categories. */
	FullTree		UMETA(DisplayName = "Tree View"),

	/** Organize sounds into Active Sounds. */
	ActiveSounds	UMETA(DisplayName = "Active Sounds"),

	/** Display sounds as individual waves in a flat list. */
	FlatList		UMETA(DisplayName = "Flat List")
};

/** ESoundDashboardAutoExpandOptions
 *
 * Control whether new sounds entering the Sound Dashboard are auto-expanded/collapsed by default.
 */
UENUM(BlueprintType)
enum class ESoundDashboardAutoExpandOptions : uint8
{
	/** Auto-expand new categories. */
	Categories		UMETA(DisplayName = "Categories"),

	/** Auto-expand all new categories and sounds. */
	Everything		UMETA(DisplayName = "Everything"),

	/** Don't auto-expand anything. */
	Nothing			UMETA(DisplayName = "Nothing")
};

USTRUCT()
struct FSoundDashboardVisibleColumns
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard)
	bool bMute = true;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard)
	bool bSolo = true;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard)
	bool bPlot = true;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard)
	bool bName = true;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard)
	bool bPlayOrder = false;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard)
	bool bPriority = true;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard)
	bool bDistance = true;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard)
	bool bDistanceAttenuation = false;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard, meta = (DisplayName = "Amp (Peak)"))
	bool bAmplitude = true;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard)
	bool bVolume = true;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard, meta = (DisplayName = "LPF Freq"))
	bool bLPFFreq = false;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard, meta = (DisplayName = "HPF Freq"))
	bool bHPFFreq = false;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard)
	bool bPitch = true;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard)
	bool bRelativeRenderCost = false;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard)
	bool bActorLabel = false;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard)
	bool bCategory = false;

	bool GetIsVisible(FName ColumnId) const
	{
		const FName PropertyName(TEXT("b") + ColumnId.ToString());
		if (const FProperty* Property = StaticStruct()->FindPropertyByName(PropertyName))
		{
			if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property))
			{
				return BoolProperty->GetPropertyValue_InContainer(this);
			}
		}

		ensureMsgf(false, TEXT("No VisibleColumns setting for ColumnId: %s"), *ColumnId.ToString());
		return false;
	}

	void SetIsVisible(FName ColumnId, bool bIsVisible)
	{
		const FName PropertyName(TEXT("b") + ColumnId.ToString());
		if (const FProperty* Property = StaticStruct()->FindPropertyByName(PropertyName))
		{
			if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property))
			{
				BoolProperty->SetPropertyValue_InContainer(this, bIsVisible);
			}
		}
	}
};

USTRUCT()
struct FSoundDashboardSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard, meta = (DisplayName = "Amp (Peak) Display Mode"))
	EAudioAmplitudeDisplayMode AmplitudeDisplayMode = EAudioAmplitudeDisplayMode::Decibels;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard, meta = (DisplayName = "View"))
	ESoundDashboardTreeViewingOptions TreeViewMode = ESoundDashboardTreeViewingOptions::FullTree;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard, meta = (DisplayName = "Auto-Expand"))
	ESoundDashboardAutoExpandOptions AutoExpandMode = ESoundDashboardAutoExpandOptions::Categories;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard, meta = (DisplayName = "Show Stopped Sounds"))
	bool bShowStoppedSounds = false;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard, meta = (ClampMin = "0", DisplayName = "Recently Stopped Sounds Timeout"))
	float StoppedSoundTimeoutTime = 3.0f;

	UPROPERTY(EditAnywhere, config, Category = SoundDashboard)
	FSoundDashboardVisibleColumns VisibleColumns;

#if WITH_EDITOR
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnReadSoundDashboardSettings, const FSoundDashboardSettings&);
	static AUDIOINSIGHTS_API FOnReadSoundDashboardSettings OnReadSettings;

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnWriteSoundDashboardSettings, FSoundDashboardSettings&);
	static AUDIOINSIGHTS_API FOnWriteSoundDashboardSettings OnWriteSettings;

	DECLARE_MULTICAST_DELEGATE(FOnRequestReadSoundDashboardSettings);
	static AUDIOINSIGHTS_API FOnRequestReadSoundDashboardSettings OnRequestReadSettings;

	DECLARE_MULTICAST_DELEGATE(FOnRequestWriteSoundDashboardSettings);
	static AUDIOINSIGHTS_API FOnRequestWriteSoundDashboardSettings OnRequestWriteSettings;
#endif
};

#undef LOCTEXT_NAMESPACE