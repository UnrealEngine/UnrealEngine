// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/WarnFilterScope.h"

#include "Containers/Array.h"
#include "CoreGlobals.h"
#include "HAL/CriticalSection.h"
#include "Internationalization/Regex.h"
#include "Logging/LogCategory.h"
#include "Logging/LogSuppressionInterface.h"
#include "Logging/StructuredLog.h"
#include "Misc/AssertionMacros.h"
#include "Misc/FeedbackContext.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "Misc/StringBuilder.h"
#include "Templates/UnrealTemplate.h"

#include <atomic>

namespace UE::Testing::Private
{

struct FWarnFilter
{
	TUniqueFunction<bool(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category)> Handler;
};

struct FExpectedLogEntry
{
	FName CategoryName;
	/** Null for any category, or for a category which was not registered when the scope was constructed */
	const FLogCategoryBase* Category = nullptr;
	ELogVerbosity::Type Verbosity = ELogVerbosity::Error;
	FString Pattern;
	TOptional<FRegexPattern> PatternRegex;
	FExpectedLogCount ExpectedCount = FExpectedLogCount::Exactly(1);
	EAutomationExpectedMessageFlags::MatchType CompareType = EAutomationExpectedMessageFlags::Contains;
	std::atomic<int32> Count = 0;

	void Init(FName InCategoryName, const FLogCategoryBase* InCategory, ELogVerbosity::Type InVerbosity, FStringView InPattern,
		FExpectedLogCount InExpectedCount, EAutomationExpectedMessageFlags::MatchType InCompareType, EExpectedLogPattern PatternType)
	{
		CategoryName = InCategoryName;
		Category = InCategory;
		Verbosity = ELogVerbosity::Type(InVerbosity & ELogVerbosity::VerbosityMask);
		Pattern = FString(InPattern);
		if (PatternType == EExpectedLogPattern::Regex)
		{
			PatternRegex = MakeExpectedMessageRegex(Pattern, InCompareType);
		}
		ExpectedCount = InExpectedCount;
		CompareType = InCompareType;
	}

	bool MatchesCategoryAndVerbosity(const FName& InCategoryName, ELogVerbosity::Type InVerbosity) const
	{
		return InVerbosity == Verbosity && (CategoryName.IsNone() || InCategoryName == CategoryName);
	}

	bool MatchesMessage(const TCHAR* Message) const
	{
		return MatchesExpectedMessage(Message, Pattern, PatternRegex.GetPtrOrNull(), CompareType);
	}
};

enum class ELineAction
{
	Write,
	WriteAsVerbose,
	Drop,
};

/** Set while the feedback context forwards a line it has counted, so the counting device does not count it again */
thread_local bool bForwardingCountedLine = false;

/**
 * The filters and expectations of the scopes which exist, and the one GWarn wrapper and GLog device they share. The
 * wrapper and the device are installed when the first scope is constructed and removed when the last one is
 * destroyed.
 */
class FLogInterceptor
{
public:
	static FLogInterceptor& Get()
	{
		// Never destroyed: a logging thread may still be in the wrapper or the device after the last scope is gone
		static FLogInterceptor* Interceptor = new FLogInterceptor();
		return *Interceptor;
	}

	void Add(FWarnFilter* Filter, FExpectedLogEntry* Entry)
	{
		Install();
		FScopeLock Lock(&RegistryLock);
		Registered.Add({ Filter, Entry });
		NumRegistered.store(Registered.Num(), std::memory_order_release);
	}

	void Remove(FWarnFilter* Filter, FExpectedLogEntry* Entry)
	{
		{
			FScopeLock Lock(&RegistryLock);
			Registered.RemoveSingle({ Filter, Entry });
			NumRegistered.store(Registered.Num(), std::memory_order_release);
		}
		Uninstall();
	}

