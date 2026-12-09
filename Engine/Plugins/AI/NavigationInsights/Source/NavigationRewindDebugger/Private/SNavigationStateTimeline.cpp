// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNavigationStateTimeline.h"

#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "IRewindDebugger.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"

void SNavigationStateTimeline::Construct(const FArguments& Arguments)
{
	Model = Arguments._Model;
	ObjectId = Arguments._ObjectId;
	Mode = Arguments._Mode;
	Source = Arguments._Source;
	SetClipping(EWidgetClipping::ClipToBounds);
}

FVector2D SNavigationStateTimeline::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return FVector2D(200., Mode == ENavigationTimeline::Waiting || Mode == ENavigationTimeline::BuildTime ? 44. : 20.);
}

void SNavigationStateTimeline::Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime)
{
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	if (!Debugger || !Model)
	{
		return;
	}
	const TRange<double>& Range = Debugger->GetCurrentViewRange();
	if (!Range.HasLowerBound() || !Range.HasUpperBound())
	{
		return;
	}
	const double Begin = Range.GetLowerBoundValue();
	const double End = Range.GetUpperBoundValue();
	if (RangeStart == Begin && RangeEnd == End && CachedRevision == Model->Revision)
	{
		return;
	}
	RangeStart = Begin;
	RangeEnd = End;
	CachedRevision = Model->Revision;
	Points.Reset();
	Spans.Reset();
	Maximum = 1.;
	FNavigationCursorState State;
	Model->StateModel.ReadAt(End, 1., State);
	const FNavigationCursorMesh* const Mesh = State.Meshes.Find(ObjectId.GetMainId());
	bRemoved = Mesh && Mesh->bRemoved;
	if (Mode == ENavigationTimeline::Sources)
	{
		TArray<FNavigationDirtyRequest> Requests;
		Model->StateModel.GetDirtyRequests(ObjectId.GetMainId(), Begin, End, Requests);
		for (const FNavigationDirtyRequest& Request : Requests)
		{
			if ((Source.IsEmpty() || Request.Source == Source) && Request.Time <= End
				&& (Request.CompletedTime < 0. || Request.CompletedTime >= Begin))
			{
				Spans.Add({Request.Time, Request.CompletedTime >= 0. ? Request.CompletedTime : End,
					FNavigationStateModel::GetSourceColor(Request.Source)});
			}
		}
	}
	const double WaitingBegin = Begin;
	FPoint Waiting;
	Waiting.Time = WaitingBegin;
	TMap<FNavigationTileKey, TPair<bool, bool>> TileStates;
	TMap<FIntPoint, TPair<int32, int32>> ColumnWork;
	if (Mode == ENavigationTimeline::Waiting)
	{
		FNavigationCursorState InitialState;
		Model->StateModel.ReadAt(WaitingBegin, 1., InitialState);
		if (const FNavigationCursorMesh* const InitialMesh = InitialState.Meshes.Find(ObjectId.GetMainId()))
		{
			for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : InitialMesh->Tiles)
			{
				const bool bQueued = Tile.Value.bQueued || Tile.Value.State == ENavigationTileState::Queued;
				const bool bRunning = Tile.Value.bRunning || Tile.Value.State == ENavigationTileState::Running;
				TileStates.Add(Tile.Key, TPair<bool, bool>(bQueued, bRunning));
				TPair<int32, int32>& Work = ColumnWork.FindOrAdd(FIntPoint(Tile.Key.X, Tile.Key.Y));
				Work.Key += bQueued ? 1 : 0;
				Work.Value += bRunning ? 1 : 0;
			}
			for (const TPair<FIntPoint, TPair<int32, int32>>& Tile : ColumnWork)
			{
				Waiting.Value += Tile.Value.Key ? 1. : 0.;
				Waiting.Running += Tile.Value.Value ? 1. : 0.;
			}
		}
		Points.Add(Waiting);
	}
	if (Mode == ENavigationTimeline::BuildTime)
	{
		TArray<FNavigationBuildBar> Bars;
		Model->StateModel.GetBuildBars(ObjectId.GetMainId(), Begin, End, Bars);
		for (const FNavigationBuildBar& Bar : Bars)
		{
			Points.Add({Bar.Time, Bar.BuildMilliseconds, 0., Bar.bSlow ? FColor::Yellow : FColor(70, 180, 230)});
		}
	}
	if (Mode != ENavigationTimeline::Sources && Mode != ENavigationTimeline::BuildTime)
	{
		const TArray<FNavigationStateEventRef>& Events = Model->StateModel.GetEvents();
		const double EventBegin = Mode == ENavigationTimeline::Waiting ? WaitingBegin : Begin;
		auto EventTime = [](const FNavigationStateEventRef& Event) { return Event->Time; };
		const int32 FirstEvent = Algo::LowerBoundBy(Events, EventBegin, EventTime);
		const int32 EndEvent = Algo::UpperBoundBy(Events, End, EventTime);
		for (int32 EventIndex = FirstEvent; EventIndex < EndEvent; ++EventIndex)
		{
			const FNavigationStateEvent& Event = *Events[EventIndex];
			if (Event.NavDataId != ObjectId.GetMainId() || Event.Time > End)
			{
				continue;
			}
			if (Mode == ENavigationTimeline::Waiting && Event.Time > WaitingBegin)
			{
				bool bChanged = false;
				if (Event.bReset)
				{
					TileStates.Reset();
					ColumnWork.Reset();
					Waiting.Value = 0.;
					Waiting.Running = 0.;
					bChanged = true;
				}
				if (Event.Kind == ENavigationRecordKind::Tiles && !Event.GetPolygonsPtr() && !Event.bPolygonChannel)
				{
					const FIntPoint Column(Event.Tile.X, Event.Tile.Y);
					TPair<int32, int32>& Counts = ColumnWork.FindOrAdd(Column);
					TPair<bool, bool>& Work = TileStates.FindOrAdd(Event.Tile, TPair<bool, bool>(false, false));
					Waiting.Value -= Counts.Key > 0 ? 1. : 0.;
					Waiting.Running -= Counts.Value > 0 ? 1. : 0.;
					Counts.Key -= Work.Key ? 1 : 0;
					Counts.Value -= Work.Value ? 1 : 0;
					if (Event.TileState == ENavigationTileState::Queued)
					{
						Work.Key = true;
						Work.Value &= !Event.bRunningBuildCancelled;
					}
					else if (Event.TileState == ENavigationTileState::Running)
					{
						Work.Key = false;
						Work.Value = true;
					}
					else if (Event.TileState == ENavigationTileState::Rebuilt)
					{
						Work.Key &= Work.Value;
						Work.Value = false;
					}
					else if (Event.TileState == ENavigationTileState::Removed)
					{
						Work = TPair<bool, bool>(false, false);
					}
					Counts.Key += Work.Key ? 1 : 0;
					Counts.Value += Work.Value ? 1 : 0;
					Waiting.Value += Counts.Key > 0 ? 1. : 0.;
					Waiting.Running += Counts.Value > 0 ? 1. : 0.;
					if (Event.TileState == ENavigationTileState::Removed)
					{
						TileStates.Remove(Event.Tile);
					}
					bChanged = true;
				}
				if (bChanged)
				{
					Waiting.Time = Event.Time;
					if (!Points.IsEmpty() && Points.Last().Time == Event.Time)
					{
						Points.Last() = Waiting;
					}
					else
					{
						Points.Add(Waiting);
					}
				}
			}
			if (Event.Time < Begin)
			{
				continue;
			}
			if (Mode == ENavigationTimeline::Overview)
			{
				if (Event.Kind == ENavigationRecordKind::Dirty)
				{
					Points.Add({Event.Time, 1., 0., FNavigationStateModel::GetSourceColor(Event.GetSource())});
				}
				else if (Event.Kind == ENavigationRecordKind::Issue && Event.RarePayload && Event.RarePayload->bIssueRaised)
				{
					Points.Add({Event.Time, 1., 0., FColor::Yellow, true});
				}
			}
			else if (Mode == ENavigationTimeline::Polygons && Event.GetPolygonsPtr())
			{
				Points.Add({Event.Time, 1., 0., FColor(60, 220, 120)});
			}
		}
	}
	if (Mode == ENavigationTimeline::Waiting && Points.IsEmpty())
	{
		Points.Add(Waiting);
	}
	Algo::SortBy(Points, &FPoint::Time);
	for (const FPoint& Point : Points)
	{
		Maximum = FMath::Max(Maximum, Point.Value + Point.Running);
	}
	Invalidate(EInvalidateWidgetReason::Paint);
}

