// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ControlRigObjectSelection.h"
#include "Math/ContiguousKeyMapping.h"
#include "Math/Abstraction/KeyBlendingAbstraction.h"
#include "Math/Models/TweenModel.h"
#include "Misc/Attribute.h"
#include "Templates/SharedPointer.h"

class ISequencer;

namespace UE::ControlRigEditor
{
/**
 * Implements tweening in ControlRig
 *
 * Priority of tweening:
 *	1. If keys are selected in the curve editor, tween those keys. 
 *	2. Otherwise, if a control rig element is selected, insert a key at the current scrub position into the curves corresponding to the control rig
 *	and then interpolate those keys.
 */
class FControlRigTweenModel : public TweeningUtilsEditor::FTweenModel
{
public:
	
	explicit FControlRigTweenModel(
		TAttribute<TWeakPtr<ISequencer>> InSequencerAttr, TWeakPtr<FControlRigEditMode> InControlRigMode,
		TweeningUtilsEditor::EBlendFunction InBlendFunction
		)
		: SequencerAttr(MoveTemp(InSequencerAttr))
		, ControlRigMode(MoveTemp(InControlRigMode))
		, BlendFunction(InBlendFunction)
	{}
	explicit FControlRigTweenModel(TAttribute<TWeakPtr<ISequencer>> InSequencerAttr, TweeningUtilsEditor::EBlendFunction InBlendFunction)
		: FControlRigTweenModel(MoveTemp(InSequencerAttr), nullptr, InBlendFunction)
	{}

	/** Does a blend and returns whether any values were actually blended. */
	bool BlendSingle(float InNormalizedValue);
	/** Does a blend on specified control rigs and returns whether any values were actually blended. */
	bool BlendSingleWithControlRigs(float InNormalizedValue, const TArray<UControlRig*>& InControlRigs);

	/** Inits this model with control rigs. */
	void StartBlendOperationWithControlRigs(const TArray<UControlRig*>& InControlRigs);

	//~ Begin FTweenModel Interface
	virtual void StartBlendOperation() override;
	virtual void BlendValues(float InNormalizedValue) override { DoBlend(InNormalizedValue); }
	//~ End FTweenModel Interface

private:

	/** Gets the sequencer used by Control Rig. Can return nullptr (e.g. when user has closed the sequencer), in which case blending does nothing. */
	const TAttribute<TWeakPtr<ISequencer>> SequencerAttr;
	/** The control rig mode that owns this tweener. Can be nullptr, in which case only the curve editor key selection is blended. */
	const TWeakPtr<FControlRigEditMode> ControlRigMode;
	/** The blend function that does the blending. */
	const TweeningUtilsEditor::EBlendFunction BlendFunction;

	/** The key selection to blend. Created in StartBlendOperation and used for the entirety of the blend operation. */
	TweeningUtilsEditor::FContiguousKeyMapping KeySelection;
	/**
	 * The control rig selection to blend if ContiguousKeySelection is empty.
	 * Created in StartBlendOperation and used for the entirety of the blend operation.
	 */
	FControlRigObjectSelection ObjectSelection; // TODO: Extract this to UE::ControlRigEditor namespace and deprecate the global one.
	
	/** @return Whether any blended occured. */
	bool DoBlend(float InNormalizedValue);
};
}

