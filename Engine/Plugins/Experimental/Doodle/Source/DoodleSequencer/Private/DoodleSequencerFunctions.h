// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointerFwd.h"

class ISequencer;
struct FGuid;

namespace UE::Doodle
{

class UMovieSceneDoodleBinding;

/** Adds a doodle binding, along with the opacity track that fades it in and out, to the sequencer's focused sequence. Returns true if it was created. */
bool CreateDoodleBinding(TSharedPtr<ISequencer> InSequencer, UMovieSceneDoodleBinding** OutBinding = nullptr, FGuid* OutBindingId = nullptr);

} // UE::Doodle
