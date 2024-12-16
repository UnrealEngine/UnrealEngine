// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ICurveEditorExtension.h"
#include "Templates/SharedPointer.h"

class FCurveEditor;
class FExtender;
namespace UE::TweeningUtilsEditor { class FBuiltInTweenFunctionContainer; }
namespace UE::TweeningUtilsEditor { class FTweenToolbarController; }

namespace UE::CurveEditor
{
/** Manages the tweening tool in the curve editor. */
class FTweenEditorExtension : public ICurveEditorExtension, public FNoncopyable
{
public:

	explicit FTweenEditorExtension(TWeakPtr<FCurveEditor> InCurveEditor);
	virtual ~FTweenEditorExtension() override;

	//~ Begin ICurveEditorExtension Interface
	virtual void BindCommands(TSharedRef<FUICommandList> InCommandList) override;
	//~ End ICurveEditorExtension Interface

private:

	/** The editor that owns us. */
	const TWeakPtr<FCurveEditor> WeakCurveEditor;

	/** Holds the functions that ToolbarController shows: just the default, built-in ones.*/
	const TSharedRef<TweeningUtilsEditor::FBuiltInTweenFunctionContainer> BlendFunctionContainer;
	/** Created by BindCommands. */
	TSharedPtr<TweeningUtilsEditor::FTweenToolbarController> ToolbarController;

	/** Adds the tweening widgets to the toolbar. */
	TSharedRef<FExtender> ExtendCurveEditorToolbarMenu(const TSharedRef<FUICommandList> InCommandList);

	/** Makes sure that ToolbarController is created. */
	TSharedPtr<TweeningUtilsEditor::FTweenToolbarController> GetOrCreateToolbarController(TSharedRef<FUICommandList> InCommandList);
};
}

