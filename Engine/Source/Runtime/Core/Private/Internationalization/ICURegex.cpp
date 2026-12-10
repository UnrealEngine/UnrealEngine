// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Internationalization/ICURegex.h"
#include "AutoRTFM.h"
#include "Misc/ScopeLock.h"

#if UE_ENABLE_ICU
#include "Internationalization/Regex.h"
#include "Internationalization/ICUUtilities.h"

class FRegexPatternImplementation
{
public:
	static uint32_t GetICURegexFlags(ERegexPatternFlags Flags)
	{
		uint32_t OutFlags = 0;
		if (EnumHasAnyFlags(Flags, ERegexPatternFlags::CaseInsensitive))
		{
			OutFlags |= UREGEX_CASE_INSENSITIVE;
		}

		return OutFlags;
	}

	FRegexPatternImplementation(const FString& SourceString, ERegexPatternFlags Flags)
		: ICURegexPattern(FICURegexManager::Get().CreateRegexPattern(SourceString, GetICURegexFlags(Flags)))
	{
	}

	~FRegexPatternImplementation()
	{
		if (FICURegexManager::IsInitialized())
		{
			FICURegexManager::Get().DestroyRegexPattern(ICURegexPattern);
		}
	}

	const TWeakPtr<const icu::RegexPattern>& GetInternalRegexPattern() const
	{
		return ICURegexPattern;
	}

	bool IsValid() const
	{
		return AutoRTFM::Open([this]() { return ICURegexPattern.IsValid(); });
	}

private:
	TWeakPtr<const icu::RegexPattern> ICURegexPattern;
};


/**
 * ICU isn't instrumented by AutoRTFM, so every ICU call runs in the open, on a matcher that only open code touches.
 * Position is where the calls of this object have moved the matcher. It is written in the closed, so an abort rolls it
 * back, but an abort doesn't undo the ICU calls. So when the matcher isn't where Position says it is, the next call first
 * replays the calls since the last reset, which are deterministic.
 */
class FRegexMatcherImplementation
{
public:
	FRegexMatcherImplementation(const FRegexPatternImplementation& Pattern, const FString& InputString)
		: ICURegexMatcher(FICURegexManager::Get().CreateRegexMatcher(Pattern.GetInternalRegexPattern(), InputString))
		, OriginalString(InputString)
	{
	}

	~FRegexMatcherImplementation()
	{
		if (FICURegexManager::IsInitialized())
		{
			FICURegexManager::Get().DestroyRegexMatcher(ICURegexMatcher);
		}
	}

	bool IsValid() const
	{
		return AutoRTFM::Open([this]() { return ICURegexMatcher.IsValid(); });
	}

	const FString& GetInternalString() const
	{
		return OriginalString;
	}

	/**
	 * Runs InFunc(Matcher, Position) in the open and returns its result, or InInvalidResult when there is no matcher.
	 * InFunc updates Position to say how it moves the matcher.
	 */
	template <typename ResultType, typename FuncType>
	ResultType Run(const ResultType& InInvalidResult, FuncType&& InFunc)
	{
		TResult<ResultType> Result = AutoRTFM::Open([this, &InInvalidResult, &InFunc]()
		{
			TResult<ResultType> OpenResult{ InInvalidResult, Position };
			if (TSharedPtr<FICURegexMatcherState> State = ICURegexMatcher.Pin())
			{
				MoveTo(*State, OpenResult.Position);
				OpenResult.Value = InFunc(*State->Matcher, OpenResult.Position);
				State->Position = OpenResult.Position;
			}
			return OpenResult;
		});

		if (!(Position == Result.Position))
		{
			Position = Result.Position;
		}
		return MoveTemp(Result.Value);
	}

private:
	/** A result and the new position, as the open call hands them to the closed */
	template <typename ResultType>
	struct TResult
	{
		ResultType Value;
		FICURegexMatcherPosition Position;

#if UE_AUTORTFM
		static constexpr AutoRTFM::EReturnFromOpenMode AutoRTFMReturnFromOpenMode = AutoRTFM::EReturnFromOpenMode::CopyConstructInClosed;
#endif
	};

	/** Brings the matcher to InPosition by replaying the calls since the last reset */
	static void MoveTo(FICURegexMatcherState& State, const FICURegexMatcherPosition& InPosition)
	{
		if (State.Position == InPosition)
		{
			return;
		}

		icu::RegexMatcher& Matcher = *State.Matcher;
		Matcher.reset();
		if (InPosition.RegionBegin != INDEX_NONE)
		{
			UErrorCode ICUStatus = U_ZERO_ERROR;
			Matcher.region(InPosition.RegionBegin, InPosition.RegionEnd, ICUStatus);
		}
		for (int32 FindIndex = 0; FindIndex < InPosition.FindCount && Matcher.find(); ++FindIndex)
		{
		}
		State.Position = InPosition;
	}

