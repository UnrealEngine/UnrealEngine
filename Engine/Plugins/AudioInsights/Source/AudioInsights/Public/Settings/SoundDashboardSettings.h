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