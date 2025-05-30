// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaSequencePreset.h"
#include "AvaSequencerDisplayRate.h"
#include "Engine/DeveloperSettings.h"
#include "Sidebar/SidebarState.h"
#include "UObject/Object.h"
#include "AvaSequencerSettings.generated.h"

UCLASS(config=EditorPerProjectUserSettings, meta = (DisplayName = "Sequencer"))
class UAvaSequencerSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	static constexpr const TCHAR* SettingsCategory = TEXT("Motion Design");
	static constexpr const TCHAR* SettingsSection  = TEXT("Sequencer");

	UAvaSequencerSettings();

	FFrameRate GetDisplayRate() const
	{
		return DisplayRate.FrameRate;
	}

	double GetStartTime() const
	{
		return StartTime;
	}

	double GetEndTime() const
	{
		return EndTime;
	}

	AVALANCHESEQUENCER_API TConstArrayView<FAvaSequencePreset> GetDefaultSequencePresets() const;

	const TSet<FAvaSequencePreset>& GetCustomSequencePresets() const
	{
		return CustomSequencePresets;
	}

	UE_DEPRECATED(5.6, "The Motion Design sidebar drawer was moved to the Sequencer sidebar and now stores its state in USequencerSettings. Use USequencerSettings::GetSidebarState() instead.")
	FSidebarState& GetSidebarState()
	{
		return SidebarState_DEPRECATED;
	}

	UE_DEPRECATED(5.6, "The Motion Design sidebar drawer was moved to the Sequencer sidebar and now stores its state in USequencerSettings. Use USequencerSettings::SetSidebarState() instead.")
	void SetSidebarState(const FSidebarState& InSidebarState)
	{
		SidebarState_DEPRECATED = InSidebarState;
	}

private:
	/** The default display rate to use for new sequences */
	UPROPERTY(Config, EditAnywhere, Category = "Playback")
	FAvaSequencerDisplayRate DisplayRate;

	/** The default start time to use for new sequences */
	UPROPERTY(Config, EditAnywhere, Category = "Playback")
	double StartTime = 0.0;

	/** The default end time to use for new sequences */
	UPROPERTY(Config, EditAnywhere, Category = "Playback")
	double EndTime = 2.0;

	/** Sequence Presets that are uniquely identified by their Preset Name */
	UPROPERTY(Config, EditAnywhere, Category = "Sequencer")
	TSet<FAvaSequencePreset> CustomSequencePresets;

	/** The state of a sidebar to be restored when Sequencer is initialized */
	UPROPERTY(Config, meta = (DeprecatedProperty, DeprecationMessage = "The Motion Design sidebar drawer was moved to the Sequencer sidebar and now stores its state in USequencerSettings"))
	FSidebarState SidebarState_DEPRECATED;
};
