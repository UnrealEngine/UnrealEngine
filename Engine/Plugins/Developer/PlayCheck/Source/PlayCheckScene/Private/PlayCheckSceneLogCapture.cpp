// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSceneLogCapture.h"
#include "CoreGlobals.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeRWLock.h"
#include "Algo/StableSort.h"
#include "PlayCheckSceneShared.h"
#include "Engine/World.h"
#include "UObject/Package.h"
#include "UObject/Script.h"
#include "UObject/Stack.h"

namespace UE::PlayCheckScene
{
namespace
{
	// A frame logging more LogScript and PIE lines than this has its later ones kept, never taken back.
	constexpr int32 MaxEchoCandidatesPerFrame = 256;

	// An echo is the line of the same world's exception; a line or exception from outside any world matches any.
	bool SameWorld(const int32 A, const int32 B)
	{
		return A == INDEX_NONE || B == INDEX_NONE || A == B;
	}

	TSharedRef<FCapturedLogLine, ESPMode::ThreadSafe> MakeLine(const uint64 Frame, const int32 PIEInstance, const ELogVerbosity::Type Verbosity, const ECapturedLogKind Kind,
		const FName Category, const TCHAR* const Message)
	{
		TSharedRef<FCapturedLogLine, ESPMode::ThreadSafe> Line = MakeShared<FCapturedLogLine, ESPMode::ThreadSafe>();
		Line->Frame = Frame;
		Line->PIEInstance = PIEInstance;
		Line->Verbosity = Verbosity;
		Line->Kind = Kind;
		Line->bGameThread = IsInGameThread();
		Line->Category = Category;
		const int32 Length = FCString::Strlen(Message);
		Line->bTruncated = Length > FLogCapture::MaxMessageChars;
		Line->Message = FString::ConstructFromPtrSize(Message, FMath::Min(Length, FLogCapture::MaxMessageChars));
		return Line;
	}
}

FName GetBlueprintExceptionCategory()
{
	static const FName Category(TEXT("BlueprintException"));
	return Category;
}

FLogSubscription::FLogSubscription(const int32 InPIEInstance, const ELogVerbosity::Type InMostVerbose, const FString& CategoryPattern)
	: PIEInstance(InPIEInstance)
	, MostVerbose(InMostVerbose)
	, Categories(CategoryPattern.IsEmpty() ? nullptr : MakeUnique<Private::FNamePattern>(CategoryPattern))
{
}

FLogSubscription::~FLogSubscription() = default;

TArray<FCapturedLogLineRef> FLogSubscription::Drain(int64& OutDropped)
{
	UE::TScopeLock ScopeLock(Lock);
	OutDropped = Dropped;
	Dropped = 0;
	return MoveTemp(Lines);
}

bool FLogSubscription::Wants(const ELogVerbosity::Type Verbosity, const int32 LinePIEInstance, const FName Category)
{
	const bool bOtherWorld = LinePIEInstance != INDEX_NONE && PIEInstance != INDEX_NONE && LinePIEInstance != PIEInstance;
	if (static_cast<int32>(Verbosity) > static_cast<int32>(MostVerbose) || bOtherWorld)
	{
		return false;
	}
	if (!Categories.IsValid())
	{
		return true;
	}
	UE::TScopeLock ScopeLock(Lock);
	if (const bool* const Matches = CategoryMatches.Find(Category))
	{
		return *Matches;
	}
	return CategoryMatches.Add(Category, Categories->Matches(Category.ToString()));
}

bool FLogSubscription::Enqueue(const FCapturedLogLineRef& Line)
{
	UE::TScopeLock ScopeLock(Lock);
	if (Lines.Num() < MaxQueuedLines)
	{
		Lines.Add(Line);
		return true;
	}
	++Dropped;
	return false;
}

void FLogSubscription::TakeBack(const FCapturedLogLine* const Line)
{
	UE::TScopeLock ScopeLock(Lock);
	// It was queued this frame, so it is near the end.
	for (int32 Index = Lines.Num() - 1; Index >= 0; --Index)
	{
		if (&Lines[Index].Get() == Line)
		{
			Lines.RemoveAt(Index);
			return;
		}
	}
}

FLogCapture& FLogCapture::Get()
{
	// Never destroyed: GLog outlives every static, and a device it still holds must stay valid even when module shutdown is skipped.
	static FLogCapture* const Capture = new FLogCapture();
	return *Capture;
}

void FLogCapture::Register()
{
	if (!bRegistered)
	{
		GLog->AddOutputDevice(this);
		bRegistered = true;
	}
}

void FLogCapture::Unregister()
{
	if (bRegistered)
	{
		GLog->RemoveOutputDevice(this);
		bRegistered = false;
	}
	FBlueprintCoreDelegates::OnScriptException.Remove(ScriptExceptionHandle);
	ScriptExceptionHandle.Reset();
}

TSharedRef<FLogSubscription> FLogCapture::Subscribe(const int32 PIEInstance, const ELogVerbosity::Type MostVerbose, const FString& CategoryPattern)
{
	check(IsInGameThread());
	TSharedRef<FLogSubscription> Subscription = MakeShared<FLogSubscription>(PIEInstance, MostVerbose, CategoryPattern.TrimStartAndEnd());
	{
		FWriteScopeLock WriteLock(SubscriptionsLock);
		Subscriptions.Add(Subscription);
		SubscriptionCount.store(Subscriptions.Num(), std::memory_order_relaxed);
		UpdateMostVerboseWanted();
	}
	if (!ScriptExceptionHandle.IsValid())
	{
		bLogEngineFallbackStack = !FBlueprintCoreDelegates::OnScriptException.IsBound();
		ScriptExceptionHandle = FBlueprintCoreDelegates::OnScriptException.AddRaw(this, &FLogCapture::OnScriptException);
	}
	return Subscription;
}

void FLogCapture::Unsubscribe(const TSharedPtr<FLogSubscription>& Subscription)
{
	check(IsInGameThread());
	if (!Subscription.IsValid())
	{
		return;
	}
	bool bLast = false;
	for (FFrameException& Thrown : FrameExceptionDescriptions)
	{
		Thrown.Received.Remove(Subscription.Get());
	}
	{
		FWriteScopeLock WriteLock(SubscriptionsLock);
		Subscriptions.RemoveAll([&Subscription](const TSharedRef<FLogSubscription>& Candidate) { return Candidate == Subscription; });
		SubscriptionCount.store(Subscriptions.Num(), std::memory_order_relaxed);
		UpdateMostVerboseWanted();
		bLast = Subscriptions.IsEmpty();
	}
	if (bLast)
	{
		FBlueprintCoreDelegates::OnScriptException.Remove(ScriptExceptionHandle);
		ScriptExceptionHandle.Reset();
		FrameExceptionDescriptions.Reset();
		FrameEchoCandidates.Reset();
	}
}

void FLogCapture::UpdateMostVerboseWanted()
{
	int32 MostVerbose = ELogVerbosity::NoLogging;
	for (const TSharedRef<FLogSubscription>& Subscription : Subscriptions)
	{
		MostVerbose = FMath::Max(MostVerbose, static_cast<int32>(Subscription->MostVerbose));
	}
	MostVerboseWanted.store(MostVerbose, std::memory_order_relaxed);
}

void FLogCapture::BeginEchoFrame()
{
	if (EchoFrame != GFrameCounter)
	{
		EchoFrame = GFrameCounter;
		FrameExceptionDescriptions.Reset();
		FrameEchoCandidates.Reset();
	}
}

template <typename MakeLineType, typename SkipType>
TSharedPtr<const FCapturedLogLine, ESPMode::ThreadSafe> FLogCapture::Deliver(const ELogVerbosity::Type Verbosity, const int32 PIEInstance, const FName Category,
	MakeLineType&& MakeLineFunc, SkipType&& Skip, TArray<const FLogSubscription*>* const OutReceived)
{
	TSharedPtr<const FCapturedLogLine, ESPMode::ThreadSafe> Line;
	FReadScopeLock ReadLock(SubscriptionsLock);
	for (const TSharedRef<FLogSubscription>& Subscription : Subscriptions)
	{
		if (!Subscription->Wants(Verbosity, PIEInstance, Category) || Skip(*Subscription))
		{
			continue;
		}
		// Built once, for the first subscriber that wants it, and shared by the rest.
		if (!Line.IsValid())
		{
			Line = MakeLineFunc();
		}
		if (Subscription->Enqueue(Line.ToSharedRef()) && OutReceived != nullptr)
		{
			OutReceived->Add(&Subscription.Get());
		}
	}
	return Line;
}

void FLogCapture::Serialize(const TCHAR* const Message, const ELogVerbosity::Type Verbosity, const FName& Category)
{
	// Nothing below may log: this runs inside the log redirector, on whichever thread logged.
	if (SubscriptionCount.load(std::memory_order_relaxed) == 0 || Message == nullptr || (bLoggingFallbackStack && IsInGameThread()))
	{
		return;
	}
	const ELogVerbosity::Type Level = static_cast<ELogVerbosity::Type>(Verbosity & ELogVerbosity::VerbosityMask);
	if (Level == ELogVerbosity::NoLogging || static_cast<int32>(Level) > MostVerboseWanted.load(std::memory_order_relaxed))
	{
		return;
	}
	// Only the game thread writes GFrameCounter, once a frame; other threads read it unsynchronised, as the engine's own
	// log prefix does (OutputDeviceHelper.cpp). A line from another thread gets the frame the game thread was on then.
	const uint64 Frame = GFrameCounter;
	// A loading thread outside a PIE loading scope has no PIE ID, and asking asserts, so loading-thread lines go to every
	// subscriber. That includes the game thread while it loads as the loading thread, even inside a scope: the scoped
	// value cannot be read without the assert.
	const int32 PIEInstance = IsInAsyncLoadingThread() ? INDEX_NONE : UE::GetPlayInEditorID();

	// The lines a script exception writes: game thread, LogScript or PIE, Warning or worse.
	static const FName LogScriptName(TEXT("LogScript"));
	static const FName PIEName(TEXT("PIE"));
	const bool bMayEcho = (Category == LogScriptName || Category == PIEName) && Level <= ELogVerbosity::Warning && IsInGameThread();
	// The exceptions this frame whose echo this line may be: the same world's, with the description in it.
	TArray<const FFrameException*, TInlineAllocator<2>> Echoed;
	if (bMayEcho)
	{
		BeginEchoFrame();
		for (const FFrameException& Thrown : FrameExceptionDescriptions)
		{
			if (SameWorld(Thrown.PIEInstance, PIEInstance) && FCString::Strstr(Message, *Thrown.Description) != nullptr)  // case-sensitive, as below
			{
				Echoed.Add(&Thrown);
			}
		}
	}
	const TSharedPtr<const FCapturedLogLine, ESPMode::ThreadSafe> Line = Deliver(Level, PIEInstance, Category,
		[&]() { return MakeLine(Frame, PIEInstance, Level, ECapturedLogKind::Line, Category, Message); },
		[&](const FLogSubscription& Subscription)
		{
			// Logged after its exception: only a subscriber that queued the exception has it already.
			return Echoed.ContainsByPredicate([&Subscription](const FFrameException* Thrown) { return Thrown->Received.Contains(&Subscription); });
		});
	if (bMayEcho && Echoed.IsEmpty() && Line.IsValid() && FrameEchoCandidates.Num() < MaxEchoCandidatesPerFrame)
	{
		FrameEchoCandidates.Add(Line.ToSharedRef());
	}
}

void FLogCapture::OnScriptException(const UObject* const ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info)
{
	// Breakpoints and tracepoints are debugger traffic, not errors.
	const TCHAR* const Type = LexBlueprintExceptionType(Info.GetType());
	if (Type == nullptr)
	{
		return;
	}
	// The class that owns the function, not the instance's class, so a broken node in an inherited function reads the
	// same for every child class that runs it.
	const UClass* const OwnerClass = StackFrame.Node != nullptr ? StackFrame.Node->GetOwnerClass() : nullptr;
	const UClass* const SiteClass = OwnerClass != nullptr ? OwnerClass : (ActiveObject != nullptr ? ActiveObject->GetClass() : nullptr);
	const FString Site = FString::Printf(TEXT("%s.%s"), SiteClass != nullptr ? *SiteClass->GetName() : TEXT("None"), *GetNameSafe(StackFrame.Node));
	// The world it was thrown in: the object's own when it has one, else the one ticking. Widgets, the GameInstance and
	// its subsystems, and function libraries live in packages with no PIE ID, so their package says nothing.
	int32 PIEInstance = INDEX_NONE;
	if (const UWorld* const World = ActiveObject != nullptr ? ActiveObject->GetWorld() : nullptr)
	{
		PIEInstance = World->GetOutermost()->GetPIEInstanceID();
	}
	else if (!IsInAsyncLoadingThread())
	{
		PIEInstance = UE::GetPlayInEditorID();
	}
#if DO_BLUEPRINT_GUARD
	// With nothing else listening the engine logs the script stack for each exception, and listening stops it; logged
	// here instead, as the engine would, and not captured, since the entry below carries it.
	static const IConsoleVariable* const ShortScriptWarnings = IConsoleManager::Get().FindConsoleVariable(TEXT("bp.ShortScriptWarnings"));
	if (bLogEngineFallbackStack && (ShortScriptWarnings == nullptr || ShortScriptWarnings->GetInt() == 0))
	{
		TGuardValue<bool> Guard(bLoggingFallbackStack, true);
		UE_LOGF(LogScript, Warning, "%ls", *StackFrame.GetStackTrace());
	}
#endif
	CaptureScriptException(Info.GetDescription().ToString(), Site, Info.GetType(), StackFrame.GetStackTrace(), PIEInstance);
}

void FLogCapture::CaptureScriptException(const FString& Description, const FString& Site, const EBlueprintExceptionType::Type Type, const FString& CallStack,
	const int32 PIEInstance)
{
	check(IsInGameThread());
	const FName Category = GetBlueprintExceptionCategory();
	const uint64 Frame = GFrameCounter;
	TArray<const FLogSubscription*> Received;
	Deliver(ELogVerbosity::Error, PIEInstance, Category,
		[&]()
		{
			TSharedRef<FCapturedLogLine, ESPMode::ThreadSafe> Line = MakeLine(Frame, PIEInstance, ELogVerbosity::Error, ECapturedLogKind::BlueprintException, Category, *Description);
			Line->Site = Site;
			const TCHAR* const TypeName = LexBlueprintExceptionType(Type);
			Line->ExceptionType = TypeName != nullptr ? TypeName : TEXT("");
			Line->CallStack = CallStack;
			return Line;
		},
		[](const FLogSubscription&) { return false; }, &Received);

	// An empty description would match every line.
	if (Description.IsEmpty())
	{
		return;
	}
	BeginEchoFrame();
	// Kept per exception, not per description: two worlds can throw the same one in a frame, and each has its own echoes.
	FrameExceptionDescriptions.Add({ Description, PIEInstance, Received });
	// Take back what it already logged this frame (the LogScript warning, written before the broadcast), from the
	// subscribers that queued the exception: one whose queue was full keeps the warning, so it still has one of the two.
	FReadScopeLock ReadLock(SubscriptionsLock);
	for (int32 Index = FrameEchoCandidates.Num() - 1; Index >= 0; --Index)
	{
		const FCapturedLogLine& Candidate = FrameEchoCandidates[Index].Get();
		if (!SameWorld(Candidate.PIEInstance, PIEInstance) || !Candidate.Message.Contains(Description, ESearchCase::CaseSensitive))
		{
			continue;
		}
		for (const TSharedRef<FLogSubscription>& Subscription : Subscriptions)
		{
			if (Received.Contains(&Subscription.Get()))
			{
				Subscription->TakeBack(&Candidate);
			}
		}
		FrameEchoCandidates.RemoveAtSwap(Index);
	}
}

FLogTally::FLogTally()
	: Subscription(FLogCapture::Get().Subscribe(INDEX_NONE, ELogVerbosity::Warning))
{
}

FLogTally::~FLogTally()
{
	FLogCapture::Get().Unsubscribe(Subscription);
}

void FLogTally::Collect()
{
	int64 Dropped = 0;
	for (const FCapturedLogLineRef& Line : Subscription->Drain(Dropped))
	{
		Add(*Line);
	}
	if (Dropped > 0)
	{
		// Not in the totals, which count what was seen, but where a summary will show it.
		Counts.FindOrAdd(TEXT("LogPlayCheckScene|Warning|log lines not counted: more than 100000 arrived between two collections")) += static_cast<int32>(Dropped);
	}
}

void FLogTally::Add(const FCapturedLogLine& Line)
{
	const bool bError = Line.Verbosity == ELogVerbosity::Fatal || Line.Verbosity == ELogVerbosity::Error;
	if (!bError && Line.Verbosity != ELogVerbosity::Warning)
	{
		return;
	}
	++(bError ? ErrorCount : WarningCount);
	const bool bException = Line.Kind == ECapturedLogKind::BlueprintException;
	ScriptErrorCount += bException ? 1 : 0;
	// The verbosity name keeps the key readable and splits back out in Summarize.
	const FString Message = bException ? FString::Printf(TEXT("%s (%s)"), *Line.Message.Left(MaxMessageChars), *Line.Site) : Line.Message.Left(MaxMessageChars);
	const FString Key = FString::Printf(TEXT("%s|%s|%s"), *Line.Category.ToString(), ToString(Line.Verbosity), *Message);
	if (int32* const Count = Counts.Find(Key))
	{
		++*Count;
	}
	else if ((bError ? ErrorKeys : WarningKeys) < MaxKeys)
	{
		// Errors and warnings each have their own budget: a run of distinct warnings (each "frame N was not drawn",
		// say) cannot leave a later gameplay error out of the summary.
		++(bError ? ErrorKeys : WarningKeys);
		Counts.Add(Key, 1);
		if (bException && !Line.CallStack.IsEmpty())
		{
			CallStacks.Add(Key, Line.CallStack);
		}
	}
}

void FLogTally::Summarize(int32& OutErrors, int32& OutWarnings, int32& OutScriptErrors, TArray<FLogMessageCount>& OutTop, const int32 MaxTop)
{
	// Unsubscribed first, as a recording stops, so a line logged on another thread meanwhile is in the last drain.
	FLogCapture::Get().Unsubscribe(Subscription);
	Collect();
	OutErrors = ErrorCount;
	OutWarnings = WarningCount;
	OutScriptErrors = ScriptErrorCount;
	OutTop.Reset();
	for (const TPair<FString, int32>& Entry : Counts)
	{
		FString Category, Rest;
		Entry.Key.Split(TEXT("|"), &Category, &Rest);
		FLogMessageCount& Message = OutTop.AddDefaulted_GetRef();
		Message.Category = MoveTemp(Category);
		Rest.Split(TEXT("|"), &Message.Verbosity, &Message.Message);
		Message.Count = Entry.Value;
		if (const FString* const CallStack = CallStacks.Find(Entry.Key))
		{
			Message.CallStack = *CallStack;
		}
	}
	// Stable, so equal counts keep the order they were first logged in.
	Algo::StableSort(OutTop, [](const FLogMessageCount& Left, const FLogMessageCount& Right)
	{
		const bool bLeftError = Left.Verbosity != TEXT("Warning");
		const bool bRightError = Right.Verbosity != TEXT("Warning");
		return bLeftError != bRightError ? bLeftError : Left.Count > Right.Count;
	});
	if (OutTop.Num() > MaxTop)
	{
		OutTop.SetNum(MaxTop);
	}
}
}
