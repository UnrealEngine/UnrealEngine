// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RewindDebuggerTrack.h"
#include "SEventTimelineView.h"

namespace TraceServices { class IAnalysisSession; }

namespace RewindDebugger
{

class IRewindDebuggerTrackCreator;

struct FTrackCreatorAndTrack
{
	const IRewindDebuggerTrackCreator* Creator;
	TSharedPtr<FRewindDebuggerTrack> Track;
};

class FRewindDebuggerObjectTrack : public FRewindDebuggerTrack
{
public:

	FRewindDebuggerObjectTrack(const FObjectId& InObjectId, const FString& InObjectName, bool bInAddController = false);

	TSharedPtr<SEventTimelineView::FTimelineEventData> GetExistenceRange() const
	{
		return ExistenceRange;
	}

private:
	virtual TSharedPtr<SWidget> GetDetailsViewInternal() override;
	virtual TSharedPtr<SWidget> GetTimelineViewInternal() override;
	virtual bool UpdateInternal() override;
	virtual TConstArrayView<TSharedPtr<FRewindDebuggerTrack>> GetChildrenInternal(TArray<TSharedPtr<FRewindDebuggerTrack>>& OutTracks) const override;
	virtual FName GetNameInternal() const override;
	virtual FSlateIcon GetIconInternal() override;
	virtual FText GetDisplayNameInternal() const override;
	virtual FText GetToolTipTextInternal() const override;
	virtual uint64 GetObjectIdInternal() const override;
	virtual bool HasDebugDataInternal() const override;
	virtual bool HandleDoubleClickInternal() override;
	virtual FText GetStepCommandTooltipInternal(EStepMode) const override;
	virtual TOptional<double> GetStepFrameTimeInternal(EStepMode, const FScrubTimeInformation&) const override;

	/**
	 * Selects the child track creators that target a class in this object's traced class hierarchy and sorts them by priority then name.
	 * Runs once per track, on the first opportunity that has an analysis session to read the class hierarchy from.
	 * The constructor runs it when a session is already selected; otherwise the first Update() with a session does.
	 * Until it has run, ChildTrackCreators is empty and the track reports no creator-based children.
	 */
	void ResolveChildTrackCreators(const TraceServices::IAnalysisSession& InSession);

	mutable FText DisplayName;
	FString ObjectName;
	FSlateIcon Icon;
	TSharedPtr<SEventTimelineView::FTimelineEventData> ExistenceRange;
	FObjectId ObjectId;
	TArray<FTrackCreatorAndTrack> ChildTrackCreators;
	TArray<TSharedPtr<FRewindDebuggerTrack>> Children;

	/** This child track will be used by the current object track to replace its own appearance and timeline values */
	TSharedPtr<FRewindDebuggerTrack> PrimaryChildTrack;

	bool bAddController;
	mutable bool bDisplayNameValid;
	bool bIconSearched;
	bool bChildTrackCreatorsResolved;
};

}