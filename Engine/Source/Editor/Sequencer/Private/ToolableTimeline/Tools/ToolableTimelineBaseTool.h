// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ScopedTransaction.h"
#include "ToolableTimeline/Tools/IToolableTimelineEditTool.h"

struct FFrameTime;

namespace UE::Sequencer::ToolableTimeline
{
	class FToolableTimeline;
	class FToolableTimelineKeySelection;
	struct FMouseInputData;
}

namespace UE::Sequencer::ToolableTimeline
{

/** Base tool to subclass for a toolable timeline tool. */
class FToolableTimelineBaseTool : public IToolableTimelineEditTool
{
public:
	explicit FToolableTimelineBaseTool(const TSharedRef<FToolableTimeline>& InTimeline);
	virtual ~FToolableTimelineBaseTool() override = default;

	//~ Begin IToolableTimelineEditTool

	virtual void NotifyToolActivated(const FMouseInputData& InMouseInput, const FFrameTime& InInputTickTime) override;
	virtual void NotifyToolDeactivated() override;

	virtual bool IsCloseRequested() const override;
	virtual void RequestClose(const bool bInClose = true) override;

	virtual TSet<FSequencerSelectedKey> GetToolRangeKeys() const override;

	//~ End IToolableTimelineEditTool

	TSharedRef<FToolableTimeline> GetTimelineChecked() const;

	virtual bool IsDragging() const { return false; }

	virtual bool HasHoverHit() const { return false; }

	static bool IsValidToolRange(const TRange<FFrameNumber>& InRange);
	bool HasValidToolRange() const;

protected:
	virtual void OnDragStart(const FMouseInputData& InMouseInput) = 0;
	virtual void OnDrag(const FMouseInputData& InMouseInput) = 0;
	virtual void OnDragEnd(const bool bInCommit = true) = 0;

	FToolableTimelineKeySelection& GetTimelineKeySelection() const;

	bool HitTestLabelArea(const FMouseInputData& InMouseInput) const;

	TWeakPtr<FToolableTimeline> WeakTimeline;

	TUniquePtr<FScopedTransaction> ActiveTransaction;

private:
	bool bCloseRequested = false;
};

} // namespace UE::Sequencer::ToolableTimeline
