// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnalyticsTimeline.h"

#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"

void FAnalyticsTimeline::SetClockFunction(FClockFunction InClock)
{
	ClockFunction = MoveTemp(InClock);
}

double FAnalyticsTimeline::ReadClock() const
{
	return ClockFunction ? ClockFunction() : FPlatformTime::Seconds();
}

void FAnalyticsTimeline::Start()
{
	Reset();
	OriginSeconds = ReadClock();
	StartUtc = FDateTime::UtcNow();
	SessionId = FGuid::NewGuid();
	bStarted = true;
}

void FAnalyticsTimeline::Reset()
{
	Spans.Reset();
	IdToIndex.Reset();
	CurrentIndex = INDEX_NONE;
	OriginSeconds = 0.0;
	StartUtc = FDateTime(0);
	bStarted = false;
	SessionId.Invalidate();
	NextSpanSerial = 0;
}

double FAnalyticsTimeline::Now() const
{
	return ReadClock() - OriginSeconds;
}

double FAnalyticsTimeline::GetEndOrNow(const FAnalyticsTimelineSpan& Span) const
{
	return Span.IsOpen() ? Now() : Span.EndSeconds;
}

int32 FAnalyticsTimeline::FindIndex(FAnalyticsTimelineSpanHandle Handle) const
{
	const int32* Index = IdToIndex.Find(Handle.Id);
	return Index ? *Index : INDEX_NONE;
}

int32 FAnalyticsTimeline::FindSubtreeEnd(int32 Index) const
{
	if (!Spans.IsValidIndex(Index))
	{
		return INDEX_NONE;
	}

	const int32 Depth = Spans[Index].Depth;

	int32 End = Index;
	while (End + 1 < Spans.Num() && Spans[End + 1].Depth > Depth)
	{
		++End;
	}

	return End;
}

FGuid FAnalyticsTimeline::MakeSpanId()
{
	return FGuid(SessionId.A, SessionId.B, SessionId.C, ++NextSpanSerial);
}

FAnalyticsTimelineSpanHandle FAnalyticsTimeline::Begin(FName Name, EAnalyticsTimelineSpanKind Kind)
{
	if (!bStarted)
	{
		Start();
	}

	const int32 ParentIndex = CurrentIndex;
	const int32 ParentDepth = Spans.IsValidIndex(ParentIndex) ? Spans[ParentIndex].Depth : -1;
	const double StartSeconds = Now();
	const int32 NewIndex = Spans.Num();

	FAnalyticsTimelineSpan& NewSpan = Spans.AddDefaulted_GetRef();
	NewSpan.Id = MakeSpanId();
	NewSpan.Name = Name;
	NewSpan.ParentIndex = ParentIndex;
	NewSpan.Depth = ParentDepth + 1;
	NewSpan.StartSeconds = StartSeconds;
	NewSpan.EndSeconds = -1.0;
	NewSpan.LastResumeSeconds = StartSeconds;
	NewSpan.Kind = Kind;

#if MISCTRACE_ENABLED
	// Id-based regions, so overlapping spans sharing a name do not collide.
	NewSpan.TraceRegionId = TRACE_BEGIN_REGION_WITH_ID(*Name.ToString());
#endif

	IdToIndex.Add(NewSpan.Id, NewIndex);

	// Suspend the parent: it is now blocked in this child.
	if (Spans.IsValidIndex(ParentIndex))
	{
		FAnalyticsTimelineSpan& ParentSpan = Spans[ParentIndex];
		if (ParentSpan.IsActive())
		{
			ParentSpan.ExclusiveAccruedSeconds += StartSeconds - ParentSpan.LastResumeSeconds;
		}
		ParentSpan.bChildOpen = true;
	}

	CurrentIndex = NewIndex;
	return FAnalyticsTimelineSpanHandle{Spans[NewIndex].Id};
}

void FAnalyticsTimeline::EndSubtreeAt(int32 Index)
{
	const int32 SubtreeEnd = FindSubtreeEnd(Index);
	if (SubtreeEnd == INDEX_NONE)
	{
		return;
	}

	// Deepest first, so a span never closes while something below it is still open.
	for (int32 Cursor = SubtreeEnd; Cursor >= Index; --Cursor)
	{
		EndAt(Cursor);
	}
}

