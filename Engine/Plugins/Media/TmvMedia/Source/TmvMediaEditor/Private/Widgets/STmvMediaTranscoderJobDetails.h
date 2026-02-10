// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

class IStructureDetailsView;
class STextComboBox;
class UTmvMediaTranscodeList;
struct FTmvMediaTranscodeListHandle;
struct FTmvMediaTranscodeListItem;
struct FTmvMediaTranscodeListItemEventArgs;

/**
 * Transcoder Job Settings and Encoder Options Detail views for the Tmv transcoder list editor. 
 */
class STmvMediaTranscoderJobDetails : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STmvMediaTranscoderJobDetails){}
	SLATE_END_ARGS()

	virtual ~STmvMediaTranscoderJobDetails() override;
	
	void Construct(const FArguments& InArgs, const TSharedPtr<FTmvMediaTranscodeListHandle>& InListHandle);

private:
	/** Returns true if the detail panel should be enabled for editing. */
	bool IsDetailsEnabled() const;

	/** Handles transcode list selection changed to update the details view. */
	void OnJobItemSelectionChanged(const UTmvMediaTranscodeList* InList, TConstArrayView<int32> InSelectedItems);

	/** Handles transcode list event (add, remove, modified, etc) to update the details view. */
	void OnTranscodeListItemEvent(const UTmvMediaTranscodeList* InList, const FTmvMediaTranscodeListItemEventArgs& InArgs);

	/** Handles transcode list changed (i.e. a new list is loaded) to update the details view. */
	void OnTranscodeListChanged(UTmvMediaTranscodeList* InPreviousList, UTmvMediaTranscodeList* InNewList);

	/** Details View event handling. Propagates the detail view event. */
	void OnFinishedChangingProperties(const FPropertyChangedEvent& InChangedEvent);

	/** Get currently "selected" job item, i.e. item that is reflected in the detail views. */
	FTmvMediaTranscodeListItem* GetSelectedJobItem() const;

	/** Refresh (create or update) the Job Setting Details View. */
	void RefreshJobSettingsDetailsView();

	/** Refresh (create or update) the Encoder Options Details View. */
	void RefreshEncoderOptionsDetailsView();

	/** Encoder Options Combo Box - Make sure the encoder option combo box is reflecting the current job item. */
	void RefreshEncoderOptionsCombo();

	/** Encoder Options Combo Box - Populate Encoder Options Structs list for Combo Box. */
	void SetupEncoderOptionsSelection();

	/** Encoder Options Combo Box -Returns the currently selected Encoder Options struct. */ 
	UScriptStruct* GetCurrentEncoderOptionsStruct()
	{
		if (EncoderOptionsStructs.IsEmpty())
		{
			SetupEncoderOptionsSelection();
		}
		if (EncoderOptionsStructs.IsValidIndex(EncoderOptionsIndex))
		{
			return EncoderOptionsStructs[EncoderOptionsIndex];
		}
		return nullptr;
	}

	/** Encoder Options Combo Box - Handles updating the job item and details view when selection change. */  
	void OnEncoderOptionsSelectionChanged(TSharedPtr<FString> InNewSelection, ESelectInfo::Type InSelectInfo);

	/** Encoder Options Combo Box - Returns the selected "item" from the backing list. */
	TSharedPtr<FString> GetCurrentEncoderOptionsItem()
	{
		if (EncoderOptionsStructs.IsEmpty())
		{
			SetupEncoderOptionsSelection();
		}
		if (EncoderOptionsNames.IsValidIndex(EncoderOptionsIndex))
		{
			return EncoderOptionsNames[EncoderOptionsIndex];
		}
		return nullptr;
	}

	/** Handle to the currently opened Transcode List. */
	TSharedPtr<FTmvMediaTranscodeListHandle> ListHandle;

	/** Currently selected Job Item Index (in the job list) that is reflected by this detail view. */
	int32 SelectedJobItemIndex = INDEX_NONE;

	/** Flag indicating the modified items events are coming from the detail panel itself and should be ignored. */
	bool bIgnoreModifiedItemEvents = false;
	
	/** Holds the "Job Settings" details view. */
	TSharedPtr<IStructureDetailsView> JobDetailsView;
	
	/** Holds the "Encoder Options" details view. */
	TSharedPtr<IStructureDetailsView> EncoderDetailsView;

	/** Reference to Encoder Options ComboBox widget to propagate "refresh" events. */
	TSharedPtr<STextComboBox> EncoderOptionsComboBox;

	/** Cached list of the child ScriptStruct of EncoderOptions struct to the encoder options combo box. */
	TArray<UScriptStruct*> EncoderOptionsStructs;

	/** Display String items (struct display names) for the encoder options combo box. */
	TArray<TSharedPtr<FString>> EncoderOptionsNames;

	/** Currently selected encoder option's struct for the given job item. */
	int32 EncoderOptionsIndex = 0;
};
