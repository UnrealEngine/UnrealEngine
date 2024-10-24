// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Widgets/SCompoundWidget.h"
#include "UObject/NameTypes.h"

class FName;
class FLiveLinkClient;
struct FLiveLinkHubTimecodeSettings;
struct FLiveLinkHubCustomTimeStepSettings;
class FMenuBuilder;

/**
 * Utility class to display timecode status on the menu bar. Provides user with
 * a drop down of supported time code values including subjects that are in the
 * Live Link session.
 */
class SLiveLinkTimecode : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SLiveLinkTimecode) {}
		/** The tab's content */
	SLATE_END_ARGS()

	/**
	 * @param InArgs
	 */
	void Construct(const FArguments& InArgs);

private:
	/** Indicate the status of the time code send status */
	FSlateColor GetStatusColor() const;

	/** Gets the tooltip text for the time code widget */
	FText GetTimecodeTooltip() const;

	/** Make the menu entry that corresponds to the FrameRateDivider property on the CustomTimeStep */
	TSharedRef<SWidget> MakeFrameRateDivider();

	/** Make menu items for the frame lock submenu */
	void MakeCustomTimeStepMenuItems(FMenuBuilder& MenuBuilder);

	/** Make the menu items for the timecode provider menu. */
	void MakeTimecodeMenuItems(FMenuBuilder& MenuBuilder);

	/** Makes the combo button menu for Timecode source */
	TSharedRef<SWidget> MakeMenu();

	/** Invoked by slate when the time code setting is enabled. */
	void OnEnableTimecodeToggled();

	/** Invoked by slate when the frame lock setting is enabled. */
	void OnEnableCustomTimeStepToggled();

	/** Invoked by slate when the lock step mode setting is toggle. */
	void OnLockStepModeToggled();

	/** Set the new frame rate divider.*/
	void SetCustomTimeStepRateDivider(uint32 Divider);

	/** Set the subject name to use with frame lock setting.*/
	void SetCustomTimeStepSubject(const FName SubjectName);

	/** Specifies the source for timecode */
	void SetTimecodeSource(const FName SourceId);

	/** Specifies the source for CustomTimeStep */
	void SetCustomTimeStep(const FName SourceId);

	/** Sends the current timecode settings to the connected editor(s). */
	void SendUpdatedTimecodeToEditor(const FLiveLinkHubTimecodeSettings& TimecodeSettings);

	/** Create a timecode settings objects from the session config. */
	FLiveLinkHubTimecodeSettings MakeTimecodeSettings() const;

	/** Create a CustomTimeStep settings objects from the session config. */
	FLiveLinkHubCustomTimeStepSettings MakeCustomTimeStepSettings() const;

	/** Sends the current frame lock settings to the connected editor(s). */
	void SendUpdatedCustomTimeStepToEditor(const FLiveLinkHubCustomTimeStepSettings& CustomTimeStepSettings);

	/** Update the local timecode properties from the timecode settings. */
	void UpdateTimecodeSettingsFromSession(const TSharedRef<class ILiveLinkHubSession>& InSession);

	/** Update the local CustomTimeStep properties from the session CustomTimeStep settings. */
	void UpdateCustomTimeStepSettingsFromSession(const TSharedRef<ILiveLinkHubSession>& InSession);
	
	/** Do we have timecode source enabled */
	bool bCachedIsTimecodeSource = false;

	/** Do we have frame lock enabled. */
	bool bCachedIsCustomTimeStepEnabled = false;

	/** Name of the active timecode source. */
	FName ActiveTimecodeSource;

	/** Name of the active custom time step framerate. */
	FName ActiveCustomTimeStep;

	/** Enable / disable lock step mode for frame lock */
	bool bCachedLockStepMode = true;

	/** Frame rate divider for frame lock mode. */
	uint32 CachedFrameRateDivider = 1;

	/** The name of the subject applied to the frame lock on Live Link Custom Timestep. */
	FName ActiveSubjectCustomTimeStep;

	/** Cached value for the FLiveLinkClient */
	FLiveLinkClient* WorkingClient = nullptr;
};
