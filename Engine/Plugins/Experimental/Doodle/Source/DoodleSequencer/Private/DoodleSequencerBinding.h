// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISequencerEditorObjectBinding.h"
#include "Templates/SharedPointer.h"

class ISequencer;

namespace UE::Doodle
{

class FSequencerBinding : public ISequencerEditorObjectBinding
{
public:
	explicit FSequencerBinding(TWeakPtr<ISequencer> InSequencerWeak);

	//~ Begin ISequencerEditorObjectBinding
	virtual FText GetDisplayName() const override;
	virtual void BuildSequencerAddMenu(FMenuBuilder& MenuBuilder) override;
	virtual bool SupportsSequence(UMovieSceneSequence* InSequence) const override;
	//~ End ISequencerEditorObjectBinding

private:
	TWeakPtr<ISequencer> SequencerWeak;
};

} // UE::Doodle
