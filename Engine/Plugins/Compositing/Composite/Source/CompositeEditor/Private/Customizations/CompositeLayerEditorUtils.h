// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"

class IDetailCategoryBuilder;
class IDetailLayoutBuilder;
class SCompositePassTreePanel;
class UCompositeLayerBase;

namespace UE::Composite::Editor
{
	/**
	 * Hides the inherited UCompositeLayerBase::LayerPasses property from the layout.
	 *
	 * Required because LayerPasses lives on the base class; passing an explicit class outer
	 * ensures the lookup resolves regardless of which derived class is being customized.
	 * Every layer detail customization must call this (directly or via AddPassesGroup) to
	 * avoid the inherited property showing up as a raw array under the custom Passes panel.
	 */
	void HideLayerPassesProperty(IDetailLayoutBuilder& InDetailLayout);

	/**
	 * Hides the inherited UCompositeLayerBase::LayerPasses property and adds a "Passes" group
	 * to the given category, hosting an SCompositePassTreePanel over that array.
	 *
	 * If multiple objects are being customized, falls back to a "Multiple Values" row. Pass nullptr
	 * for InLayer in that case (OutPassPanel is left untouched).
	 */
	void AddPassesGroup(
		IDetailLayoutBuilder& InDetailLayout,
		IDetailCategoryBuilder& InCategory,
		UCompositeLayerBase* InLayer,
		TWeakPtr<SCompositePassTreePanel>& OutPassPanel,
		const FSimpleDelegate& InOnLayoutSizeChanged);
}
