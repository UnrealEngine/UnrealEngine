// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Models/CurveTweenModel.h"
#include "Templates/SharedPointer.h"

class FCurveEditor;

namespace UE::CurveEditorTools
{
/** Inserts keys of visible curves into the current scrubber position. */
class FKeyInsertingTweenModel : public TweeningUtilsEditor::FCurveTweenModel
{
public:
	
	explicit FKeyInsertingTweenModel(
		TWeakPtr<FCurveEditor> InWeakCurveEditor,
		const TweeningUtilsEditor::ITweenFunction& InInitialFunction
		);

	//~ Begin FTweenModel
	virtual void StartBlendOperation() override;
	//~ Begin FTweenModel
};
}

