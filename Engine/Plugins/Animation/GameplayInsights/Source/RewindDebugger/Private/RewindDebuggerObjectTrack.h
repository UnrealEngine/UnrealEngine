// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "RewindDebuggerRebuildGate.h"
#include "RewindDebuggerTrack.h"
#include "SEventTimelineView.h"

namespace TraceServices { class IAnalysisSession; }
class IGameplayProvider;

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

	/**
	 * Rebuilds the existence window from the recorded lifetime.
	 * The timeline widget runs it when the recording data moved,
	 * so only painted rows query the provider and only when lifetimes can have changed.
	 * Returns null while no provider is readable so the widget keeps the previous window and retries.
	 */
	TSharedPtr<SEventTimelineView::FTimelineEventData> GetExistenceRange() const;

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

	/**
	 * Recomputes which creator tracks, fallback views, subobjects and controller this track exposes for the current inputs.
	 * Returns true when membership changed.
	 */
	bool UpdateChildMembership(const IRewindDebugger& RewindDebugger, const TraceServices::IAnalysisSession& Session, const IGameplayProvider& GameplayProvider);

	/** Rebuilds AllChildren from the creator tracks and Children after membership changed. */
	void RebuildAllChildren();

	mutable FText DisplayName;
	FString ObjectName;
	FSlateIcon Icon;
	TSharedPtr<SEventTimelineView::FTimelineEventData> ExistenceRange;
	mutable TRange<double> CachedExistence = TRange<double>::Empty();

	/**
	 * Kept across row regenerations so the rebuild gate the widget owns survives a track list refresh.
	 * A widget re-parents cleanly, so the same instance serves each new row.
	 */
	TSharedPtr<SWidget> ExistenceTimelineView;

	/**
	 * Children appear or disappear when any input moves.
	 * Discovery runs on the first update after one did.
	 * Otherwise Update only forwards to existing children.
	 */
	FRewindDebuggerRebuildGate MembershipGate{ ERewindDebuggerInputs::All };
	FObjectId ObjectId;
	TArray<FTrackCreatorAndTrack> ChildTrackCreators;
	TArray<TSharedPtr<FRewindDebuggerTrack>> Children;

	/**
	 * Creator tracks followed by Children, rebuilt by UpdateInternal whenever membership changes.
	 * GetChildrenInternal returns a view on it so tree walks do not allocate per node.
	 */
	TArray<TSharedPtr<FRewindDebuggerTrack>> AllChildren;

	/** This child track will be used by the current object track to replace its own appearance and timeline values */
	TSharedPtr<FRewindDebuggerTrack> PrimaryChildTrack;

	bool bAddController;
	mutable bool bDisplayNameValid;
	bool bIconSearched;
	bool bChildTrackCreatorsResolved;
};

}