	TWeakPtr<FICURegexMatcherState> ICURegexMatcher;
	FString OriginalString;
	FICURegexMatcherPosition Position;
};


FICURegexManager* FICURegexManager::Singleton = nullptr;

void FICURegexManager::Create()
{
	check(!Singleton);
	Singleton = new FICURegexManager();
}

void FICURegexManager::Destroy()
{
	check(Singleton);
	delete Singleton;
	Singleton = nullptr;
}

bool FICURegexManager::IsInitialized()
{
	return Singleton != nullptr;
}

FICURegexManager& FICURegexManager::Get()
{
	check(Singleton);
	return *Singleton;
}

TWeakPtr<const icu::RegexPattern> FICURegexManager::CreateRegexPattern(const FString& InSourceString, uint32_t InICURegexFlags)
{
	// An abort frees an owner that closed code makes in the transaction without destroying it
	const bool bDestroyOnAbort = AutoRTFM::IsClosed();

	// AutoRTFM::Open hands the weak pointer to the closed as a closed copy, whose reference an abort releases
	return AutoRTFM::Open([this, &InSourceString, InICURegexFlags, bDestroyOnAbort]()
	{
		return CreateRegexPatternInTheOpen(InSourceString, InICURegexFlags, bDestroyOnAbort);
	});
}

TWeakPtr<const icu::RegexPattern> FICURegexManager::CreateRegexPatternInTheOpen(const FString& InSourceString, uint32_t InICURegexFlags, const bool bInDestroyOnAbort)
{
	icu::UnicodeString ICUSourceString;
	ICUUtilities::ConvertString(InSourceString, ICUSourceString);

	UErrorCode ICUStatus = U_ZERO_ERROR;
	TSharedPtr<const icu::RegexPattern> ICURegexPattern = MakeShareable(icu::RegexPattern::compile(ICUSourceString, InICURegexFlags, ICUStatus));

	if (ICURegexPattern.IsValid())
	{
		{
			FScopeLock ScopeLock(&AllocatedRegexPatternsCS);
			AllocatedRegexPatterns.Add(ICURegexPattern);
		}

		if (bInDestroyOnAbort)
		{
			// The handler holds a weak pointer, so it skips a pattern that open code destroys before the abort
			AutoRTFM::OnAbort<AutoRTFM::EOpenBehavior::SameAsClosed>([this, WeakPattern = TWeakPtr<const icu::RegexPattern>(ICURegexPattern)]()
			{
				DestroyRegexPatternInTheOpen(WeakPattern);
			});
		}
	}

	return ICURegexPattern;
}

void FICURegexManager::DestroyRegexPattern(TWeakPtr<const icu::RegexPattern>& InICURegexPattern)
{
	// An abort brings back an owner that closed code destroys in the transaction, so its pattern waits for the commit
	const bool bWaitForCommit = AutoRTFM::IsClosed();
	UE_AUTORTFM_OPEN
	{
		if (bWaitForCommit)
		{
			AutoRTFM::OnCommit<AutoRTFM::EOpenBehavior::SameAsClosed>([this, WeakPattern = InICURegexPattern]()
			{
				DestroyRegexPatternInTheOpen(WeakPattern);
			});
		}
		else
		{
			DestroyRegexPatternInTheOpen(InICURegexPattern);
		}
	};
	InICURegexPattern.Reset();
}

void FICURegexManager::DestroyRegexPatternInTheOpen(const TWeakPtr<const icu::RegexPattern>& InICURegexPattern)
{
	TSharedPtr<const icu::RegexPattern> ICURegexPattern = InICURegexPattern.Pin();
	if (ICURegexPattern.IsValid())
	{
		FScopeLock ScopeLock(&AllocatedRegexPatternsCS);
		AllocatedRegexPatterns.Remove(ICURegexPattern);
	}
}

TWeakPtr<FICURegexMatcherState> FICURegexManager::CreateRegexMatcher(const TWeakPtr<const icu::RegexPattern>& InPattern, const FString& InInputString)
{
	// An abort frees an owner that closed code makes in the transaction without destroying it
	const bool bDestroyOnAbort = AutoRTFM::IsClosed();

	// AutoRTFM::Open hands the weak pointer to the closed as a closed copy, whose reference an abort releases
	return AutoRTFM::Open([this, &InPattern, &InInputString, bDestroyOnAbort]()
	{
		return CreateRegexMatcherInTheOpen(InPattern, InInputString, bDestroyOnAbort);
	});
}

