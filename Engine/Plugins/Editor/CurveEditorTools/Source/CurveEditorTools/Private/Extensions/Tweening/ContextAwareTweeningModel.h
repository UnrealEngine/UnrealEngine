// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Widgets/MVC/Models/CurveTweenModel.h"
#include "Widgets/MVC/Models/FunctionBasedTweenModel.h"

#include <type_traits>

class FCurveEditor;
template<typename ObjectType> class TAttribute;

namespace UE::CurveEditorTools
{
/**
 * This model tweens keys depending on the user selection:
 * - When keys are selected, FCurveTweenModel will tween the selected keys.
 * - When no keys are selected, we'll insert keys at the time controller's scrub position to all visible curves (those selected in tree view).
 *   If there's no such controller, nothing happens.
 */
class FContextAwareTweeningModel : public TweeningUtilsEditor::FFunctionBasedTweenModel
{
	using Super = FFunctionBasedTweenModel;
public:
	
	/**
	 * @param InWeakCurveEditor Used to get key info
	 * @param InInitialTweenFunction The initial function to blend with
	 */
	explicit FContextAwareTweeningModel(
		TWeakPtr<FCurveEditor> InWeakCurveEditor,
		const TSharedRef<TweeningUtilsEditor::ITweenFunction>& InInitialTweenFunction
		);

	//~ Begin FTweenModel Interface
	virtual void SetScaleMode(TweeningUtilsEditor::ETweenScaleMode InMode) override;
	virtual void SetTweenFunction(const TSharedRef<TweeningUtilsEditor::ITweenFunction>& InTweenFunction) override;
	virtual void StartBlendOperation() override;
	virtual void StopBlendOperation() override;
	virtual void BlendValues(float InNormalizedValue) override;
	//~ End FTweenModel Interface

private:

	/** The curve editor of which the keys are tweened. */
	const TWeakPtr<FCurveEditor> CurveEditor;

	/** Tweens when there is a key selection. */
	TweeningUtilsEditor::FCurveTweenModel SelectionBasedModel;
	/** Injected model that tweens when there is no key selection. Can be nullptr. */
	const TSharedPtr<FFunctionBasedTweenModel> NoKeySelectionModel;

	template<typename TCallback> requires std::is_invocable_v<TCallback, TweeningUtilsEditor::FFunctionBasedTweenModel&>
	void AccessCurrentModel(TCallback&& InCallback);
};
}

