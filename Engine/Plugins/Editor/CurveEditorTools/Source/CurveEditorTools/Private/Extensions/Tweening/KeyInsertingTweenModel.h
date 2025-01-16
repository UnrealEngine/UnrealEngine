// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Widgets/MVC/Models/CurveTweenModel.h"

class FCurveEditor;

namespace UE::CurveEditorTools
{
/** Inserts keys of visible curves into the current scrubber position. */
class FKeyInsertingTweenModel : public TweeningUtilsEditor::FCurveTweenModel
{
public:
	
	explicit FKeyInsertingTweenModel(
		TWeakPtr<FCurveEditor> InWeakCurveEditor,
		const TSharedRef<TweeningUtilsEditor::ITweenFunction>& InInitialFunction
		);

	//~ Begin FTweenModel
	virtual void StartBlendOperation() override;
	//~ Begin FTweenModel
};
}

