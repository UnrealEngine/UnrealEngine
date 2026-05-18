// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SequencerCoreFwd.h"
#include "Templates/FunctionFwd.h"

class FControlRigEditMode;
class ISequencer;

namespace UE::ControlRig
{

/** @return Whether anim details is changing selection. */
bool IsAnimDetailsChangingSelection(FControlRigEditMode& InControlMode);

/** 
 * Goes through Sequencer selecting and finds all channels that are related to selected control rig controls.
 * For example, if you have selected root_ctrl.Location.X then this lists out Location.Y, Rotation.Yaw, etc.
 */
void EnumerateParentControlChildren(const ISequencer& InSequencer, TFunctionRef<bool(const Sequencer::FViewModelPtr&)> InCallback);

} // namespace UE::ControlRig