TWeakPtr<FICURegexMatcherState> FICURegexManager::CreateRegexMatcherInTheOpen(const TWeakPtr<const icu::RegexPattern>& InPattern, const FString& InInputString, const bool bInDestroyOnAbort)
{
	TSharedPtr<FICURegexMatcherState> ICURegexMatcher;

	if (TSharedPtr<const icu::RegexPattern> Pattern = InPattern.Pin())
	{
		// The matcher refers to the pattern and to the input, so the state owns both
		TSharedRef<FICURegexMatcherState> State = MakeShared<FICURegexMatcherState>();
		State->Pattern = Pattern;
		ICUUtilities::ConvertString(InInputString, State->Input);

		UErrorCode ICUStatus = U_ZERO_ERROR;
		State->Matcher.Reset(Pattern->matcher(State->Input, ICUStatus));
		if (State->Matcher.IsValid())
		{
			ICURegexMatcher = State;
		}
	}

	if (ICURegexMatcher.IsValid())
	{
		{
			FScopeLock ScopeLock(&AllocatedRegexMatchersCS);
			AllocatedRegexMatchers.Add(ICURegexMatcher);
		}

		if (bInDestroyOnAbort)
		{
			// The handler holds a weak pointer, so it skips a matcher that open code destroys before the abort
			AutoRTFM::OnAbort<AutoRTFM::EOpenBehavior::SameAsClosed>([this, WeakMatcher = TWeakPtr<FICURegexMatcherState>(ICURegexMatcher)]()
			{
				DestroyRegexMatcherInTheOpen(WeakMatcher);
			});
		}
	}

	return ICURegexMatcher;
}

void FICURegexManager::DestroyRegexMatcher(TWeakPtr<FICURegexMatcherState>& InICURegexMatcher)
{
	// An abort brings back an owner that closed code destroys in the transaction, so its matcher waits for the commit
	const bool bWaitForCommit = AutoRTFM::IsClosed();
	UE_AUTORTFM_OPEN
	{
		if (bWaitForCommit)
		{
			AutoRTFM::OnCommit<AutoRTFM::EOpenBehavior::SameAsClosed>([this, WeakMatcher = InICURegexMatcher]()
			{
				DestroyRegexMatcherInTheOpen(WeakMatcher);
			});
		}
		else
		{
			DestroyRegexMatcherInTheOpen(InICURegexMatcher);
		}
	};
	InICURegexMatcher.Reset();
}

void FICURegexManager::DestroyRegexMatcherInTheOpen(const TWeakPtr<FICURegexMatcherState>& InICURegexMatcher)
{
	TSharedPtr<FICURegexMatcherState> ICURegexMatcher = InICURegexMatcher.Pin();
	if (ICURegexMatcher.IsValid())
	{
		FScopeLock ScopeLock(&AllocatedRegexMatchersCS);
		AllocatedRegexMatchers.Remove(ICURegexMatcher);
	}
}


FRegexPattern::FRegexPattern(const FString& SourceString, ERegexPatternFlags Flags /*= ERegexPatternFlags::None*/) 
	: Implementation(MakeShared<FRegexPatternImplementation>(SourceString, Flags))
{
}

bool FRegexPattern::IsValid() const
{
	// ICU returns no pattern when the expression fails to compile.
	return Implementation->IsValid();
}


FRegexMatcher::FRegexMatcher(const FRegexPattern& SourcePattern, const FString& InputString)
	: Pattern(SourcePattern)
	, Implementation(MakeShared<FRegexMatcherImplementation>(Pattern.Implementation.Get(), InputString))
{
}

FRegexMatcher::FRegexMatcher(FRegexPattern&& SourcePattern, const FString& InputString)
	: Pattern(MoveTemp(SourcePattern))
	, Implementation(MakeShared<FRegexMatcherImplementation>(Pattern.Implementation.Get(), InputString))
{
}

bool FRegexMatcher::IsValid() const
{
	return Implementation->IsValid();
}

bool FRegexMatcher::FindNext()
{
	return Implementation->Run(false, [](icu::RegexMatcher& ICURegexMatcher, FICURegexMatcherPosition& Position)
	{
		if (Position.FindCount != MAX_int32)
		{
			++Position.FindCount;
		}
		return ICURegexMatcher.find() != 0;
	});
}

FString FRegexMatcher::ReplaceFirst(FStringView Replacement)
{
	return Implementation->Run(FString(Replacement), [Replacement](icu::RegexMatcher& ICURegexMatcher, FICURegexMatcherPosition& Position)
	{
		// ICU resets the matcher and finds the first match
		Position = FICURegexMatcherPosition{ 1 };

		UErrorCode ICUStatus = U_ZERO_ERROR;
		icu::UnicodeString ReplacementString = ICUUtilities::ConvertString(Replacement);
		icu::UnicodeString Result = ICURegexMatcher.replaceFirst(ReplacementString, ICUStatus);
		return ICUUtilities::ConvertString(Result);
	});
}