void FAnalyticsTimeline::EndAt(int32 Index)
{
	if (!Spans.IsValidIndex(Index))
	{
		return;
	}

	FAnalyticsTimelineSpan& Span = Spans[Index];
	if (!Span.IsOpen())
	{
		return;
	}

	const double EndSeconds = Now();
	Span.EndSeconds = EndSeconds;

	// Children are always closed first, so the span is back on its own work and the live stretch is owed to it.
	Span.ExclusiveAccruedSeconds += EndSeconds - Span.LastResumeSeconds;

#if MISCTRACE_ENABLED
	TRACE_END_REGION_WITH_ID(Span.TraceRegionId);
#endif

	const int32 ParentIndex = Span.ParentIndex;

	if (Spans.IsValidIndex(ParentIndex))
	{
		FAnalyticsTimelineSpan& ParentSpan = Spans[ParentIndex];
		ParentSpan.bChildOpen = false;
		if (ParentSpan.IsOpen())
		{
			ParentSpan.LastResumeSeconds = EndSeconds;
		}
	}

	// Rewind current index.
	if (CurrentIndex == Index)
	{
		CurrentIndex = ParentIndex;
	}
}

void FAnalyticsTimeline::End(FAnalyticsTimelineSpanHandle Handle)
{
	const int32 Index = FindIndex(Handle);
	EndSubtreeAt(Index);
}

void FAnalyticsTimeline::End(FName Name)
{
	int32 SpanIdx = Spans.FindLastByPredicate([Name](const FAnalyticsTimelineSpan& Handle) {return Handle.Name == Name && Handle.IsOpen();});
	if (SpanIdx == INDEX_NONE)
	{
		return;
	}

	const int32* Index = IdToIndex.Find(Spans[SpanIdx].Id);
	
	if (Index == nullptr)
	{
		return;
	}

	EndSubtreeAt(*Index);
}

void FAnalyticsTimeline::EndAll()
{
	for (int32 Index = Spans.Num() - 1; Index >= 0; --Index)
	{
		EndAt(Index);
	}

	CurrentIndex = INDEX_NONE;
}

void FAnalyticsTimeline::Annotate(FAnalyticsTimelineSpanHandle Handle, FName Key, FString Value)
{
	const int32 Index = FindIndex(Handle);
	if (Spans.IsValidIndex(Index))
	{
		Spans[Index].Annotations.Add(Key, MoveTemp(Value));
	}
}

TOptional<FAnalyticsTimelineSpan> FAnalyticsTimeline::Find(FAnalyticsTimelineSpanHandle Handle) const
{
	const int32 Index = FindIndex(Handle);
	return Spans.IsValidIndex(Index) ? Spans[Index] : TOptional<FAnalyticsTimelineSpan>{};
}

const FAnalyticsTimelineSpan* FAnalyticsTimeline::FindRef(FAnalyticsTimelineSpanHandle Handle) const
{
	const int32 Index = FindIndex(Handle);
	return Spans.IsValidIndex(Index) ? &Spans[Index] : nullptr;
}

FAnalyticsTimelineSpanHandle FAnalyticsTimeline::GetCurrent() const
{
	return Spans.IsValidIndex(CurrentIndex) ? FAnalyticsTimelineSpanHandle{Spans[CurrentIndex].Id} : FAnalyticsTimelineSpanHandle();
}

FAnalyticsTimelineSpanHandle FAnalyticsTimeline::GetParent(FAnalyticsTimelineSpanHandle Handle) const
{
	const FAnalyticsTimelineSpan* Span = FindRef(Handle);
	if (!Span || !Spans.IsValidIndex(Span->ParentIndex))
	{
		return FAnalyticsTimelineSpanHandle();
	}

	return FAnalyticsTimelineSpanHandle{Spans[Span->ParentIndex].Id};
}

void FAnalyticsTimeline::GetChildren(FAnalyticsTimelineSpanHandle Handle, TArray<FAnalyticsTimelineSpanHandle>& OutChildren) const
{
	OutChildren.Reset();

	const int32 Index = FindIndex(Handle);
	const int32 SubtreeEnd = FindSubtreeEnd(Index);
	if (SubtreeEnd == INDEX_NONE)
	{
		return;
	}

	const int32 ChildDepth = Spans[Index].Depth + 1;
	for (int32 Cursor = Index + 1; Cursor <= SubtreeEnd; ++Cursor)
	{
		if (Spans[Cursor].Depth == ChildDepth)
		{
			OutChildren.Add(FAnalyticsTimelineSpanHandle{Spans[Cursor].Id});
		}
	}
}

void FAnalyticsTimeline::GetDescendants(FAnalyticsTimelineSpanHandle Handle, TArray<FAnalyticsTimelineSpanHandle>& OutDescendants) const
{
	OutDescendants.Reset();

	const int32 Index = FindIndex(Handle);
	const int32 SubtreeEnd = FindSubtreeEnd(Index);
	if (SubtreeEnd == INDEX_NONE)
	{
		return;
	}

	OutDescendants.Reserve(SubtreeEnd - Index);
	for (int32 Cursor = Index + 1; Cursor <= SubtreeEnd; ++Cursor)
	{
		OutDescendants.Add(FAnalyticsTimelineSpanHandle{Spans[Cursor].Id});
	}
}

