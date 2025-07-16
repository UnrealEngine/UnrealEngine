// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RewindDebuggerTrack.h"
#include "SEventTimelineView.h"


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
	virtual void IterateSubTracksInternal(TFunction<void(TSharedPtr<FRewindDebuggerTrack> SubTrack)> IteratorFunction) override;
	virtual EVisitResult VisitSubTracksInternal(TFunction<EVisitResult(TSharedPtr<FRewindDebuggerTrack> SubTrack)> IteratorFunction) override;
	virtual FName GetNameInternal() const override;
	virtual FSlateIcon GetIconInternal() override;
	virtual FText GetDisplayNameInternal() const override;
	virtual uint64 GetObjectIdInternal() const override;
	virtual uint64 GetChildElementIdInternal() const override;
	virtual bool HasDebugDataInternal() const override;
	virtual bool HandleDoubleClickInternal() override;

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
};

}