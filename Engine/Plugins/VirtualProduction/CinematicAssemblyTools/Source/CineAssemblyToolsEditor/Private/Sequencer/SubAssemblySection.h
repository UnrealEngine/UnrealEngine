// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISequencerSection.h"

#include "Sections/MovieSceneSubSection.h"
#include "SNamingTokensEditableTextBox.h"
#include "TrackEditors/SubTrackEditorBase.h"

/**
 * An ISequencerSection that handles the UI of sections within a SubAssembly Track
 */
class FSubAssemblySection	: public TSubSectionMixin<>, public TSharedFromThis<FSubAssemblySection>
{
public:
	FSubAssemblySection(TSharedPtr<ISequencer> InSequencer, UMovieSceneSubSection& InSectionObject);

public:
	//~ Begin ISequencerSection interface
	virtual UMovieSceneSection* GetSectionObject() override;
	virtual FText GetSectionTitle() const override;
	virtual TSharedRef<SWidget> GenerateSectionWidget() override;
	virtual int32 OnPaintSection(FSequencerSectionPainter& InPainter) const override;
	virtual FReply OnSectionDoubleClicked(const FGeometry& SectionGeometry, const FPointerEvent& MouseEvent) override;
	//~ End ISequencerSection interface

private:
	/** Get the name of the subsequence in the Section to display in the Section Widget */
	FText GetSectionText() const;

	/** Set the name of the subsequence in the Section */
	void SetSectionText(const FText& InText, ETextCommit::Type InCommitType);

	/** If this is a template section, return the name of the sequence used as a template. Otherwise, return text indicating that this is a reference section. */
	FText GetOriginText() const;

private:
	/** Section object represented by this SubSection */
	UMovieSceneSubSection& SectionObject;

	/** True if the sequence was added to this section as a Template (and not a Reference) */
	bool bIsTemplateSection = true;

	/** Editable textbox widget, used for renaming the Sequence in this Section */
	TSharedPtr<SNamingTokensEditableTextBox> EditableTextBlock;
};