FString FRegexMatcher::ReplaceAll(FStringView Replacement)
{
	return Implementation->Run(FString(Replacement), [Replacement](icu::RegexMatcher& ICURegexMatcher, FICURegexMatcherPosition& Position)
	{
		// This is the loop of ICU's replaceAll, which doesn't say where it stops. A replacement that fails (a reference to a
		// missing capture group, say) stops at the match it failed on, so Position counts the finds up to there, and only a
		// find that fails leaves the matcher exhausted.
		UErrorCode ICUStatus = U_ZERO_ERROR;
		const icu::UnicodeString ReplacementString = ICUUtilities::ConvertString(Replacement);
		icu::UnicodeString Result;
		int32 FindCount = 0;
		ICURegexMatcher.reset();
		while (ICURegexMatcher.find())
		{
			++FindCount;
			ICURegexMatcher.appendReplacement(Result, ReplacementString, ICUStatus);
			if (U_FAILURE(ICUStatus))
			{
				break;
			}
		}
		Position = FICURegexMatcherPosition{ U_FAILURE(ICUStatus) ? FindCount : MAX_int32 };

		// Like ICU's replaceAll, a failed replacement returns the text up to the failure without the rest of the input
		if (U_SUCCESS(ICUStatus))
		{
			ICURegexMatcher.appendTail(Result);
		}
		return ICUUtilities::ConvertString(Result);
	});
}

int32 FRegexMatcher::GetMatchBeginning()
{
	return Implementation->Run(int32(INDEX_NONE), [](icu::RegexMatcher& ICURegexMatcher, FICURegexMatcherPosition&)
	{
		UErrorCode ICUStatus = U_ZERO_ERROR;
		return static_cast<int32>(ICURegexMatcher.start(ICUStatus));
	});
}

int32 FRegexMatcher::GetMatchEnding()
{
	return Implementation->Run(int32(INDEX_NONE), [](icu::RegexMatcher& ICURegexMatcher, FICURegexMatcherPosition&)
	{
		UErrorCode ICUStatus = U_ZERO_ERROR;
		return static_cast<int32>(ICURegexMatcher.end(ICUStatus));
	});
}

int32 FRegexMatcher::GetCaptureGroupBeginning(const int32 Index)
{
	return Implementation->Run(int32(INDEX_NONE), [Index](icu::RegexMatcher& ICURegexMatcher, FICURegexMatcherPosition&)
	{
		UErrorCode ICUStatus = U_ZERO_ERROR;
		return static_cast<int32>(ICURegexMatcher.start(Index, ICUStatus));
	});
}

int32 FRegexMatcher::GetCaptureGroupEnding(const int32 Index)
{
	return Implementation->Run(int32(INDEX_NONE), [Index](icu::RegexMatcher& ICURegexMatcher, FICURegexMatcherPosition&)
	{
		UErrorCode ICUStatus = U_ZERO_ERROR;
		return static_cast<int32>(ICURegexMatcher.end(Index, ICUStatus));
	});
}

FString FRegexMatcher::GetCaptureGroup(const int32 Index)
{
	int32 CaptureGroupBeginning = GetCaptureGroupBeginning(Index);
	int32 CaptureGroupEnding = GetCaptureGroupEnding(Index);

	CaptureGroupBeginning = FMath::Max(0, CaptureGroupBeginning);
	CaptureGroupEnding = FMath::Max(CaptureGroupBeginning, CaptureGroupEnding);

	return Implementation->GetInternalString().Mid(CaptureGroupBeginning, CaptureGroupEnding - CaptureGroupBeginning);
}

int32 FRegexMatcher::GetBeginLimit()
{
	return Implementation->Run(int32(INDEX_NONE), [](icu::RegexMatcher& ICURegexMatcher, FICURegexMatcherPosition&)
	{
		return static_cast<int32>(ICURegexMatcher.regionStart());
	});
}

int32 FRegexMatcher::GetEndLimit()
{
	return Implementation->Run(int32(INDEX_NONE), [](icu::RegexMatcher& ICURegexMatcher, FICURegexMatcherPosition&)
	{
		return static_cast<int32>(ICURegexMatcher.regionEnd());
	});
}

void FRegexMatcher::SetLimits(const int32 BeginIndex, const int32 EndIndex)
{
	Implementation->Run(false, [BeginIndex, EndIndex](icu::RegexMatcher& ICURegexMatcher, FICURegexMatcherPosition& Position)
	{
		// ICU resets the matcher when it sets the region. The region is read back, so that a replay sets the same one.
		UErrorCode ICUStatus = U_ZERO_ERROR;
		ICURegexMatcher.region(BeginIndex, EndIndex, ICUStatus);
		Position = FICURegexMatcherPosition{ 0, static_cast<int32>(ICURegexMatcher.regionStart()), static_cast<int32>(ICURegexMatcher.regionEnd()) };
		return true;
	});
}

#endif
