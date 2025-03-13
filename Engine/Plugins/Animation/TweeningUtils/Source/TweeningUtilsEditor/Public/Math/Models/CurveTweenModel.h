// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "TweenModel.h"
#include "Math/ContiguousKeyMapping.h"
#include "Math/Abstraction/KeyBlendingAbstraction.h"
#include "Templates/SharedPointer.h"

class FCurveEditor;

namespace UE::TweeningUtilsEditor
{
/** Tween the curves of the curve editor's selection. */
class TWEENINGUTILSEDITOR_API FCurveTweenModel : public FTweenModel
{
public:

	explicit FCurveTweenModel(TWeakPtr<FCurveEditor> InWeakCurveEditor, EBlendFunction InBlendFunction);

	/** @return Whether it makes sense to call StartBlendOperation, etc. */
	bool HasAnythingToBlend() const;
	
	//~ Begin FTweenModel Interface
	virtual void StartBlendOperation() override;
	virtual void StopBlendOperation() override;
	virtual void BlendValues(float InNormalizedValue) override;
	//~ Begin FTweenModel Interface

protected:
	
	/** The curve editor on which to tween the curves. */
	const TWeakPtr<FCurveEditor> WeakCurveEditor;
	/** The blend function to use for blending keys. */
	const EBlendFunction BlendFunction;

	/** Created in StartBlendOperation and used for the entirety of the blend operation. */
	FContiguousKeyMapping ContiguousKeySelection;
};
}

