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

class ISequencer;
class FMenuBuilder;
class UFrameBasedMusicMap;
class UMovieSceneMusicalClock;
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

	void Construct(const FArguments& InArgs, TWeakPtr<ISequencer> Sequencer);

private:

	bool GetIsSequenceReadOnly() const;

	TSharedRef<SWidget> OnCreateMenu();

	void PopulateSimpleMusicMapProperties(FMenuBuilder& MenuBuilder, const UFrameBasedMusicMap* MusicMap);
	void PopulateSimpleMusicMapSection(FMenuBuilder& MenuBuilder, const UFrameBasedMusicMap* MusicMap);
	void PopulateImportMusicMapSection(FMenuBuilder& MenuBuilder);
	void PopulateMusicalClockSourceMenu(FMenuBuilder& MenuBuilder);

	FText GetTempoTimeSignatureText() const;
	FText GetToolTipText() const;
	void OnRemoveAllMusicMaps();
	void OnCreateSimpleMusicMap();
	void OnImportMusicMap(UObject* Object);
	void OnTimeSignatureTextCommitted(const FText& NewValue, ETextCommit::Type);
	bool ValidateTimeSignatureString(const FText& InText, FText& OutErrorMessage) const;
	bool SimpleMapEntryEnabled() const;
	bool PromptForMarkerImport(const FMarkerProviderResults& Markers);

	UMovieSceneMusicalClock* GetMusicalClock() const;

	/** Sequencer pointer */
	TWeakPtr<ISequencer> WeakSequencer;
};


class SSequencerMusicModeTempoEntryBox : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SSequencerMusicModeTempoEntryBox) : _UseSpinBoxStyle(false), _AuditionTempo(false)
	{}
		SLATE_ARGUMENT(bool, UseSpinBoxStyle)
		SLATE_ARGUMENT(bool, AuditionTempo)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TWeakPtr<ISequencer> InWeakSequencer);

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

private:

	void OnTempoTextCommitted(const FText& NewValue, ETextCommit::Type);
	void SetValue(float NewTempo);
	float GetValue() const;

	/** Sequencer pointer */
	TWeakPtr<ISequencer> WeakSequencer;

	bool bAuditionTempo = false;
};