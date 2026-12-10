// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Mutex.h"
#include "Blueprint/BlueprintExceptionInfo.h"
#include "CoreMinimal.h"
#include "Misc/OutputDevice.h"
#include "HAL/CriticalSection.h"
#include <atomic>

struct FFrame;

// Every UE_LOG line and Blueprint script exception, captured once for whoever subscribes: scene recordings, and
// PlayCheck captures' log summary. Nothing at any call site changes.
namespace UE::PlayCheckScene
{
	namespace Private
	{
		class FNamePattern;
	}

	/** What a captured line is. */
	enum class ECapturedLogKind : uint8
	{
		/** A line some code logged. */
		Line,
		/** A Blueprint script exception: one entry per exception, in place of the lines the engine logs for it. */
		BlueprintException,
	};

	/** The category Blueprint script exceptions are captured under. */
	PLAYCHECKSCENE_API FName GetBlueprintExceptionCategory();

	/** One captured line, stamped on the thread that logged it. Shared, unchanged, by every subscription it reaches. */
	struct FCapturedLogLine
	{
		/** The engine frame it was logged in (for another thread's line, the game thread's frame at that moment). */
		uint64 Frame = 0;
		/** The PIE instance whose world was ticking, or for an exception the world it was thrown in; INDEX_NONE for none. */
		int32 PIEInstance = INDEX_NONE;
		/** Fatal, Error, Warning, Display, Log, Verbose or VeryVerbose, without the flag bits. */
		ELogVerbosity::Type Verbosity = ELogVerbosity::Log;
		ECapturedLogKind Kind = ECapturedLogKind::Line;
		bool bGameThread = false;
		/** True when Message was cut to MaxMessageChars. */
		bool bTruncated = false;
		FName Category;
		/** The line, or an exception's description. */
		FString Message;
		/** An exception's class and function, as BP_Door_C.ExecuteUbergraph_BP_Door; empty for a line. */
		FString Site;
		/** An exception's type as LexBlueprintExceptionType names it (AccessViolation, InfiniteLoop, ...); empty for a line. */
		FString ExceptionType;
		/** An exception's script call stack, innermost first; empty for a line. */
		FString CallStack;
	};
	using FCapturedLogLineRef = TSharedRef<const FCapturedLogLine, ESPMode::ThreadSafe>;

	/** A subscriber's share of the log: the lines routed to it since it last drained. */
	class FLogSubscription
	{
	public:
		PLAYCHECKSCENE_API FLogSubscription(int32 InPIEInstance, ELogVerbosity::Type InMostVerbose, const FString& CategoryPattern);
		PLAYCHECKSCENE_API ~FLogSubscription();

		/** Takes every line queued so far, oldest first, and how many were dropped since the last drain because the queue was full. */
		PLAYCHECKSCENE_API TArray<FCapturedLogLineRef> Drain(int64& OutDropped);

		/** At most this many lines wait between two drains; the rest are counted as dropped. */
		static constexpr int32 MaxQueuedLines = 100000;

	private:
		friend class FLogCapture;

		/** Whether this subscription takes a line at Verbosity, from PIEInstance, in Category. Takes Lock for the category cache. */
		bool Wants(ELogVerbosity::Type Verbosity, int32 LinePIEInstance, FName Category);
		/** Queues Line and returns true, or counts it dropped when the queue is full. */
		bool Enqueue(const FCapturedLogLineRef& Line);
		/** Takes back Line if it is still queued. */
		void TakeBack(const FCapturedLogLine* Line);

		// The PIE instance of the subscriber's world, or INDEX_NONE (outside PIE, or a subscriber of every world) for every line.
		const int32 PIEInstance;
		const ELogVerbosity::Type MostVerbose;
		// Null for every category.
		const TUniquePtr<Private::FNamePattern> Categories;

		UE::FMutex Lock;
		// Whether each category seen so far matches Categories, so the pattern runs once per category. Under Lock.
		TMap<FName, bool> CategoryMatches;
		TArray<FCapturedLogLineRef> Lines;
		int64 Dropped = 0;
	};

	/**
	 * Captures log lines for subscribers. Registered with GLog once, at module startup, and idle (one atomic load per
	 * line) until something subscribes; it lives until the process exits, so GLog never holds a destroyed device.
	 *
	 * Because CanBeUsedOnMultipleThreads() is true, FOutputDeviceRedirector calls Serialize synchronously on the thread
	 * that logged, not later on the log thread, so GFrameCounter and the PIE ID read there are the frame and the PIE world
	 * of the moment the line was logged. That also means Serialize runs on many threads at once: subscribers are read
	 * under a shared lock, each line is built once and only when some subscriber wants it, and nothing in it logs.
	 *
	 * A line goes to every subscription whose PIE instance matches the one that was ticking when it was logged; a line
	 * from another thread or from outside any PIE world goes to every subscription.
	 *
	 * While anything subscribes it also listens to FBlueprintCoreDelegates::OnScriptException, so each script exception
	 * reaches subscribers once, as a BlueprintException entry naming its site and call stack, routed by the PIE world of
	 * the object that threw it, in PIE and -game alike. The lines the engine writes for it on the game thread in the same
	 * frame, the LogScript warning before the broadcast (rate-limited per object, so not one per exception) and in editor
	 * PIE the "PIE: Error: Blueprint Runtime Error" line, are recognised by the exception's description: one still queued
	 * is taken back, and one logged afterwards is dropped.
	 */
	class FLogCapture final : public FOutputDevice
	{
	public:
		PLAYCHECKSCENE_API static FLogCapture& Get();

		/** Module startup and shutdown. */
		PLAYCHECKSCENE_API void Register();
		PLAYCHECKSCENE_API void Unregister();

