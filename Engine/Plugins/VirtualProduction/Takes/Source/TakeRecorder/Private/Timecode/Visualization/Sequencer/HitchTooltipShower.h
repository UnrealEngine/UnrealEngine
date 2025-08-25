// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "Timecode/Visualization/Drawing/HitchHoverInfo.h"

class ISequencer;
class IToolTip;
struct FFrameTime;

namespace UE::TakeRecorder
{
struct FTimecodeHitchData;

/** Responsible for generating a tooltip based on the currently hovered visualization UI. */
class FHitchTooltipShower : public FNoncopyable
{
public:

	explicit FHitchTooltipShower(const TWeakPtr<ISequencer> InWeakSequencer)
		: WeakSequencer(InWeakSequencer)
	{}
	
	/** @return Whether tooltips are allowed to be shown currently. */
	bool CanShowTooltips() const;
	
	/** Shows a visualization tooltip if currently hovering */
	void UpdateTooltipState(const FTimecodeHitchData& HitchData, const FHitchHoverInfo& InHoverInfo);

	/** Ensures the tooltip is hidden. */
	void ClearTooltip()
	{
		TooltipState.Reset();
	}

private:

	/** Used to convert frame times to display strings. */
	const TWeakPtr<ISequencer> WeakSequencer;
	
	struct FTooltipState
	{
		/** The hovered UI elements when the tooltip was overriden. */
		const FHitchHoverInfo HoverInfo;

		/** The hitch visualization tooltip we've temporarily spawned. */
		const TSharedPtr<IToolTip> OurTooltip;

		explicit FTooltipState(const FHitchHoverInfo& InHoverInfo, const FText& InTooltipTex);
		~FTooltipState();
	};

	/** Active tooltip override. Cleans up the tooltip on destruction. */
	TOptional<FTooltipState> TooltipState;

	/** (Re-)creates the tooltip if the hover a UI element is hovered. If the hovered UI has changed since last time, the tooltip is recreated. */
	void RecreateIfContentChanged(const FTimecodeHitchData& HitchData, const FHitchHoverInfo& InHoverInfo, const ISequencer& InSequence);
};
}
#endif