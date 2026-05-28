// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SequencerCoreFwd.h"
#include "Templates/FunctionFwd.h"

class FControlRigEditMode;
class ISequencer;
namespace UE::Sequencer { class IOutlinerExtension; }

namespace UE::ControlRig
{
/** @return Whether anim details is changing selection. */
bool IsAnimDetailsChangingSelection(FControlRigEditMode& InControlMode);

/**
 * Enumerates IOutlinerExtension that represent a channel of controls selected in the viewport & rig hierarchy.
 * 
 * The bridge from channel back to control name uses UMovieSceneControlRigParameterSection::GetChannelMetaData, which is the channel<->control mapping
 * produced by UMovieSceneControlRigParameterSection>>CacheChannelProxy.
 * 
 * @param InSequencer The Sequencer to search for selected view models on
 * @param InCallback The callback to invoke. Return true to continue iteration, false to stop.
 */
void EnumerateOutlinerExtensionsForCurrentControlSelection(
	const ISequencer& InSequencer, TFunctionRef<bool(const Sequencer::TViewModelPtr<Sequencer::IOutlinerExtension>&)> InCallback
	);

} // namespace UE::ControlRig
