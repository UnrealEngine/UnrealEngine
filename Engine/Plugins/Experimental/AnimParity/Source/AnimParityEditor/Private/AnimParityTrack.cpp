// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityTrack.h"

#include "AnimParityComponent.h"
#include "AnimParityProvider.h"
#include "Common/ProviderLock.h"
#include "IRewindDebugger.h"
#include "Misc/Optional.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SAnimParityFrameDetails.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "AnimParityTrack"

namespace UE::AnimParity::Editor
{

namespace
{
	const FAnimParityProvider* GetProvider()
	{
		const TraceServices::IAnalysisSession* const Session = IRewindDebugger::Instance()->GetAnalysisSession();
		return Session ? FAnimParityProvider::Find(*Session) : nullptr;
	}

	/** Unset when the frame did not measure the metric. */
	TOptional<float> GetMetricValue(const FAnimParityFrameResult& InResult, EPoseMetric InMetric, int32 InBoneIndex)
	{
		if (!InResult.bPaired || InResult.Pose.bHasNaN)
		{
			return {};
		}

		const FPoseDivergence& Pose = InResult.Pose;
		switch (InMetric)
		{
		case EPoseMetric::MeanMarkerError:
			return Pose.MeanMarkerErrorCm;
		case EPoseMetric::MaxRotationError:
			return Pose.MaxRotationErrorDegrees;
		case EPoseMetric::MaxLocalMarkerError:
			return Pose.bHasLocalSpace ? Pose.MaxLocalMarkerErrorCm : TOptional<float>();
		case EPoseMetric::MaxRootRelativeMarkerError:
			return Pose.MaxRootRelativeMarkerErrorCm;
		case EPoseMetric::RootOffsetTranslation:
			return Pose.RootOffsetTranslationCm;
		case EPoseMetric::RootOffsetRotation:
			return Pose.RootOffsetRotationDegrees;
		case EPoseMetric::RootDeltaTranslation:
			return Pose.bHasRootDelta ? Pose.RootDeltaTranslationErrorCm : TOptional<float>();
		case EPoseMetric::RootDeltaRotation:
			return Pose.bHasRootDelta ? Pose.RootDeltaRotationErrorDegrees : TOptional<float>();
		case EPoseMetric::BoneMarkerError:
			return Pose.Bones.IsValidIndex(InBoneIndex) ? Pose.Bones[InBoneIndex].MarkerErrorCm : TOptional<float>();
		case EPoseMetric::BoneLocalMarkerError:
			return Pose.bHasLocalSpace && Pose.Bones.IsValidIndex(InBoneIndex) ? Pose.Bones[InBoneIndex].LocalMarkerErrorCm : TOptional<float>();
		case EPoseMetric::MaxMarkerError:
		default:
			return Pose.MaxMarkerErrorCm;
		}
	}

	FSlateIcon MakeTrackIcon()
	{
		static const FName IconName("AnimGraph.Attribute.Curves.Icon");
		return FSlateIcon(FAppStyle::GetAppStyleSetName(), IconName, IconName);
	}

	const FLinearColor CurveColor(0.9f, 0.4f, 0.2f);
	const FLinearColor CurveFillColor(0.9f, 0.4f, 0.2f, 0.25f);
}

FPoseMetricTrack::FPoseMetricTrack(const FDetailsContext& InContext, EPoseMetric InMetric, int32 InBoneIndex, FName InBoneName)
	: Context(InContext)
	, Metric(InMetric)
	, BoneIndex(InBoneIndex)
	, BoneName(InBoneName)
{
	Icon = MakeTrackIcon();
}

bool FPoseMetricTrack::UpdateInternal()
{
	constexpr int32 RequestsPerRebuild = 10;
	if (CurveUpdateRequests > RequestsPerRebuild && CurveData.IsValid())
	{
		CurveUpdateRequests = 0;
		UpdateCurvePoints();
	}
	return false;
}

void FPoseMetricTrack::UpdateCurvePoints()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPoseMetricTrack::UpdateCurvePoints);

	TArray<SCurveTimelineView::FTimelineCurveData::CurvePoint>& Points = CurveData->Points;
	Points.SetNum(0, EAllowShrinking::No);

	const FAnimParityProvider* const Provider = GetProvider();
	if (Provider == nullptr)
	{
		return;
	}

	const TRange<double> TraceRange = IRewindDebugger::Instance()->GetCurrentTraceRange();
	TraceServices::FProviderReadScopeLock ProviderReadScope(*Provider);
	Provider->EnumerateFrameResults(Context.SubjectId, TraceRange.GetLowerBoundValue(), TraceRange.GetUpperBoundValue(), [this, &Points](const FAnimParityFrameResult& InResult)
	{
		const TOptional<float> Value = GetMetricValue(InResult, Metric, BoneIndex);
		if (Value.IsSet())
		{
			Points.Add({ InResult.Marker.RecordingTime, Value.GetValue() });
		}
	});
}