	/**
	 * Counts the line for every expectation it matches and returns how to write it. GetMessage is only called when an
	 * expectation's category and verbosity match, or to pass the message to a filter. Filters only see the lines which
	 * go through GWarn.
	 */
	template <typename GetMessageType>
	ELineAction Classify(const FName& CategoryName, ELogVerbosity::Type Verbosity, GetMessageType&& GetMessage, bool bThroughWarn)
	{
		// Matching takes a lock, which is not safe while the process is crashing
		if (NumRegistered.load(std::memory_order_acquire) == 0 || GIsCriticalError)
		{
			return ELineAction::Write;
		}

		const ELogVerbosity::Type LineVerbosity = ELogVerbosity::Type(Verbosity & ELogVerbosity::VerbosityMask);
		const TCHAR* Message = nullptr;
		ELineAction Action = ELineAction::Write;

		// Recursive, so a filter may log
		FScopeLock Lock(&RegistryLock);
		for (int32 Index = Registered.Num() - 1; Index >= 0; --Index)
		{
			const FRegistered Item = Registered[Index];
			if (FExpectedLogEntry* Entry = Item.Entry)
			{
				if (!Entry->MatchesCategoryAndVerbosity(CategoryName, LineVerbosity))
				{
					continue;
				}
				if (Message == nullptr)
				{
					Message = GetMessage();
				}
				if (!Entry->MatchesMessage(Message))
				{
					continue;
				}

				Entry->Count.fetch_add(1, std::memory_order_relaxed);

				// Written like a Verbose line of the category: only when the category logs Verbose lines
				const bool bCategoryLogsVerbose = Entry->Category != nullptr && Entry->Category->GetVerbosity() >= ELogVerbosity::Verbose;
				if (Action != ELineAction::WriteAsVerbose)
				{
					Action = bCategoryLogsVerbose ? ELineAction::WriteAsVerbose : ELineAction::Drop;
				}
			}
			else if (bThroughWarn && Action == ELineAction::Write && Item.Filter && Item.Filter->Handler)
			{
				if (Message == nullptr)
				{
					Message = GetMessage();
				}
				if (Item.Filter->Handler(Message, Verbosity, CategoryName))
				{
					Action = ELineAction::Drop;
				}
			}
		}

		return Action;
	}

private:
	struct FRegistered
	{
		FWarnFilter* Filter = nullptr;
		FExpectedLogEntry* Entry = nullptr;

		bool operator==(const FRegistered& Other) const
		{
			return Filter == Other.Filter && Entry == Other.Entry;
		}
	};

	/** Lines logged at Display, Warning and Error verbosity, which go through GWarn, are counted and filtered here */
	class FFeedbackWrapper final : public FFeedbackContext
	{
	public:
		explicit FFeedbackWrapper(FLogInterceptor& InInterceptor)
			: Interceptor(InInterceptor)
		{
		}

		/** Puts the wrapper in front of GWarn, with the flags GWarn has */
		void WrapGWarn()
		{
			FFeedbackContext* Inner = GWarn;
			TreatWarningsAsErrors = Inner->TreatWarningsAsErrors;
			TreatErrorsAsWarnings = Inner->TreatErrorsAsWarnings;
			Destination.store(Inner, std::memory_order_release);
			GWarn = this;
		}

		/** Gives GWarn back to the context it wraps, with the flags set on the wrapper meanwhile */
		void UnwrapGWarn()
		{
			FFeedbackContext* Inner = GetDestination();
			SyncFlags(*Inner);
			GWarn = Inner;
		}

		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& CategoryName) override
		{
			const ELineAction Action = Interceptor.Classify(CategoryName, Verbosity, [Message] { return Message; }, true);
			if (Action != ELineAction::Drop)
			{
				FFeedbackContext& Inner = Prepare();
				TGuardValue<bool> Forwarding(bForwardingCountedLine, true);
				Inner.Serialize(Message, Action == ELineAction::WriteAsVerbose ? LowerVerbosity(Verbosity) : Verbosity, CategoryName);
			}
		}

		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& CategoryName, double Time) override
		{
			const ELineAction Action = Interceptor.Classify(CategoryName, Verbosity, [Message] { return Message; }, true);
			if (Action != ELineAction::Drop)
			{
				FFeedbackContext& Inner = Prepare();
				TGuardValue<bool> Forwarding(bForwardingCountedLine, true);
				Inner.Serialize(Message, Action == ELineAction::WriteAsVerbose ? LowerVerbosity(Verbosity) : Verbosity, CategoryName, Time);
			}
		}

		virtual void SerializeRecord(const UE::FLogRecord& Record) override
		{
			TStringBuilder<512> Text;
			const auto GetMessage = [&Record, &Text]
			{
				Record.FormatMessageTo(Text);
				return *Text;
			};

			const ELineAction Action = Interceptor.Classify(Record.GetCategoryName(), Record.GetVerbosity(), GetMessage, true);
			if (Action == ELineAction::Drop)
			{
				return;
			}

			FFeedbackContext& Inner = Prepare();
			TGuardValue<bool> Forwarding(bForwardingCountedLine, true);
			if (Action == ELineAction::WriteAsVerbose)
			{
				UE::FLogRecord LoweredRecord = Record;
				LoweredRecord.SetVerbosity(LowerVerbosity(Record.GetVerbosity()));
				Inner.SerializeRecord(LoweredRecord);
			}
			else
			{
				Inner.SerializeRecord(Record);
			}
		}

