// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Templates/SharedPointer.h"
#include "Containers/ArrayView.h"
#include "Styling/SlateTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Styling/AppStyle.h"
#include "MovieSceneFwd.h"
#include "SSequencerMarkerImportDialog.h"

class SSequencer;
class FSequencer;
class FMenuBuilder;
class UFrameBasedMusicMap;
struct FMarkerProviderResults;

class SSequencerMusicModeCombo : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SSequencerMusicModeCombo)
		: _StyleSet(&FAppStyle::Get())
		, _StyleName("SlimToolBar")
	{}

		SLATE_ARGUMENT(const ISlateStyle*, StyleSet)

		SLATE_ARGUMENT(FName, StyleName)

	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TWeakPtr<FSequencer> Sequencer, TWeakPtr<SSequencer> InWeakSequencerWidget);

private:

	bool GetIsSequenceReadOnly() const;

	TSharedRef<SWidget> OnCreateMenu();
	void PopulateSimpleMusicMapSection(FMenuBuilder& MenuBuilder, const UFrameBasedMusicMap* MusicMap);
	void PopulateImportMusicMapSection(FMenuBuilder& MenuBuilder);

	FText GetTempoTimeSignatureText() const;
	FText GetToolTipText() const;
	void OnRemoveAllMusicMaps();
	void OnCreateSimpleMusicMap();
	void OnImportMusicMap(UObject* Object);
	void OnTempoTextCommitted(const FText& NewValue, ETextCommit::Type);
	void OnTimeSignatureTextCommitted(const FText& NewValue, ETextCommit::Type);
	bool ValidateTimeSignatureString(const FText& InText, FText& OutErrorMessage) const;
	bool SimpleMapEntryEnabled() const;
	bool PromptForMarkerImport(const FMarkerProviderResults& Markers);

	/** Sequencer pointer */
	TWeakPtr<FSequencer> WeakSequencer;
	TWeakPtr<SSequencer> WeakSequencerWidget;
};