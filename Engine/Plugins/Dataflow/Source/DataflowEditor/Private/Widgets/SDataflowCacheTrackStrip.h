// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AnimatedRange.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

class FDataflowSimulationBinding;

/**
 * Per-cache track strip drawn to the right of the track name in the Dataflow simulation timeline.
 */
class SDataflowCacheTrackStrip : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SDataflowCacheTrackStrip) {}
		SLATE_ATTRIBUTE(FAnimatedRange, ViewRange)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TWeakPtr<FDataflowSimulationBinding>& InBinding);

	//~ Begin SWidget interface
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override;
	//~ End SWidget interface

private:
	TWeakPtr<FDataflowSimulationBinding> Binding;
	TAttribute<FAnimatedRange> ViewRange;
};
