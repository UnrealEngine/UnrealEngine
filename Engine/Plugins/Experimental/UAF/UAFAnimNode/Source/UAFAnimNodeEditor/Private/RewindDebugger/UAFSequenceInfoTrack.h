// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "IRewindDebuggerTrackCreator.h"
#include "RewindDebuggerTrack.h"
#include "UAF/AnimOpCore/UAFInstancedAnimOpList.h"
#include "Textures/SlateIcon.h"
#include "SEventTimelineView.h"
#include "SCurveTimelineView.h"
#include "IDetailsView.h"
#include "IPropertyTypeCustomization.h"

#include "UAFSequenceInfoTrack.generated.h"

class UAnimSequence;

USTRUCT()
struct FUAFSyncMarkerTraceInfo
{
	GENERATED_BODY()
	
	UPROPERTY()
	float Time = 0.0f;

	UPROPERTY()
	FName Name;
};

USTRUCT()
struct FUAFSequenceTraceInfo
{
	GENERATED_BODY()

	FORCEINLINE float CalcAnimTimeRatio() const
	{
		return DurationSeconds > 0.0f ? CurrentTimeSeconds / DurationSeconds : 0.0f;
	}

	UPROPERTY(VisibleAnywhere, Category = Properties)
	TWeakObjectPtr<const UAnimSequence> AnimSequence;

	UPROPERTY(VisibleAnywhere, Category = Properties)
	float DurationSeconds = 0.0f;

	UPROPERTY(VisibleAnywhere, Category = Properties)
	float CurrentTimeSeconds = 0.0f;

	UPROPERTY(VisibleAnywhere, Category = Properties)
	TArray<FUAFSyncMarkerTraceInfo> SyncMarkers;
};

UCLASS()
class UUAFSequenceInfoDetailsObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category=Details, meta=(ShowOnlyInnerProperties, FullyExpand=true))
	TArray<FUAFSequenceTraceInfo> SequenceTraceInfo;
};

namespace UE::UAF::Editor
{
class FUAFSequenceTraceInfoCustomization : public IPropertyTypeCustomization
{
public:
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> StructPropertyHandle,
		class FDetailWidgetRow& HeaderRow,
		IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle,
		class IDetailChildrenBuilder& StructBuilder,
		IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;
};

// One sub-track per unique anim sequence active in the visible window, rendering that sequence's
// blend weight over time. The same sequence played by multiple nodes contributes overlapping points
// to the one curve, mirroring the Animation Blueprint "Blend Weights" track.
class FUAFSequenceCurveTrack : public RewindDebugger::FRewindDebuggerTrack
{
public:
	FUAFSequenceCurveTrack(uint64 InObjectId, uint64 InSequenceId);

	uint64 GetSequenceId() const { return SequenceId; }

private:
	virtual bool UpdateInternal() override;
	virtual TSharedPtr<SWidget> GetTimelineViewInternal() override;

	virtual FSlateIcon GetIconInternal() override { return Icon; }
	virtual FName GetNameInternal() const override { return "SequenceInfoCurve"; }
	virtual FText GetDisplayNameInternal() const override { return CurveName; }
	virtual uint64 GetObjectIdInternal() const override { return ObjectId; }
	virtual bool HandleDoubleClickInternal() override;

	TSharedPtr<SCurveTimelineView::FTimelineCurveData> GetCurveData() const;

	uint64 ObjectId;
	uint64 SequenceId;

	FText CurveName;
	FSlateIcon Icon;

	mutable TSharedPtr<SCurveTimelineView::FTimelineCurveData> CurveData;
	mutable int32 CurvesUpdateRequested = 0;
};

class FUAFSequenceInfoTrack : public RewindDebugger::FRewindDebuggerTrack
{
public:
	FUAFSequenceInfoTrack(uint64 InObjectId);
	virtual ~FUAFSequenceInfoTrack();
	
	TSharedPtr<SEventTimelineView::FTimelineEventData> GetExistenceRange() const { return ExistenceRange; }

	static constexpr const TCHAR* TrackName = TEXT("SequenceInfoTrack");
	static const UObject* ResolveTracedObject(const IGameplayProvider& GameplayProvider, uint64 TracedObjectId);
	
private:
	virtual bool UpdateInternal() override;
	virtual TSharedPtr<SWidget> GetDetailsViewInternal() override;
	virtual TConstArrayView<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> GetChildrenInternal(TArray<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>>& OutTracks) const override;

	virtual FSlateIcon GetIconInternal() override { return Icon; }
	virtual FName GetNameInternal() const override { return TrackName; }
	virtual FText GetDisplayNameInternal() const override;
	virtual uint64 GetObjectIdInternal() const override { return ObjectId; }

	void Initialize();

	TWeakPtr<IDetailsView> DetailsView;
	FSlateIcon Icon;
	uint64 ObjectId;
	double PreviousScrubTime = -1.0;
	TStrongObjectPtr<UUAFSequenceInfoDetailsObject> DetailsObject;
	TSharedPtr<SEventTimelineView::FTimelineEventData> ExistenceRange;
	TArray<TSharedPtr<FUAFSequenceCurveTrack>> Children;
};

#if WITH_ENGINE
class FUAFSequenceInfoTrackCreator : public RewindDebugger::IRewindDebuggerTrackCreator
{
private:
	virtual FName GetTargetTypeNameInternal() const;
	virtual FName GetNameInternal() const override { return FUAFSequenceInfoTrack::TrackName; }
	virtual void GetTrackTypesInternal(TArray<RewindDebugger::FRewindDebuggerTrackType>& Types) const override;
	virtual TSharedPtr<RewindDebugger::FRewindDebuggerTrack> CreateTrackInternal(const RewindDebugger::FObjectId& InObjectId) const override;
	virtual bool HasDebugInfoInternal(const RewindDebugger::FObjectId& InObjectId) const override;
	virtual int32 GetSortOrderPriorityInternal() const override { return 1; };
};
#endif // WITH_ENGINE

}