		/** Lines at MostVerbose or more severe, from categories matching CategoryPattern (empty for all), from PIEInstance's world (INDEX_NONE for every world). Game thread. */
		PLAYCHECKSCENE_API TSharedRef<FLogSubscription> Subscribe(int32 PIEInstance, ELogVerbosity::Type MostVerbose, const FString& CategoryPattern = FString());

		/** After this returns no more lines reach Subscription, so draining it then takes everything it was sent. Game thread. */
		PLAYCHECKSCENE_API void Unsubscribe(const TSharedPtr<FLogSubscription>& Subscription);

		/** What OnScriptException does with an exception. Public for tests, which cannot build the FFrame it is called with. Game thread. */
		PLAYCHECKSCENE_API void CaptureScriptException(const FString& Description, const FString& Site, EBlueprintExceptionType::Type Type, const FString& CallStack, int32 PIEInstance);

		/** Messages longer than this are cut, and marked truncated. */
		static constexpr int32 MaxMessageChars = 4096;

		// FOutputDevice
		PLAYCHECKSCENE_API virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override;
		virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
		virtual bool CanBeUsedOnPanicThread() const override { return false; }

	private:
		FLogCapture() = default;

		void OnScriptException(const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info);
		/**
		 * Queues a line on every subscription that wants it and that Skip does not refuse, building it with MakeLine only
		 * if one does; OutReceived, when given, gets the subscriptions that queued it.
		 */
		template <typename MakeLineType, typename SkipType>
		TSharedPtr<const FCapturedLogLine, ESPMode::ThreadSafe> Deliver(ELogVerbosity::Type Verbosity, int32 PIEInstance, FName Category, MakeLineType&& MakeLine,
			SkipType&& Skip, TArray<const FLogSubscription*>* OutReceived = nullptr);
		/** Starts tracking exception echoes afresh when the engine frame has moved on. Game thread. */
		void BeginEchoFrame();
		void UpdateMostVerboseWanted();

		bool bRegistered = false;
		FRWLock SubscriptionsLock;
		TArray<TSharedRef<FLogSubscription>> Subscriptions;
		std::atomic<int32> SubscriptionCount{ 0 };
		// The most verbose level any subscription wants, so lines nobody wants are dropped before taking a lock.
		std::atomic<int32> MostVerboseWanted{ ELogVerbosity::NoLogging };
		FDelegateHandle ScriptExceptionHandle;
		// Whether nothing else listened to OnScriptException when this started to: the engine then logs a script stack
		// trace for each exception, which listening suppresses, so this logs it instead.
		bool bLogEngineFallbackStack = false;
		// Set while this logs that stack trace, so it is not captured: the exception entry already carries it.
		bool bLoggingFallbackStack = false;

		// Exception echoes, game thread only, for the frame in EchoFrame: the descriptions thrown so far, and the
		// LogScript and PIE lines queued so far that one may yet take back.
		// One exception thrown this frame, and the subscriptions that queued it: only those have its echoes taken back.
		struct FFrameException
		{
			FString Description;
			int32 PIEInstance = INDEX_NONE;
			TArray<const FLogSubscription*> Received;
		};
		uint64 EchoFrame = MAX_uint64;
		TArray<FFrameException> FrameExceptionDescriptions;
		TArray<FCapturedLogLineRef> FrameEchoCandidates;
	};

	/** One distinct message and how many times it was logged. */
	struct FLogMessageCount
	{
		/** The log category, or BlueprintException for a script exception, whose Message ends with its site: "Accessed None ... (BP_Door_C.Open)". */
		FString Category;
		/** "Fatal", "Error" or "Warning". */
		FString Verbosity;
		/** Cut to FLogTally::MaxMessageChars. */
		FString Message;
		int32 Count = 0;
		/** For a script exception, the call stack of its first occurrence; empty otherwise. */
		FString CallStack;
	};

	/**
	 * Counts every Warning, Error and Fatal line, from every world and thread (so every PIE client and the server of a
	 * multiplayer PIE session), while it lives, folding identical lines together, so a summary can say "70x LogScript:
	 * Warning: Accessed None ...". Each Blueprint script exception counts once, as an error. Game thread.
	 */
	class FLogTally
	{
	public:
		PLAYCHECKSCENE_API FLogTally();
		PLAYCHECKSCENE_API ~FLogTally();

		/** Folds in the lines captured since the last call. Call it every so often so the capture's queue never fills. */
		PLAYCHECKSCENE_API void Collect();

		/**
		 * Stops listening and collects the rest, then gives the Error (and Fatal) and Warning totals, how many errors were
		 * script exceptions, and the MaxTop most frequent distinct lines, errors first. The last call: it counts nothing more.
		 */
		PLAYCHECKSCENE_API void Summarize(int32& OutErrors, int32& OutWarnings, int32& OutScriptErrors, TArray<FLogMessageCount>& OutTop, int32 MaxTop = 10);

		/** Folds one line. Public for tests. */
		PLAYCHECKSCENE_API void Add(const FCapturedLogLine& Line);

		/** At most this many distinct errors, and as many distinct warnings, are kept, so warnings never crowd out errors; the totals keep counting. */
		static constexpr int32 MaxKeys = 1000;
		static constexpr int32 MaxMessageChars = 1000;

	private:
		TSharedPtr<FLogSubscription> Subscription;
		int32 ErrorCount = 0;
		int32 WarningCount = 0;
		int32 ScriptErrorCount = 0;
		// "Category|Verbosity|Message" -> count, and how many keys are errors and warnings.
		TMap<FString, int32> Counts;
		int32 ErrorKeys = 0;
		int32 WarningKeys = 0;
		// A script exception's key -> the call stack of its first occurrence.
		TMap<FString, FString> CallStacks;
	};
}
