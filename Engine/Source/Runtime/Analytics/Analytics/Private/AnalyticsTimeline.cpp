// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnalyticsTimeline.h"

#include "Analytics.h"
#include "HAL/PlatformTLS.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"

namespace AnalyticsTimelineOwnership
{
	// OS thread ids are reused once a thread exits, so a new thread could pass as an owner that never called Reset.
	// Tokens are never reused, and 0 is reserved for unowned.
	static std::atomic<uint64> NextToken{1};

	static uint64 GetCallingThreadToken()
	{
		thread_local const uint64 Token = NextToken.fetch_add(1, std::memory_order_relaxed);
		return Token;
	}

	static void LogRejectedCall(uint64 CallingToken, uint64 OwnerToken)
	{
		UE_LOGF(LogAnalytics, Verbose, "FAnalyticsTimeline changed on thread %u (token %llu) but owned by token %llu; the call was ignored.",
			FPlatformTLS::GetCurrentThreadId(), static_cast<unsigned long long>(CallingToken), static_cast<unsigned long long>(OwnerToken));
	}
}

bool FAnalyticsTimeline::ClaimOrCheckOwningThread()
{
	const uint64 CallingToken = AnalyticsTimelineOwnership::GetCallingThreadToken();

	// Claims an unowned timeline; when two threads race for it, exactly one exchange succeeds. On failure the exchange
	// leaves the current owner in CurrentOwner.
	uint64 CurrentOwner = 0;
	if (OwnerToken.compare_exchange_strong(CurrentOwner, CallingToken, std::memory_order_acquire, std::memory_order_acquire)
		|| CurrentOwner == CallingToken)
	{
		return true;
	}

	AnalyticsTimelineOwnership::LogRejectedCall(CallingToken, CurrentOwner);
	return false;
}

bool FAnalyticsTimeline::CheckOwningThread() const
{
	const uint64 CallingToken = AnalyticsTimelineOwnership::GetCallingThreadToken();
	const uint64 CurrentOwner = OwnerToken.load(std::memory_order_acquire);
	if (CurrentOwner == CallingToken)
	{
		return true;
	}

	AnalyticsTimelineOwnership::LogRejectedCall(CallingToken, CurrentOwner);
	return false;
}

bool FAnalyticsTimeline::IsMovableFromByCallingThread(bool& bOutHasState) const
{
	const uint64 CallingToken = AnalyticsTimelineOwnership::GetCallingThreadToken();
	const uint64 CurrentOwner = OwnerToken.load(std::memory_order_acquire);

	// An unowned timeline has nothing recorded, so it isn't read; another thread may claim it at any moment.
	bOutHasState = CurrentOwner == CallingToken;
	if (bOutHasState || CurrentOwner == 0)
	{
		return true;
	}

	AnalyticsTimelineOwnership::LogRejectedCall(CallingToken, CurrentOwner);
	return false;
}

// Moving needs the calling thread to own the source, or the source to be unowned, in which case it is empty and nothing is
// read from it. A source is never claimed just to read it. The result belongs to the moving thread.

FAnalyticsTimeline::FAnalyticsTimeline(FAnalyticsTimeline&& Other)
{
	ClaimOrCheckOwningThread();

	bool bSourceHasState = false;
	if (Other.IsMovableFromByCallingThread(bSourceHasState) && bSourceHasState)
	{
		static_cast<FState&>(*this) = MoveTemp(static_cast<FState&>(Other));
		Other.ClearRecording();
	}
}

FAnalyticsTimeline& FAnalyticsTimeline::operator=(FAnalyticsTimeline&& Other)
{
	bool bSourceHasState = false;
	if (this == &Other || !Other.IsMovableFromByCallingThread(bSourceHasState) || !ClaimOrCheckOwningThread())
	{
		return *this;
	}

	if (bSourceHasState)
	{
		static_cast<FState&>(*this) = MoveTemp(static_cast<FState&>(Other));
		Other.ClearRecording();
		// TFunction move assignment swaps, so the source would otherwise be left holding this timeline's old clock
		Other.ClockFunction = nullptr;
	}
	else
	{
		static_cast<FState&>(*this) = FState();
	}
	return *this;
}

