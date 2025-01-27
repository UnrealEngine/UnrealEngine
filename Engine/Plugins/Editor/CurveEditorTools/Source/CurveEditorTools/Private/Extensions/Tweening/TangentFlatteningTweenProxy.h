// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CurveEditor.h"
#include "Misc/Mirror/TangentSelectionFlattener.h"
#include "Widgets/MVC/Models/TweenModel.h"
#include <type_traits>

namespace UE::TweeningUtilsEditor
{
/**
 * This class squishes the curves based on how much the tween function squishes the keys vertically.
 * The squishing is achieved by interpolating the tangents to 0.
 */
template<typename TBase> requires std::is_base_of_v<FTweenModel, TBase>
class TTangentFlatteningTweenProxy : public TBase
{
public:

	template<typename... TArg>
	explicit TTangentFlatteningTweenProxy(TWeakPtr<FCurveEditor> WeakCurveEditor, TArg&&... Arg)
		: TBase(Forward<TArg>(Arg)...)
		, WeakCurveEditor(MoveTemp(WeakCurveEditor))
	{}

	//~ Begin FTweenModel Interface
	virtual void StartBlendOperation() override
	{
		TBase::StartBlendOperation();
		
		if (const TSharedPtr<FCurveEditor> CurveEditorPin = WeakCurveEditor.Pin())
		{
			TangentTweener.ResetFromSelection(*CurveEditorPin);
		}
	}
	virtual void BlendValues(float InNormalizedValue) override
	{
		TBase::BlendValues(InNormalizedValue);
		if (const TSharedPtr<FCurveEditor> CurveEditorPin = WeakCurveEditor.Pin())
		{
			TangentTweener.ComputeMirroringParallel(*CurveEditorPin);
		}
	}
	//~ Begin FTweenModel Interface

private:

	/** Needed as arg for TangentTweener. */
	const TWeakPtr<FCurveEditor> WeakCurveEditor;
	/** Implements the logic for flattening the tangents. */
	CurveEditor::FTangentSelectionFlattener TangentTweener;
};
}

