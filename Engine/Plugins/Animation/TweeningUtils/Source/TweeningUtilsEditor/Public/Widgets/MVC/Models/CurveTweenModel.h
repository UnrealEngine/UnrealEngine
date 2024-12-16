// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FunctionBasedTweenModel.h"
#include "Math/ContiguousKeyMapping.h"
#include "Templates/SharedPointer.h"

class FCurveEditor;

namespace UE::TweeningUtilsEditor
{
/** Tween the curves of the curve editor's selection. */
class TWEENINGUTILSEDITOR_API FCurveTweenModel : public FFunctionBasedTweenModel
{
public:

	explicit FCurveTweenModel(TWeakPtr<FCurveEditor> InWeakCurveEditor, const TSharedRef<ITweenFunction>& InTweenFunction);
	
	//~ Begin FTweenModel Interface
	virtual void StartBlendOperation() override;
	virtual void StopBlendOperation() override;
	virtual void BlendValues(float InNormalizedValue) override;
	//~ Begin FTweenModel Interface

private:

	/** The curve editor on which to tween the curves. */
	const TWeakPtr<FCurveEditor> WeakCurveEditor;
	
	/** Created in StartBlendOperation and used for the entirety of the blend operation. */
	FContiguousKeyMapping ContiguousKeySelection;
};
}