TOptional<FAnalyticsTimelineSnapshot> FAnalyticsTimeline::Snapshot() const
{
	// A read never claims: only the owner can be sure nothing is changing the recording while it is copied.
	if (!CheckOwningThread())
	{
		return {};
	}

	// One clock read for every span, so open spans and their parents agree on when the snapshot was taken.
	const double CapturedSeconds = bStarted ? Now() : 0.0;

	FAnalyticsTimelineSnapshot Snapshot;
	Snapshot.StartUtc = StartUtc;
	Snapshot.CapturedSeconds = CapturedSeconds;
	if (bStarted && !Spans.IsEmpty())
	{
		Snapshot.EndUtc = StartUtc + FTimespan::FromSeconds(GetEndOrAt(Spans[0], CapturedSeconds));
	}

	Snapshot.Spans.Reserve(Spans.Num());
	for (int32 Index = 0; Index < Spans.Num(); ++Index)
	{
		const FAnalyticsTimelineSpan& Span = Spans[Index];
		FAnalyticsTimelineSnapshotSpan& Frozen = Snapshot.Spans.AddDefaulted_GetRef();
		Frozen.Id = Span.Id;
		Frozen.Name = Span.Name;
		Frozen.Kind = Span.Kind;
		Frozen.ParentIndex = Span.ParentIndex;
		Frozen.Depth = Span.Depth;
		Frozen.StartSeconds = Span.StartSeconds;
		Frozen.EndSeconds = GetEndOrAt(Span, CapturedSeconds);
		Frozen.bOpen = Span.IsOpen();
		Frozen.TotalSeconds = Frozen.EndSeconds - Span.StartSeconds;
		Frozen.ExclusiveSeconds = GetExclusiveSecondsAt(Span, CapturedSeconds);
		Frozen.Annotations = Span.Annotations;
	}

	// External blocking in one backwards pass: children come after their parent, so each child's total is final before its
	// parent is reached. A wait counts its whole duration, so what is below it isn't added again.
	TArray<double> BlockingBelow;
	BlockingBelow.SetNumZeroed(Spans.Num());
	for (int32 Index = Spans.Num() - 1; Index >= 0; --Index)
	{
		FAnalyticsTimelineSnapshotSpan& Frozen = Snapshot.Spans[Index];
		Frozen.ExternalBlockingSeconds = Frozen.Kind == EAnalyticsTimelineSpanKind::ExternalBlocking ? Frozen.TotalSeconds : BlockingBelow[Index];
		Frozen.AttributableSeconds = FMath::Max(0.0, Frozen.TotalSeconds - Frozen.ExternalBlockingSeconds);
		if (Snapshot.Spans.IsValidIndex(Frozen.ParentIndex))
		{
			BlockingBelow[Frozen.ParentIndex] += Frozen.ExternalBlockingSeconds;
		}
	}

	return Snapshot;
}

void FAnalyticsTimeline::SetClockFunction(FClockFunction InClock)
{
	if (!ClaimOrCheckOwningThread())
	{
		return;
	}

	ClockFunction = MoveTemp(InClock);
}

double FAnalyticsTimeline::ReadClock() const
{
	return ClockFunction ? ClockFunction() : FPlatformTime::Seconds();
}

void FAnalyticsTimeline::Start()
{
	if (!ClaimOrCheckOwningThread())
	{
		return;
	}

	ClearRecording();
	OriginSeconds = ReadClock();
	StartUtc = FDateTime::UtcNow();
	SessionId = FGuid::NewGuid();
	bStarted = true;
}

void FAnalyticsTimeline::Reset()
{
	if (!CheckOwningThread())
	{
		return;
	}

	ClearRecording();

	// The next owner may be another thread, so the clock goes with this owner's recording rather than running on that thread.
	ClockFunction = nullptr;

	// Released last, with release ordering, so whichever thread claims it next sees it cleared.
	OwnerToken.store(0, std::memory_order_release);
}

void FAnalyticsTimeline::ClearRecording()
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

double FAnalyticsTimeline::GetEndOrAt(const FAnalyticsTimelineSpan& Span, double AtSeconds)
{
	return Span.IsOpen() ? AtSeconds : Span.EndSeconds;
}

double FAnalyticsTimeline::GetExclusiveSecondsAt(const FAnalyticsTimelineSpan& Span, double AtSeconds)
{
	double Result = Span.ExclusiveAccruedSeconds;

	// An open, unsuspended span is still accruing, so add the live stretch.
	if (Span.IsActive())
	{
		Result += AtSeconds - Span.LastResumeSeconds;
	}

	return FMath::Max(0.0, Result);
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
	if (!ClaimOrCheckOwningThread())
	{
		return FAnalyticsTimelineSpanHandle();
	}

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
	if (!CheckOwningThread())
	{
		return;
	}

	const int32 Index = FindIndex(Handle);
	EndSubtreeAt(Index);
}

void FAnalyticsTimeline::End(FName Name)
{
	if (!CheckOwningThread())
	{
		return;
	}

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
	if (!CheckOwningThread())
	{
		return;
	}

	for (int32 Index = Spans.Num() - 1; Index >= 0; --Index)
	{
		EndAt(Index);
	}

	CurrentIndex = INDEX_NONE;
}

void FAnalyticsTimeline::Annotate(FAnalyticsTimelineSpanHandle Handle, FName Key, FString Value)
{
	if (!CheckOwningThread())
	{
		return;
	}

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

	// Only an active span reads the clock: an injected clock may advance on every read.
	return GetExclusiveSecondsAt(*Span, Span->IsActive() ? Now() : 0.0);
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

TOptional<FDateTime> FAnalyticsTimeline::GetEndUtc() const
{
	if (!bStarted || Spans.IsEmpty())
	{
		return {};
	}

	// Span times are measured from Start, so the root's end is already its offset from StartUtc.
	return StartUtc + FTimespan::FromSeconds(GetEndOrNow(Spans[0]));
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
