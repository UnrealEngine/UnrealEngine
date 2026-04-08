// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolableTimelineDragOperation.h"

namespace UE::Sequencer::ToolableTimeline
{

struct FMouseInputData;

class FToolableTimelineMarkDragOperation : public FToolableTimelineDragOperation
{
public:
	FToolableTimelineMarkDragOperation(const FMouseInputData& InMouseInput
		, const TRange<double>& InViewRange, const int32 InHitMarkIndex);

	//~ Begin FToolableTimelineDragOperation
	virtual void UpdateDrag(const FMouseInputData& InMouseInput) override;
	virtual void ResetDrag() override;
	//~ End FToolableTimelineDragOperation

private:
	void CacheMarks(const FMouseInputData& InMouseInput, const int32 InHitMarkIndex);

	void Recompute(const FMouseInputData& InMouseInput
		, const FFrameRate& InTickResolution, const FFrameRate& InDisplayRate, const bool bInSnapEnabled);

	/** Map of the indices of the marks being edited and their initial frame numbers when pressed */
	TMap<int32, FFrameNumber> InitialTimes;
	TMap<int32, FFrameNumber> CurrentTimes;
};

} // namespace UE::Sequencer::ToolableTimeline