TSharedPtr<SCurveTimelineView::FTimelineCurveData> FPoseMetricTrack::GetCurveData() const
{
	if (!CurveData.IsValid())
	{
		CurveData = MakeShared<SCurveTimelineView::FTimelineCurveData>();
	}
	++CurveUpdateRequests;
	return CurveData;
}

TSharedPtr<SWidget> FPoseMetricTrack::GetTimelineViewInternal()
{
	return SNew(SCurveTimelineView)
		.TrackName(GetDisplayNameInternal())
		.CurveColor(CurveColor)
		.ViewRange_Lambda([]() { return IRewindDebugger::Instance()->GetCurrentViewRange(); })
		.RenderFill(true)
		.FillColor(CurveFillColor)
		.CurveData_Raw(this, &FPoseMetricTrack::GetCurveData);
}

TSharedPtr<SWidget> FPoseMetricTrack::GetDetailsViewInternal()
{
	return SNew(SAnimParityFrameDetails, Context)
		.FocusMetric(Metric)
		.FocusBone(BoneName);
}

FSlateIcon FPoseMetricTrack::GetIconInternal()
{
	return Icon;
}

FName FPoseMetricTrack::GetNameInternal() const
{
	static const FName TrackName("AnimParityPoseMetric");
	return TrackName;
}

FText FPoseMetricTrack::GetDisplayNameInternal() const
{
	switch (Metric)
	{
	case EPoseMetric::MeanMarkerError:
		return LOCTEXT("MeanMarkerError", "Mean marker error (cm)");
	case EPoseMetric::MaxRotationError:
		return LOCTEXT("MaxRotationError", "Max rotation error (deg)");
	case EPoseMetric::MaxLocalMarkerError:
		return LOCTEXT("MaxLocalMarkerError", "Max local error (cm)");
	case EPoseMetric::MaxRootRelativeMarkerError:
		return LOCTEXT("MaxRootRelativeMarkerError", "Max error relative to root (cm)");
	case EPoseMetric::RootOffsetTranslation:
		return LOCTEXT("RootOffsetTranslation", "Root offset (cm)");
	case EPoseMetric::RootOffsetRotation:
		return LOCTEXT("RootOffsetRotation", "Root rotation offset (deg)");
	case EPoseMetric::RootDeltaTranslation:
		return LOCTEXT("RootDeltaTranslation", "Root motion difference (cm per frame)");
	case EPoseMetric::RootDeltaRotation:
		return LOCTEXT("RootDeltaRotation", "Root turn difference (deg per frame)");
	case EPoseMetric::BoneMarkerError:
		return LOCTEXT("BoneMarkerError", "Marker error (cm)");
	case EPoseMetric::BoneLocalMarkerError:
		return LOCTEXT("BoneLocalMarkerError", "Local error (cm)");
	case EPoseMetric::MaxMarkerError:
	default:
		return LOCTEXT("MaxMarkerError", "Max marker error (cm)");
	}
}

uint64 FPoseMetricTrack::GetObjectIdInternal() const
{
	return Context.SubjectId;
}

FGroupTrack::FGroupTrack(const FDetailsContext& InContext, FName InName, const FText& InDisplayName,
	TArray<TSharedPtr<FRewindDebuggerTrack>> InChildren, EPoseMetric InFocusMetric, FName InFocusBone)
	: Context(InContext)
	, FocusMetric(InFocusMetric)
	, FocusBone(InFocusBone)
	, Name(InName)
	, DisplayName(InDisplayName)
	, Children(MoveTemp(InChildren))
{
	Icon = MakeTrackIcon();
}

bool FGroupTrack::UpdateInternal()
{
	bool bChanged = false;
	for (const TSharedPtr<FRewindDebuggerTrack>& Child : Children)
	{
		bChanged |= Child->Update();
	}
	return bChanged;
}

TSharedPtr<SWidget> FGroupTrack::GetDetailsViewInternal()
{
	return SNew(SAnimParityFrameDetails, Context)
		.FocusMetric(FocusMetric)
		.FocusBone(FocusBone);
}

FSlateIcon FGroupTrack::GetIconInternal()
{
	return Icon;
}

FName FGroupTrack::GetNameInternal() const
{
	return Name;
}

FText FGroupTrack::GetDisplayNameInternal() const
{
	return DisplayName;
}

uint64 FGroupTrack::GetObjectIdInternal() const
{
	return Context.SubjectId;
}

TConstArrayView<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> FGroupTrack::GetChildrenInternal(TArray<TSharedPtr<FRewindDebuggerTrack>>& OutTracks) const
{
	return Children;
}