		virtual void Flush() override
		{
			GetDestination()->Flush();
		}

		virtual bool CanBeUsedOnMultipleThreads() const override
		{
			return GetDestination()->CanBeUsedOnMultipleThreads();
		}

		virtual bool YesNof(const FText& Question) override
		{
			return GetDestination()->YesNof(Question);
		}

		virtual bool ReceivedUserCancel() override
		{
			return GetDestination()->ReceivedUserCancel();
		}

		virtual FContextSupplier* GetContext() const override
		{
			return GetDestination()->GetContext();
		}

		virtual void SetContext(FContextSupplier* InContext) override
		{
			GetDestination()->SetContext(InContext);
		}

	private:
		static ELogVerbosity::Type LowerVerbosity(ELogVerbosity::Type Verbosity)
		{
			return ELogVerbosity::Type((Verbosity & ~ELogVerbosity::VerbosityMask) | ELogVerbosity::Verbose);
		}

		FFeedbackContext* GetDestination() const
		{
			return Destination.load(std::memory_order_acquire);
		}

		/**
		 * Code which sets the flags through GWarn sets the wrapper's, while the wrapped context is the one which
		 * applies them. History, slow tasks and the other state of FFeedbackContext stay the wrapper's own.
		 */
		void SyncFlags(FFeedbackContext& Inner) const
		{
			if (Inner.TreatWarningsAsErrors != TreatWarningsAsErrors)
			{
				Inner.TreatWarningsAsErrors = TreatWarningsAsErrors;
			}
			if (Inner.TreatErrorsAsWarnings != TreatErrorsAsWarnings)
			{
				Inner.TreatErrorsAsWarnings = TreatErrorsAsWarnings;
			}
		}

		FFeedbackContext& Prepare() const
		{
			FFeedbackContext& Inner = *GetDestination();
			SyncFlags(Inner);
			return Inner;
		}

		FLogInterceptor& Interceptor;
		std::atomic<FFeedbackContext*> Destination = nullptr;
	};

	/**
	 * Counts the lines which do not go through the wrapper, lines below Display verbosity for instance. It is called
	 * on the thread which logs, as the line is logged.
	 */
	class FCountingDevice final : public FOutputDevice
	{
	public:
		explicit FCountingDevice(FLogInterceptor& InInterceptor)
			: Interceptor(InInterceptor)
		{
		}

		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& CategoryName) override
		{
			if (!bForwardingCountedLine)
			{
				Interceptor.Classify(CategoryName, Verbosity, [Message] { return Message; }, false);
			}
		}

		virtual void SerializeRecord(const UE::FLogRecord& Record) override
		{
			if (!bForwardingCountedLine)
			{
				TStringBuilder<512> Text;
				const auto GetMessage = [&Record, &Text]
				{
					Record.FormatMessageTo(Text);
					return *Text;
				};
				Interceptor.Classify(Record.GetCategoryName(), Record.GetVerbosity(), GetMessage, false);
			}
		}

		virtual bool CanBeUsedOnAnyThread() const override
		{
			return true;
		}

		virtual bool CanBeUsedOnMultipleThreads() const override
		{
			return true;
		}

	private:
		FLogInterceptor& Interceptor;
	};

	FLogInterceptor()
		: Wrapper(*this)
		, CountingDevice(*this)
	{
	}

	/** Called before a scope registers, so lines GLog replays to the new device from its backlog are not counted */
	void Install()
	{
		FScopeLock Lock(&InstallLock);
		if (++NumScopes != 1)
		{
			return;
		}

		bWrappedGWarn = GWarn != nullptr && GWarn != &Wrapper;
		if (bWrappedGWarn)
		{
			Wrapper.WrapGWarn();
		}
		if (GLog)
		{
			GLog->AddOutputDevice(&CountingDevice);
		}
	}

	void Uninstall()
	{
		FScopeLock Lock(&InstallLock);
		if (--NumScopes != 0)
		{
			return;
		}

		if (GLog)
		{
			GLog->RemoveOutputDevice(&CountingDevice);
		}
		// The wrapper can only take itself out of the chain while it is GWarn. Code which replaces GWarn while a scope
		// exists has to put it back before the last scope is destroyed: if it restored the context the wrapper wraps,
		// the lines since then were neither counted nor filtered, and if it wrapped the wrapper, that context would
		// keep forwarding to it.
		if (bWrappedGWarn)
		{
			bWrappedGWarn = false;
			if (GWarn == &Wrapper)
			{
				Wrapper.UnwrapGWarn();
			}
			else
			{
				ensureMsgf(false, TEXT("GWarn was replaced while a FWarnFilterScope or FExpectedLogScope existed, and was not restored before the last one was destroyed."));
			}
		}
	}

	FFeedbackWrapper Wrapper;
	FCountingDevice CountingDevice;

	/** Guards NumScopes and bWrappedGWarn. GLog is never called while RegistryLock is held. */
	FCriticalSection InstallLock;
	int32 NumScopes = 0;
	/** Whether the first scope put the wrapper in front of GWarn */
	bool bWrappedGWarn = false;

	FCriticalSection RegistryLock;
	TArray<FRegistered> Registered;
	std::atomic<int32> NumRegistered = 0;
};

} // namespace UE::Testing::Private

