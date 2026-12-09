// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NavigationEventReadModel.h"
#include "Widgets/SLeafWidget.h"

enum class ENavigationTimeline : uint8
{
	Overview, Sources, Waiting, BuildTime, Polygons
};

/** Navigation changes and durations on Rewind's recording-time axis. */
class SNavigationStateTimeline : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SNavigationStateTimeline)
		: _Mode(ENavigationTimeline::Overview)
	{
	}
		SLATE_ARGUMENT(TSharedPtr<FNavigationEventReadModel>, Model)
		SLATE_ARGUMENT(RewindDebugger::FObjectId, ObjectId)
		SLATE_ARGUMENT(ENavigationTimeline, Mode)
		SLATE_ARGUMENT(FString, Source)
	SLATE_END_ARGS()
	void Construct(const FArguments& Arguments);
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual void Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime) override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry,
		const FSlateRect& CullingRect, FSlateWindowElementList& DrawElements, int32 LayerId,
		const FWidgetStyle& Style, bool bParentEnabled) const override;

private:
	struct FPoint
	{
		double Time = 0.;
		double Value = 0.;
		double Running = 0.;
		FColor Color = FColor::White;
		bool bWarning = false;
	};
	struct FSpan
	{
		double Begin = 0.;
		double End = 0.;
		FColor Color = FColor::White;
	};
	TSharedPtr<FNavigationEventReadModel> Model;
	RewindDebugger::FObjectId ObjectId;
	ENavigationTimeline Mode = ENavigationTimeline::Overview;
	FString Source;
	TArray<FPoint> Points;
	TArray<FSpan> Spans;
	double RangeStart = -DBL_MAX;
	double RangeEnd = 1.;
	double Maximum = 1.;
	uint64 CachedRevision = MAX_uint64;
	bool bRemoved = false;
};
