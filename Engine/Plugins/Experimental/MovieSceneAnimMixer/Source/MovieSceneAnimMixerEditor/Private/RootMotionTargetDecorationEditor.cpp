// Copyright Epic Games, Inc. All Rights Reserved.

#include "RootMotionTargetDecorationEditor.h"

#include "MovieSceneRootMotionSection.h"
#include "MovieSceneRootMotionTargetDecoration.h"
#include "SequencerSectionPainter.h"

#define LOCTEXT_NAMESPACE "RootMotionTargetDecorationEditor"

namespace UE::Sequencer
{

//------------------------------------------------------------------------------
// FRootMotionTargetSectionInterface
//------------------------------------------------------------------------------

FRootMotionTargetSectionInterface::FRootMotionTargetSectionInterface(
	UMovieSceneSection& InSection,
	UMovieSceneTrack& /*InTrack*/,
	FGuid /*InObjectBinding*/)
	: SectionPtr(&InSection)
{
}

UMovieSceneSection* FRootMotionTargetSectionInterface::GetSectionObject()
{
	return SectionPtr.Get();
}

FText FRootMotionTargetSectionInterface::GetSectionTitle() const
{
	return FText::GetEmpty();
}

int32 FRootMotionTargetSectionInterface::OnPaintSection(FSequencerSectionPainter& Painter) const
{
	// Use the mixer item tint for the section background
	if (const UMovieSceneRootMotionSection* RootMotionSection = Cast<UMovieSceneRootMotionSection>(SectionPtr.Get()))
	{
		FLinearColor Tint = FLinearColor(RootMotionSection->GetMixerItemTint());
		return Painter.PaintSectionBackground(Tint);
	}
	return Painter.PaintSectionBackground();
}

//------------------------------------------------------------------------------
// FRootMotionTargetDecorationEditor
//------------------------------------------------------------------------------

UClass* FRootMotionTargetDecorationEditor::GetDecorationClass() const
{
	return UMovieSceneRootMotionTargetDecoration::StaticClass();
}

TSharedRef<ISequencerSection> FRootMotionTargetDecorationEditor::MakeSectionInterface(
	UMovieSceneSection& Section,
	UMovieSceneTrack& OwningTrack,
	FGuid ObjectBinding)
{
	return MakeShared<FRootMotionTargetSectionInterface>(Section, OwningTrack, ObjectBinding);
}

} // namespace UE::Sequencer

#undef LOCTEXT_NAMESPACE