FAnimParityTrack::FAnimParityTrack(uint64 InSubjectId, const TSharedRef<FAnimParityScrubState>& InScrubState)
	: Context{ InSubjectId, InScrubState }
{
	Icon = MakeTrackIcon();
	for (const EPoseMetric Metric : { EPoseMetric::MaxMarkerError, EPoseMetric::MeanMarkerError, EPoseMetric::MaxRotationError,
		EPoseMetric::MaxLocalMarkerError, EPoseMetric::MaxRootRelativeMarkerError })
	{
		FixedChildren.Add(MakeShared<FPoseMetricTrack>(Context, Metric));
	}

	static const FName RootTrackName("AnimParityRoot");
	TArray<TSharedPtr<FRewindDebuggerTrack>> RootCurves;
	for (const EPoseMetric Metric : { EPoseMetric::RootOffsetTranslation, EPoseMetric::RootOffsetRotation, EPoseMetric::RootDeltaTranslation,
		EPoseMetric::RootDeltaRotation })
	{
		RootCurves.Add(MakeShared<FPoseMetricTrack>(Context, Metric));
	}
	FixedChildren.Add(MakeShared<FGroupTrack>(Context, RootTrackName, LOCTEXT("RootTrack", "Root"), MoveTemp(RootCurves),
		EPoseMetric::RootOffsetTranslation));

	RebuildChildren();
}

void FAnimParityTrack::RebuildChildren()
{
	static const FName PinnedBoneTrackName("AnimParityPinnedBone");

	const FPinnedBones& PinnedBones = Context.ScrubState->PinnedBones.FindOrAdd(Context.SubjectId);
	Children = FixedChildren;
	for (int32 PinnedIndex = 0; PinnedIndex < PinnedBones.Bones.Num(); ++PinnedIndex)
	{
		const int32 BoneIndex = PinnedBones.Bones[PinnedIndex];
		const FName BoneName = PinnedBones.Names[PinnedIndex];
		TArray<TSharedPtr<FRewindDebuggerTrack>> BoneCurves;
		BoneCurves.Add(MakeShared<FPoseMetricTrack>(Context, EPoseMetric::BoneMarkerError, BoneIndex, BoneName));
		BoneCurves.Add(MakeShared<FPoseMetricTrack>(Context, EPoseMetric::BoneLocalMarkerError, BoneIndex, BoneName));
		Children.Add(MakeShared<FGroupTrack>(Context, PinnedBoneTrackName, FText::FromName(BoneName), MoveTemp(BoneCurves),
			EPoseMetric::BoneLocalMarkerError, BoneName));
	}
	BuiltPinnedVersion = PinnedBones.Version;
}

bool FAnimParityTrack::UpdateInternal()
{
	bool bChanged = false;
	if (BuiltPinnedVersion != Context.ScrubState->PinnedBones.FindOrAdd(Context.SubjectId).Version)
	{
		RebuildChildren();
		bChanged = true;
	}

	for (const TSharedPtr<FRewindDebuggerTrack>& Child : Children)
	{
		bChanged |= Child->Update();
	}
	return bChanged;
}

TSharedPtr<SWidget> FAnimParityTrack::GetDetailsViewInternal()
{
	return SNew(SAnimParityFrameDetails, Context);
}

FSlateIcon FAnimParityTrack::GetIconInternal()
{
	return Icon;
}

FName FAnimParityTrack::GetNameInternal() const
{
	static const FName TrackName("AnimParity");
	return TrackName;
}

FText FAnimParityTrack::GetDisplayNameInternal() const
{
	return LOCTEXT("AnimParityTrackName", "Anim Parity");
}

uint64 FAnimParityTrack::GetObjectIdInternal() const
{
	return Context.SubjectId;
}

TConstArrayView<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> FAnimParityTrack::GetChildrenInternal(TArray<TSharedPtr<FRewindDebuggerTrack>>& OutTracks) const
{
	return Children;
}

FAnimParityTrackCreator::FAnimParityTrackCreator(const TSharedRef<FAnimParityScrubState>& InScrubState)
	: ScrubState(InScrubState)
{
}

FName FAnimParityTrackCreator::GetTargetTypeNameInternal() const
{
	return UAnimParityComponent::StaticClass()->GetFName();
}

FName FAnimParityTrackCreator::GetNameInternal() const
{
	static const FName CreatorName("AnimParity");
	return CreatorName;
}

void FAnimParityTrackCreator::GetTrackTypesInternal(TArray<RewindDebugger::FRewindDebuggerTrackType>& Types) const
{
	Types.Add({ GetNameInternal(), LOCTEXT("AnimParityTrackType", "Anim Parity") });
}

TSharedPtr<RewindDebugger::FRewindDebuggerTrack> FAnimParityTrackCreator::CreateTrackInternal(const RewindDebugger::FObjectId& InObjectId) const
{
	return MakeShared<FAnimParityTrack>(InObjectId.GetMainId(), ScrubState);
}

bool FAnimParityTrackCreator::HasDebugInfoInternal(const RewindDebugger::FObjectId& InObjectId) const
{
	const FAnimParityProvider* const Provider = GetProvider();
	if (Provider == nullptr)
	{
		return false;
	}

	TraceServices::FProviderReadScopeLock ProviderReadScope(*Provider);
	return Provider->HasSubject(InObjectId.GetMainId());
}

} // namespace UE::AnimParity::Editor

#undef LOCTEXT_NAMESPACE