FAnalyticsTimelineSpanHandle FAnalyticsTimeline::GetRoot() const
{
	return Spans.Num() > 0 ? FAnalyticsTimelineSpanHandle{Spans[0].Id} : FAnalyticsTimelineSpanHandle();
}

bool FAnalyticsTimeline::IsDescendantOf(FAnalyticsTimelineSpanHandle Handle, FAnalyticsTimelineSpanHandle Ancestor) const
{
	const int32 AncestorIndex = FindIndex(Ancestor);

	if (!Spans.IsValidIndex(AncestorIndex))
	{
		return false;
	}

	int32 Index = FindIndex(Handle);
	while (Spans.IsValidIndex(Index))
	{
		Index = Spans[Index].ParentIndex;
		if (Index == AncestorIndex)
		{
			return true;
		}
	}
	return false;
}

double FAnalyticsTimeline::GetTotalSeconds(FAnalyticsTimelineSpanHandle Handle) const
{
	const FAnalyticsTimelineSpan* Span = FindRef(Handle);
	return Span ? GetEndOrNow(*Span) - Span->StartSeconds : 0.0;
}

bool FAnalyticsTimeline::IsSelfActive(FAnalyticsTimelineSpanHandle Handle) const
{
	const FAnalyticsTimelineSpan* Span = FindRef(Handle);
	return Span && Span->IsActive();
}

double FAnalyticsTimeline::GetExclusiveSeconds(FAnalyticsTimelineSpanHandle Handle) const
{
	const FAnalyticsTimelineSpan* Span = FindRef(Handle);
	if (!Span)
	{
		return 0.0;
	}

	double Result = Span->ExclusiveAccruedSeconds;

	// An open, unsuspended span is still accruing, so add the live stretch.
	if (Span->IsActive())
	{
		Result += Now() - Span->LastResumeSeconds;
	}

	return FMath::Max(0.0, Result);
}

double FAnalyticsTimeline::GetExternalBlockingSeconds(FAnalyticsTimelineSpanHandle Handle) const
{
	const int32 Index = FindIndex(Handle);
	const int32 SubtreeEnd = FindSubtreeEnd(Index);
	if (SubtreeEnd == INDEX_NONE)
	{
		return 0.0;
	}

	double Total = 0.0;
	for (int32 Cursor = Index; Cursor <= SubtreeEnd; ++Cursor)
	{
		const FAnalyticsTimelineSpan& Candidate = Spans[Cursor];
		if (Candidate.Kind == EAnalyticsTimelineSpanKind::ExternalBlocking)
		{
			Total += GetEndOrNow(Candidate) - Candidate.StartSeconds;

			// Anything below a wait is already inside it, so skip the subtree rather than count it twice.
			Cursor = FindSubtreeEnd(Cursor);
		}
	}

	return Total;
}

double FAnalyticsTimeline::GetAttributableSeconds(FAnalyticsTimelineSpanHandle Handle) const
{
	return FMath::Max(0.0, GetTotalSeconds(Handle) - GetExternalBlockingSeconds(Handle));
}

FString FAnalyticsTimeline::ToString() const
{
	FString Result;
	Result += TEXT("Span                                       Total    Excl   Block\n");

	// Storage order is tree order, so indenting by Depth is enough.
	for (const FAnalyticsTimelineSpan& Span : Spans)
	{
		const FAnalyticsTimelineSpanHandle Handle{Span.Id};

		FString Label = FString::ChrN(Span.Depth * 2, TEXT(' ')) + Span.Name.ToString();
		if (Span.Kind == EAnalyticsTimelineSpanKind::ExternalBlocking)
		{
			Label += TEXT(" [ext]");
		}
		if (Span.IsOpen())
		{
			Label += TEXT(" [open]");
		}

		Result += FString::Printf(TEXT("%-40s %7.3f %7.3f %7.3f\n"),
			*Label,
			GetTotalSeconds(Handle),
			GetExclusiveSeconds(Handle),
			GetExternalBlockingSeconds(Handle));

		for (const TPair<FName, FString>& Annotation : Span.Annotations)
		{
			Result += FString::Printf(TEXT("%s- %s: %s\n"),
				*FString::ChrN((Span.Depth + 1) * 2, TEXT(' ')),
				*Annotation.Key.ToString(),
				*Annotation.Value);
		}
	}

	return Result;
}
