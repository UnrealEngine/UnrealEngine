// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IAudioModulation.h"
#include "IContentBrowserSingleton.h"
#include "ISequencer.h"
#include "ISequencerTrackEditor.h"
#include "MovieSceneSection.h"
#include "MovieSceneTrackEditor.h"

#define UE_API AUDIOMODULATIONEDITOR_API

class FAudioControlBusTrackEditor
	: public FMovieSceneTrackEditor
{
public:
	/**
	* Constructor
	*
	* @param InSequencer The sequencer instance to be used by this tool
	*/
	UE_API FAudioControlBusTrackEditor(TSharedRef<ISequencer> InSequencer);

	/** Virtual destructor. */
	UE_API virtual ~FAudioControlBusTrackEditor();

	/**
	 * Creates an instance of this class.  Called by a sequencer
	 *
	 * @param OwningSequencer The sequencer instance to be used by this tool
	 * @return The new instance of this class
	 */
	static UE_API TSharedRef<ISequencerTrackEditor> CreateTrackEditor(TSharedRef<ISequencer> OwningSequencer);

	// ISequencerTrackEditor interface

	UE_API virtual FText GetDisplayName() const override;
	UE_API virtual void BuildAddTrackMenu(FMenuBuilder& MenuBuilder) override;
	UE_API virtual TSharedPtr<SWidget> BuildOutlinerColumnWidget(const FBuildColumnWidgetParams& Params, const FName& ColumnName) override;
	UE_API virtual bool SupportsType(TSubclassOf<UMovieSceneTrack> Type) const override;
	UE_API virtual bool SupportsSequence(UMovieSceneSequence* InSequence) const override;
	UE_API virtual bool IsResizable(UMovieSceneTrack* InTrack) const override;

private:

	/** Callback for executing the "Add Audio Control Bus Track" menu entry. */
	UE_API void HandleAddAudioControlBusTrackMenuEntryExecute();

	/** Audio control bus asset selected */
	UE_API void OnAudioControlBusAssetSelected(const FAssetData& AssetData, UMovieSceneTrack* Track);

	/** Audio control bus asset enter pressed */
	UE_API void OnAudioControlBusAssetEnterPressed(const TArray<FAssetData>& AssetData, UMovieSceneTrack* Track);

	/** Audio control bus sub menu */
	UE_API TSharedRef<SWidget> BuildAudioControlBusSubMenu(FOnAssetSelected OnAssetSelected, FOnAssetEnterPressed OnAssetEnterPressed);

	UE_API bool IsModulationEnabled();
};

#undef UE_API