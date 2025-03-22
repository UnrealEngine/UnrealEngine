// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISourceControlState.h"

class UMovieSceneSequence;
class UPackage;

namespace UE::Sequencer::NavigationTool
{

class INavigationTool;

/**  */
FSourceControlStatePtr GetSourceControlState(UPackage* const InPackage);
/**  */
const FSlateBrush* GetSourceControlStatusBrush(UPackage* const InPackage);
/**  */
FText GetSourceControlStatusText(UPackage* const InPackage);

/** Focuses a sub-movie scene (MovieScene within a MovieScene) in the sequencer. */
void FocusSequence(const INavigationTool& InTool, UMovieSceneSequence& InSequence);

}
