// Copyright Epic Games, Inc. All Rights Reserved.

#include "Debugging/WidgetLifetimeRecorder.h"

#include "Blueprint/UserWidget.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Slate/SObjectWidget.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "Widgets/InvalidateWidgetReason.h"
#include "Widgets/SWidget.h"

#if UE_WITH_UMG_DEBUGGING

DEFINE_LOG_CATEGORY_STATIC(LogWidgetLifetime, Log, All);

namespace UE::UMG::Debugging::Private
{
	/** Every hook fires on a live, fully constructed widget, so every field is safe to read. */
	static FUMGWidgetLifetimeEvent MakeLifetimeEvent(const UUserWidget& Widget, EUMGWidgetLifetimeEventType EventType)
	{
		FUMGWidgetLifetimeEvent Event;
		Event.TimeSeconds = FPlatformTime::Seconds();
		Event.FrameCounter = static_cast<int64>(GFrameCounter);
		Event.EventType = EventType;
		Event.WidgetName = Widget.GetName();
		Event.ClassName = Widget.GetClass()->GetName();
		Event.PathName = Widget.GetPathName();
		Event.ObjectId = FString::Printf(TEXT("%p"), &Widget);
		if (const ULocalPlayer* LocalPlayer = Widget.GetOwningLocalPlayer())
		{
			Event.PlayerIndex = LocalPlayer->GetLocalPlayerIndex();
			Event.PlatformUserId = LocalPlayer->GetPlatformUserId().GetInternalId();
		}
		if (const UWorld* World = Widget.GetWorld())
		{
			Event.PIEInstance = World->GetOutermost()->GetPIEInstanceID();
		}
		return Event;
	}

#if WITH_SLATE_DEBUGGING
	/** The user widget owning this root Slate widget, or null. Child invalidations propagate to the root, so the root suffices. */
	static const UUserWidget* GetUserWidgetForRoot(const SWidget* SlateWidget)
	{
		static const FName ObjectWidgetType("SObjectWidget");
		if (!SlateWidget || SlateWidget->GetType() != ObjectWidgetType)
		{
			return nullptr;
		}
		return static_cast<const SObjectWidget*>(SlateWidget)->GetWidgetObject();
	}
#endif
}

