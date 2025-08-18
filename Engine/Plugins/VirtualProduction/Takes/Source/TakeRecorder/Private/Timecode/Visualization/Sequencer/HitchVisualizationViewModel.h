// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR
#include "MVVM/Extensions/ITopTimeSliderOverlayExtension.h"
#include "MVVM/Extensions/ITrackAreaOverlayExtension.h"
#include "MVVM/ViewModels/ViewModel.h"
#include "Timecode/Visualization/HitchAnalysis.h"
#include "Timecode/Visualization/VisualizationDrawingUtils.h"

namespace UE::TakeRecorder
{
/**  */
class FHitchVisualizationViewModel
	: public Sequencer::FViewModel
	, public Sequencer::ITopTimeSliderOverlayExtension
	, public Sequencer::ITrackAreaOverlayExtension
{
public:

	UE_SEQUENCER_DECLARE_CASTABLE(FHitchVisualizationViewModel, ITopTimeSliderOverlayExtension, ITrackAreaOverlayExtension);

	explicit FHitchVisualizationViewModel(
		TWeakPtr<ISequencer> InWeakOwningSequencer, FTimecodeHitchData InHitchData, TAttribute<bool> InCanPaintAttr = true
		)
		: WeakOwningSequencer(MoveTemp(InWeakOwningSequencer))
		, CanPaintAttr(MoveTemp(InCanPaintAttr))
		, HitchData(MoveTemp(InHitchData))
	{}
	
	//~ Begin ITimeSliderOverlayExtension Interface
	virtual int32 OnPaintTimeSliderOverlay(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle) override;
	//~ End ITimeSliderOverlayExtension Interface
	
	//~ Begin ITrackAreaOverlayExtension Interface
	virtual int32 OnPaintTrackAreaOverlay(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle) override;
	//~ End ITrackAreaOverlayExtension Interface

private:

	/** The sequencer that this model is saved in. */
	const TWeakPtr<ISequencer> WeakOwningSequencer;

	/** Decides whether we can paint. */
	const TAttribute<bool> CanPaintAttr;

	/** The hitch data that is being visualized. */
	FTimecodeHitchData HitchData;

	FScrubRangeToScreen MakeScrubRangeToScreen(const FGeometry& AllottedGeometry) const;

	/** @return Whether this model should paint itself. */
	bool CanPaint() const { return CanPaintAttr.Get(); }
};
}
#endif