int32 SNavigationStateTimeline::OnPaint(const FPaintArgs& Args, const FGeometry& Geometry,
	const FSlateRect& CullingRect, FSlateWindowElementList& DrawElements, int32 LayerId,
	const FWidgetStyle& Style, bool bParentEnabled) const
{
	const FVector2f Size = Geometry.GetLocalSize();
	const double Duration = FMath::Max(0.000001, RangeEnd - RangeStart);
	const FSlateBrush* const Brush = FAppStyle::GetBrush("WhiteBrush");
	const auto PaintBox = [&Geometry, &DrawElements, LayerId, Brush, this](double X, double Y, double Width, double Height, FColor Color)
	{
		FLinearColor Linear(Color);
		Linear.A *= bRemoved ? 0.35f : 0.9f;
		FSlateDrawElement::MakeBox(DrawElements, LayerId,
			Geometry.ToPaintGeometry(FVector2f(FVector2D(FMath::Max(1., Width), Height)), FSlateLayoutTransform(FVector2f(FVector2D(X, Y)))),
			Brush, ESlateDrawEffect::None, Linear);
	};
	for (const FSpan& Span : Spans)
	{
		const double X = (FMath::Max(Span.Begin, RangeStart) - RangeStart) / Duration * Size.X;
		const double EndX = (FMath::Min(Span.End, RangeEnd) - RangeStart) / Duration * Size.X;
		PaintBox(X, 5., EndX - X, Size.Y - 10., Span.Color);
	}
	for (int32 Index = 0; Index < Points.Num(); ++Index)
	{
		const FPoint& Point = Points[Index];
		const double X = (Point.Time - RangeStart) / Duration * Size.X;
		if (Mode == ENavigationTimeline::Waiting)
		{
			const double EndX = Index + 1 < Points.Num() ? (Points[Index + 1].Time - RangeStart) / Duration * Size.X : Size.X;
			const double WaitingHeight = Point.Value / Maximum * Size.Y;
			const double RunningHeight = Point.Running / Maximum * Size.Y;
			PaintBox(X, Size.Y - WaitingHeight, EndX - X, WaitingHeight, FColor(255, 160, 32));
			PaintBox(X, Size.Y - WaitingHeight - RunningHeight, EndX - X, RunningHeight, FColor(64, 160, 255));
		}
		else if (Mode == ENavigationTimeline::BuildTime)
		{
			const double Height = Point.Value / Maximum * (Size.Y - 2.);
			PaintBox(X - 2., Size.Y - Height, 4., Height, Point.Color);
		}
		else if (Mode == ENavigationTimeline::Polygons)
		{
			PaintBox(X, 3., 2., Size.Y - 6., Point.Color);
		}
		else if (Point.bWarning)
		{
			FSlateDrawElement::MakeText(DrawElements, LayerId + 1,
				Geometry.ToPaintGeometry(FVector2f(10.f, 18.f), FSlateLayoutTransform(FVector2f(FVector2D(X - 4., 0.)))),
				TEXT("!"), FAppStyle::GetFontStyle("BoldFont"), ESlateDrawEffect::None, FLinearColor(Point.Color));
		}
		else
		{
			TArray<FVector2f> Diamond = {FVector2f(FVector2D(X, 4.)), FVector2f(FVector2D(X + 4., Size.Y / 2.)),
				FVector2f(FVector2D(X, Size.Y - 4.)), FVector2f(FVector2D(X - 4., Size.Y / 2.)), FVector2f(FVector2D(X, 4.))};
			FSlateDrawElement::MakeLines(DrawElements, LayerId, Geometry.ToPaintGeometry(), Diamond,
				ESlateDrawEffect::None, FLinearColor(Point.Color), true, 2.f);
		}
	}
	return LayerId + 1;
}