namespace UE::UMG::Debugging
{
FWidgetLifetimeRecorder& FWidgetLifetimeRecorder::Get()
{
	static FWidgetLifetimeRecorder Recorder;
	return Recorder;
}

void FWidgetLifetimeRecorder::Start(int32 InBufferSize, bool bInCaptureInvalidations)
{
	check(IsInGameThread());

	Stop();

	BufferCapacity = FMath::Max(1, InBufferSize);
	Buffer.Empty(static_cast<uint32>(BufferCapacity));
	DroppedCount = 0;
	NextSeq = 0;
	++Epoch;

	ConstructHandle = FDebugging::OnUserWidgetConstructed.AddRaw(this, &FWidgetLifetimeRecorder::OnUserWidgetConstructed);
	DestructHandle = FDebugging::OnUserWidgetDestructed.AddRaw(this, &FWidgetLifetimeRecorder::OnUserWidgetDestructed);
	RebuiltHandle = FDebugging::OnUserWidgetRebuilt.AddRaw(this, &FWidgetLifetimeRecorder::OnUserWidgetRebuilt);
	bCaptureInvalidations = bInCaptureInvalidations;
#if WITH_SLATE_DEBUGGING
	if (bCaptureInvalidations)
	{
		InvalidateHandle = FSlateDebugging::WidgetInvalidateEvent.AddRaw(this, &FWidgetLifetimeRecorder::OnSlateWidgetInvalidated);
	}
#else
	if (bCaptureInvalidations)
	{
		UE_LOGF(LogWidgetLifetime, Warning, "Invalidation capture was requested but WITH_SLATE_DEBUGGING is off in this build; no Invalidated events will be recorded.");
	}
#endif
	bRecording = true;

	UE_LOGF(LogWidgetLifetime, Log, "Widget lifetime logging started (buffer=%d, invalidations=%ls).",
		BufferCapacity, bCaptureInvalidations ? TEXT("on") : TEXT("off"));
}

void FWidgetLifetimeRecorder::Stop()
{
	check(IsInGameThread());

	if (!bRecording)
	{
		return;
	}

	bRecording = false;

	FDebugging::OnUserWidgetConstructed.Remove(ConstructHandle);
	ConstructHandle.Reset();
	FDebugging::OnUserWidgetDestructed.Remove(DestructHandle);
	DestructHandle.Reset();
	FDebugging::OnUserWidgetRebuilt.Remove(RebuiltHandle);
	RebuiltHandle.Reset();
#if WITH_SLATE_DEBUGGING
	if (InvalidateHandle.IsValid())
	{
		FSlateDebugging::WidgetInvalidateEvent.Remove(InvalidateHandle);
		InvalidateHandle.Reset();
	}
#endif

	UE_LOGF(LogWidgetLifetime, Log, "Widget lifetime logging stopped.");
}

void FWidgetLifetimeRecorder::Clear()
{
	check(IsInGameThread());

	Buffer.Reset();
	DroppedCount = 0;
	NextSeq = 0;
	++Epoch;
}

FUMGWidgetLifetimeLogStatus FWidgetLifetimeRecorder::GetStatus() const
{
	check(IsInGameThread());

	FUMGWidgetLifetimeLogStatus Status;
	Status.bRecording = bRecording;
	Status.bCapturingInvalidations = IsCapturingInvalidations();
	Status.RecordCount = Buffer.Num();
	Status.DroppedCount = DroppedCount;
	if (!Buffer.IsEmpty())
	{
		Status.FirstTimeSeconds = Buffer.First().TimeSeconds;
		Status.LastTimeSeconds = Buffer.Last().TimeSeconds;
	}
	return Status;
}

void FWidgetLifetimeRecorder::ForEachEventNewestFirst(TFunctionRef<bool(const FUMGWidgetLifetimeEvent&)> Visitor) const
{
	check(IsInGameThread());

	for (int32 Index = Buffer.Num() - 1; Index >= 0; --Index)
	{
		if (!Visitor(Buffer[Index]))
		{
			return;
		}
	}
}

void FWidgetLifetimeRecorder::GetEventsAfterSeq(int64 AfterSeq, TArray<FUMGWidgetLifetimeEvent>& Out) const
{
	check(IsInGameThread());

	const int32 First = FindFirstIndexAfterSeq(AfterSeq);
	Out.Reset(Buffer.Num() - First);
	for (int32 Index = First; Index < Buffer.Num(); ++Index)
	{
		Out.Add(Buffer[Index]);
	}
}

bool FWidgetLifetimeRecorder::TryGetEventBySeq(int64 Seq, FUMGWidgetLifetimeEvent& OutEvent) const
{
	check(IsInGameThread());

	const int32 Index = FindFirstIndexAfterSeq(Seq - 1);
	if (Index >= Buffer.Num() || Buffer[Index].Seq != Seq)
	{
		return false;
	}

	OutEvent = Buffer[Index];
	return true;
}

int32 FWidgetLifetimeRecorder::FindFirstIndexAfterSeq(int64 AfterSeq) const
{
	if (Buffer.IsEmpty())
	{
		return 0;
	}

	const int64 FirstSeq = Buffer.First().Seq;
	const int64 Offset = AfterSeq + 1 - FirstSeq;
	return static_cast<int32>(FMath::Clamp<int64>(Offset, 0, Buffer.Num()));
}

void FWidgetLifetimeRecorder::OnUserWidgetConstructed(const FDebugging::FUserWidgetLifetimeArgs& Args)
{
	check(IsInGameThread());

	if (Args.UserWidget)
	{
		AddEvent(UE::UMG::Debugging::Private::MakeLifetimeEvent(*Args.UserWidget, EUMGWidgetLifetimeEventType::Constructed));
	}
}

void FWidgetLifetimeRecorder::OnUserWidgetDestructed(const FDebugging::FUserWidgetLifetimeArgs& Args)
{
	check(IsInGameThread());

	if (Args.UserWidget)
	{
		AddEvent(UE::UMG::Debugging::Private::MakeLifetimeEvent(*Args.UserWidget, EUMGWidgetLifetimeEventType::Destructed));
	}
}

void FWidgetLifetimeRecorder::OnUserWidgetRebuilt(const FDebugging::FUserWidgetLifetimeArgs& Args)
{
	check(IsInGameThread());

	// Designer previews are rebuilt too but never reach NativeConstruct; keep them out of the log.
	if (Args.UserWidget && !Args.UserWidget->IsDesignTime())
	{
		AddEvent(UE::UMG::Debugging::Private::MakeLifetimeEvent(*Args.UserWidget, EUMGWidgetLifetimeEventType::Rebuilt));
	}
}

#if WITH_SLATE_DEBUGGING
void FWidgetLifetimeRecorder::OnSlateWidgetInvalidated(const FSlateDebuggingInvalidateArgs& Args)
{
	if (!IsInGameThread())
	{
		return;
	}

	const UUserWidget* Widget = UE::UMG::Debugging::Private::GetUserWidgetForRoot(Args.WidgetInvalidated);
	if (!Widget || Widget->IsDesignTime())
	{
		return;
	}

	FUMGWidgetLifetimeEvent Event = UE::UMG::Debugging::Private::MakeLifetimeEvent(*Widget, EUMGWidgetLifetimeEventType::Invalidated);
	Event.Detail = Args.InvalidateWidgetReason != EInvalidateWidgetReason::None
		? LexToString(Args.InvalidateWidgetReason)
		: FString(TEXT("InvalidationRoot"));
	if (Args.WidgetInvalidateInvestigator)
	{
		Event.Detail += FString::Printf(TEXT(" by %s"), *Args.WidgetInvalidateInvestigator->GetTypeAsString());
	}
	AddEvent(MoveTemp(Event));
}
#endif

void FWidgetLifetimeRecorder::AddEvent(FUMGWidgetLifetimeEvent&& Event)
{
	Event.Seq = NextSeq++;

	if (!Buffer.IsEmpty() && Buffer.Num() >= BufferCapacity)
	{
		Buffer.PopFront();
		++DroppedCount;
	}
	Buffer.Add(MoveTemp(Event));
}
}

#endif // UE_WITH_UMG_DEBUGGING
