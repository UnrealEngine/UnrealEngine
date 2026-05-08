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

/** Enumerate the child view models for that control if a selected outliner item is under a Control Rig control. */
void EnumerateParentControlChildren(const ISequencer& InSequencer
	, TFunctionRef<bool(const Sequencer::FViewModelPtr&)> InCallback);

} // namespace UE::ControlRig
