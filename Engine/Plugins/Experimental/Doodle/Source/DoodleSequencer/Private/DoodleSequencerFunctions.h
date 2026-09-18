// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointerFwd.h"

class ISequencer;

namespace UE::Doodle
{

/** Adds a doodle binding, along with the opacity track that fades it in and out, to the sequencer's focused sequence */
void CreateDoodleBinding(TWeakPtr<ISequencer> InSequencerWeak);

} // UE::Doodle
