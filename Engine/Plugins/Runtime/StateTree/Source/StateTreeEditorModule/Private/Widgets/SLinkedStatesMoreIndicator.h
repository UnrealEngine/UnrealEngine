// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

/**
 * Semi-transparent floating badge shown when linked states are scrolled out of view.
 * The background covers only the text area; the widget is padded away from its nearest edge.
 */
class SLinkedStatesMoreIndicator : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SLinkedStatesMoreIndicator)
		: _bIsTop(true)
	{}
		SLATE_ARGUMENT(bool, bIsTop)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
};