FWarnFilterScope::FWarnFilterScope(TUniqueFunction<bool(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category)> LogHandler)
	: Filter(MakePimpl<UE::Testing::Private::FWarnFilter>())
{
	Filter->Handler = MoveTemp(LogHandler);
	UE::Testing::Private::FLogInterceptor::Get().Add(Filter.Get(), nullptr);
}

FWarnFilterScope::~FWarnFilterScope()
{
	UE::Testing::Private::FLogInterceptor::Get().Remove(Filter.Get(), nullptr);
}

FExpectedLogScope::FExpectedLogScope(FName CategoryName, ELogVerbosity::Type Verbosity, FStringView Pattern, FExpectedLogCount ExpectedCount,
	EAutomationExpectedMessageFlags::MatchType CompareType, EExpectedLogPattern PatternType)
	: Entry(MakePimpl<UE::Testing::Private::FExpectedLogEntry>())
{
	const FLogCategoryBase* Category = CategoryName.IsNone() ? nullptr : FLogSuppressionInterface::Get().FindCategory(CategoryName);
	Entry->Init(CategoryName, Category, Verbosity, Pattern, ExpectedCount, CompareType, PatternType);
	UE::Testing::Private::FLogInterceptor::Get().Add(nullptr, Entry.Get());
}

FExpectedLogScope::FExpectedLogScope(const FLogCategoryBase& Category, ELogVerbosity::Type Verbosity, FStringView Pattern, FExpectedLogCount ExpectedCount,
	EAutomationExpectedMessageFlags::MatchType CompareType, EExpectedLogPattern PatternType)
	: Entry(MakePimpl<UE::Testing::Private::FExpectedLogEntry>())
{
	Entry->Init(Category.GetCategoryName(), &Category, Verbosity, Pattern, ExpectedCount, CompareType, PatternType);
	UE::Testing::Private::FLogInterceptor::Get().Add(nullptr, Entry.Get());
}

FExpectedLogScope::~FExpectedLogScope()
{
	if (Entry)
	{
		UE::Testing::Private::FLogInterceptor::Get().Remove(nullptr, Entry.Get());
	}
}

int32 FExpectedLogScope::GetCount() const
{
	return Entry ? Entry->Count.load(std::memory_order_relaxed) : 0;
}

bool FExpectedLogScope::HasExpectedCount() const
{
	return !Entry || Entry->ExpectedCount.Matches(GetCount());
}

FString FExpectedLogScope::Describe() const
{
	if (!Entry)
	{
		return FString();
	}

	const FString Message = FString::Printf(TEXT("%s log message in %s matching '%s' with %s match type"),
		ToString(Entry->Verbosity),
		Entry->CategoryName.IsNone() ? TEXT("any category") : *Entry->CategoryName.ToString(),
		*Entry->Pattern,
		EAutomationExpectedMessageFlags::ToString(Entry->CompareType));

	if (Entry->ExpectedCount.IsNever())
	{
		return FString::Printf(TEXT("Expected no %s, but it was logged %d time(s)."), *Message, GetCount());
	}
	return FString::Printf(TEXT("Expected %s %s, and it was logged %d time(s)."), *Message, *Entry->ExpectedCount.ToString(), GetCount());
}

FString FExpectedLogCount::ToString() const
{
	switch (Kind)
	{
	case EKind::Exactly:
		return ExactCount == 0 ? FString(TEXT("never")) : FString::Printf(TEXT("%d time(s)"), ExactCount);
	case EKind::AtLeastOnce:
		return TEXT("at least once");
	default:
		return TEXT("any number of times");
	}
}
