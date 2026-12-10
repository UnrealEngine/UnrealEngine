// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimParityScrubState.h"
#include "IRewindDebuggerTrackCreator.h"
#include "RewindDebuggerTrack.h"
#include "SCurveTimelineView.h"
#include "Textures/SlateIcon.h"

namespace UE::AnimParity::Editor
{

/** A per-frame pose divergence value a curve track can plot. */
enum class EPoseMetric : uint8
{
	MaxMarkerError,
	MeanMarkerError,
	MaxRotationError,
	MaxLocalMarkerError,
	MaxRootRelativeMarkerError,
	RootOffsetTranslation,
	RootOffsetRotation,
	RootDeltaTranslation,
	RootDeltaRotation,

	/** One bone's errors. The track names the bone. */
	BoneMarkerError,
	BoneLocalMarkerError,
};

/** The comparison a track belongs to, and the state its details views share. */
struct FDetailsContext
{
	uint64 SubjectId = 0;
	TSharedRef<FAnimParityScrubState> ScrubState;
};

/** Plots one pose metric of a comparison over time. Unpaired frames are left out. */
class FPoseMetricTrack : public RewindDebugger::FRewindDebuggerTrack
{
public:
	FPoseMetricTrack(const FDetailsContext& InContext, EPoseMetric InMetric, int32 InBoneIndex = INDEX_NONE, FName InBoneName = NAME_None);

private:
	//~ Begin FRewindDebuggerTrack interface
	virtual bool UpdateInternal() override;
	virtual TSharedPtr<SWidget> GetTimelineViewInternal() override;
	virtual TSharedPtr<SWidget> GetDetailsViewInternal() override;
	virtual FSlateIcon GetIconInternal() override;
	virtual FName GetNameInternal() const override;
	virtual FText GetDisplayNameInternal() const override;
	virtual uint64 GetObjectIdInternal() const override;
	//~ End FRewindDebuggerTrack interface

	TSharedPtr<SCurveTimelineView::FTimelineCurveData> GetCurveData() const;
	void UpdateCurvePoints();

	FDetailsContext Context;
	EPoseMetric Metric = EPoseMetric::MaxMarkerError;
	int32 BoneIndex = INDEX_NONE;
	FName BoneName;
	FSlateIcon Icon;

	mutable TSharedPtr<SCurveTimelineView::FTimelineCurveData> CurveData;

	// The timeline view asks for data every paint; points are rebuilt only every few requests.
	mutable int32 CurveUpdateRequests = 0;
};

/** A row that only holds other tracks, such as the root curves or one pinned bone's curves. */
class FGroupTrack : public RewindDebugger::FRewindDebuggerTrack
{
public:
	FGroupTrack(const FDetailsContext& InContext, FName InName, const FText& InDisplayName,
		TArray<TSharedPtr<FRewindDebuggerTrack>> InChildren, EPoseMetric InFocusMetric, FName InFocusBone = NAME_None);

private:
	//~ Begin FRewindDebuggerTrack interface
	virtual bool UpdateInternal() override;
	virtual TSharedPtr<SWidget> GetDetailsViewInternal() override;
	virtual FSlateIcon GetIconInternal() override;
	virtual FName GetNameInternal() const override;
	virtual FText GetDisplayNameInternal() const override;
	virtual uint64 GetObjectIdInternal() const override;
	virtual TConstArrayView<TSharedPtr<FRewindDebuggerTrack>> GetChildrenInternal(TArray<TSharedPtr<FRewindDebuggerTrack>>& OutTracks) const override;
	//~ End FRewindDebuggerTrack interface

	FDetailsContext Context;
	EPoseMetric FocusMetric = EPoseMetric::MaxMarkerError;
	FName FocusBone;
	FName Name;
	FText DisplayName;
	FSlateIcon Icon;
	TArray<TSharedPtr<FRewindDebuggerTrack>> Children;
};

/** Parent track of a comparison, with the scrubbed frame's bone table in its details view. */
class FAnimParityTrack : public RewindDebugger::FRewindDebuggerTrack
{
public:
	FAnimParityTrack(uint64 InSubjectId, const TSharedRef<FAnimParityScrubState>& InScrubState);

private:
	//~ Begin FRewindDebuggerTrack interface
	virtual bool UpdateInternal() override;
	virtual TSharedPtr<SWidget> GetDetailsViewInternal() override;
	virtual FSlateIcon GetIconInternal() override;
	virtual FName GetNameInternal() const override;
	virtual FText GetDisplayNameInternal() const override;
	virtual uint64 GetObjectIdInternal() const override;
	virtual TConstArrayView<TSharedPtr<FRewindDebuggerTrack>> GetChildrenInternal(TArray<TSharedPtr<FRewindDebuggerTrack>>& OutTracks) const override;
	//~ End FRewindDebuggerTrack interface

	void RebuildChildren();

	FDetailsContext Context;
	FSlateIcon Icon;
	TArray<TSharedPtr<FRewindDebuggerTrack>> FixedChildren;
	TArray<TSharedPtr<FRewindDebuggerTrack>> Children;
	uint32 BuiltPinnedVersion = 0;
};

class FAnimParityTrackCreator : public RewindDebugger::IRewindDebuggerTrackCreator
{
public:
	explicit FAnimParityTrackCreator(const TSharedRef<FAnimParityScrubState>& InScrubState);

private:
	//~ Begin IRewindDebuggerTrackCreator interface
	virtual FName GetTargetTypeNameInternal() const override;
	virtual FName GetNameInternal() const override;
	virtual void GetTrackTypesInternal(TArray<RewindDebugger::FRewindDebuggerTrackType>& Types) const override;
	virtual TSharedPtr<RewindDebugger::FRewindDebuggerTrack> CreateTrackInternal(const RewindDebugger::FObjectId& InObjectId) const override;
	virtual bool HasDebugInfoInternal(const RewindDebugger::FObjectId& InObjectId) const override;
	//~ End IRewindDebuggerTrackCreator interface

	TSharedRef<FAnimParityScrubState> ScrubState;
};

} // namespace UE::AnimParity::Editor
