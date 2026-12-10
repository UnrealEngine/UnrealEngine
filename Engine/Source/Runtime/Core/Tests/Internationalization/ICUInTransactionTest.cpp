// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"
#include "AutoRTFM.h"
#include "CoreGlobals.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformMemory.h"
#include "HAL/UnrealMemory.h"
#include "Internationalization/BreakIterator.h"
#include "Internationalization/IBreakIterator.h"
#include "Internationalization/Regex.h"
#include "Internationalization/Text.h"
#include "Internationalization/TextChar.h"

#if WITH_TESTS && UE_ENABLE_ICU

#include "Tests/TestHarnessAdapter.h"

namespace UE::Core::Tests::Private::ICUInTransaction
{
	static const FString LatinText = TEXT("The quick brown fox, jumps over the lazy dog.");
	static const FString OtherText = TEXT("Another sentence with different words in it");
	/** Hebrew with a number and Latin, so the bidi pass splits the text into runs of both directions */
	static const FString MixedText = TEXT("Hello שלום 123 עולם world");

	/**
	 * Runs InBody in a transaction that commits or aborts as asked, and returns whether it ended that way.
	 * The body runs closed, so it is instrumented like the body of a transaction.
	 */
	template <typename BodyType>
	bool RunInTransaction(const bool bAbort, AUTORTFM_IMPLICIT_ENABLE const BodyType& InBody)
	{
		const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&InBody, bAbort]()
		{
			InBody();
			if (bAbort)
			{
				AutoRTFM::AbortTransaction();
			}
		});
		return Result == (bAbort ? AutoRTFM::ETransactionResult::AbortedByRequest : AutoRTFM::ETransactionResult::Committed);
	}

	/** Copies a result out of a transaction in the open, so that an abort doesn't roll it back */
	template <typename ValueType>
	void KeepThroughAbort(ValueType& OutValue, const ValueType& InValue)
	{
		UE_AUTORTFM_OPEN
		{
			OutValue = InValue;
		};
	}

	/** Every boundary after the start, in order */
	TArray<int32> CollectBoundaries(IBreakIterator& Iterator, const FString& Text)
	{
		TArray<int32> Boundaries;
		Iterator.SetString(FString(Text));
		for (int32 Position = Iterator.MoveToNext(); Position != INDEX_NONE; Position = Iterator.MoveToNext())
		{
			Boundaries.Add(Position);
		}
		return Boundaries;
	}

	/** Every boundary after the start of the text that the iterator has now, in order */
	TArray<int32> CollectBoundariesFromTheStart(IBreakIterator& Iterator)
	{
		TArray<int32> Boundaries;
		Iterator.ResetToBeginning();
		for (int32 Position = Iterator.MoveToNext(); Position != INDEX_NONE; Position = Iterator.MoveToNext())
		{
			Boundaries.Add(Position);
		}
		return Boundaries;
	}

	/** Whether the runtime runs transactions; logs the skip when it doesn't */
	bool CanRunTransactions()
	{
#if UE_AUTORTFM
		const bool bRuntimeEnabled = AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled();
#else
		// Without AutoRTFM compiled in, nothing runs in a transaction
		const bool bRuntimeEnabled = false;
#endif
		if (!bRuntimeEnabled)
		{
			// The low-level test harness has no AddInfo, so the skip is logged
			UE_LOGF(LogTemp, Display, "Skipped: the AutoRTFM runtime is disabled, so nothing runs inside a transaction.");
		}
		return bRuntimeEnabled;
	}

	using FCreateIterator = TSharedRef<IBreakIterator>(*)();

	struct FIteratorKind
	{
		const TCHAR* Name;
		FCreateIterator Create;
	};

	TArray<FIteratorKind> GetIteratorKinds()
	{
		return {
			{ TEXT("Character"), &FBreakIterator::CreateCharacterBoundaryIterator },
			{ TEXT("Word"), &FBreakIterator::CreateWordBreakIterator },
			{ TEXT("Line"), &FBreakIterator::CreateLineBreakIterator },
		};
	}

	/** The direction and the runs of the text, as a string, so that results compare in one check */
	FString DescribeDirection(const TextBiDi::ETextDirection Direction, const TArray<TextBiDi::FTextDirectionInfo>& Runs)
	{
		FString Description = FString::Printf(TEXT("%d:"), static_cast<int32>(Direction));
		for (const TextBiDi::FTextDirectionInfo& Run : Runs)
		{
			Description += FString::Printf(TEXT(" [%d,%d,%d]"), Run.StartIndex, Run.Length, static_cast<int32>(Run.TextDirection));
		}
		return Description;
	}

	FString ComputeDirection(TextBiDi::ITextBiDi& BiDi, const FString& Text)
	{
		TArray<TextBiDi::FTextDirectionInfo> Runs;
		const TextBiDi::ETextDirection Direction = BiDi.ComputeTextDirection(Text, TextBiDi::ETextDirection::LeftToRight, Runs);
		return DescribeDirection(Direction, Runs);
	}

	FString ComputeDirection(const FString& Text)
	{
		TArray<TextBiDi::FTextDirectionInfo> Runs;
		const TextBiDi::ETextDirection Direction = TextBiDi::ComputeTextDirection(Text, TextBiDi::ETextDirection::LeftToRight, Runs);
		return DescribeDirection(Direction, Runs) + FString::Printf(TEXT(" base %d"), static_cast<int32>(TextBiDi::ComputeBaseDirection(Text)));
	}

	/** The classification and case mapping of a few characters, Latin and not, as a string */
	FString ClassifyCharacters()
	{
		FString Description;
		for (const UTF32CHAR Codepoint : { UTF32CHAR('a'), UTF32CHAR('7'), UTF32CHAR(0x00C9), UTF32CHAR(0x05E9), UTF32CHAR(0x3000), UTF32CHAR(0x0660) })
		{
			Description += FString::Printf(TEXT("%d%d%d%d%d%d%d%d%d%d%d %u %u|"),
				FTextChar::IsAlpha(Codepoint), FTextChar::IsGraph(Codepoint), FTextChar::IsPrint(Codepoint), FTextChar::IsPunct(Codepoint),
				FTextChar::IsAlnum(Codepoint), FTextChar::IsDigit(Codepoint), FTextChar::IsHexDigit(Codepoint), FTextChar::IsControl(Codepoint),
				FTextChar::IsWhitespace(Codepoint), FTextChar::IsUpper(Codepoint), FTextChar::IsLower(Codepoint),
				FTextChar::ToLower(Codepoint), FTextChar::ToUpper(Codepoint));
		}
		return Description;
	}

	/** Every match of the pattern, with its capture group, as a string */
	FString CollectMatches(FRegexMatcher& Matcher)
	{
		FString Description;
		while (Matcher.FindNext())
		{
			Description += FString::Printf(TEXT("[%d,%d,%s]"), Matcher.GetMatchBeginning(), Matcher.GetMatchEnding(), *Matcher.GetCaptureGroup(1));
		}
		return Description;
	}

	static const TCHAR* WordPattern = TEXT("(\\w+)o(\\w*)");
}

TEST_CASE_NAMED(FICUInTransactionTest, "System::Core::Internationalization::ICUInTransaction", "[.][EditorContext][ClientContext][EngineFilter]")
{
	using namespace UE::Core::Tests::Private::ICUInTransaction;

	if (!CanRunTransactions())
	{
		return;
	}

	for (const bool bAbort : { false, true })
	{
		const TCHAR* const Ending = bAbort ? TEXT("aborts") : TEXT("commits");

		for (const FIteratorKind& Kind : GetIteratorKinds())
		{
			const TArray<int32> Expected = CollectBoundaries(*Kind.Create(), LatinText);
			const TArray<int32> ExpectedOther = CollectBoundaries(*Kind.Create(), OtherText);
			CHECK_MESSAGE(FString::Printf(TEXT("%s: the text has boundaries"), Kind.Name), Expected.Num() > 1);
			CHECK_MESSAGE(FString::Printf(TEXT("%s: the other text has boundaries"), Kind.Name), ExpectedOther.Num() > 1);
			if (Expected.Num() <= 1 || ExpectedOther.Num() <= 1)
			{
				continue;
			}

			// Made, used and destroyed inside the transaction
			{
				TArray<int32> Boundaries;
				const bool bEnded = RunInTransaction(bAbort, [&Kind, &Boundaries]()
				{
					const TSharedRef<IBreakIterator> Iterator = Kind.Create();
					KeepThroughAbort(Boundaries, CollectBoundaries(*Iterator, LatinText));
				});
				CHECK_MESSAGE(FString::Printf(TEXT("%s, made in the transaction: the transaction %s"), Kind.Name, Ending), bEnded);
				CHECK_MESSAGE(FString::Printf(TEXT("%s, made in the transaction: the boundaries match"), Kind.Name), Boundaries == Expected);
			}

			// Made inside the transaction and kept after it
			{
				TSharedPtr<IBreakIterator> Kept;
				const bool bEnded = RunInTransaction(bAbort, [&Kind, &Kept]()
				{
					Kept = Kind.Create();
					Kept->SetString(FString(OtherText));
				});
				CHECK_MESSAGE(FString::Printf(TEXT("%s, kept: the transaction %s"), Kind.Name, Ending), bEnded);
				CHECK_MESSAGE(FString::Printf(TEXT("%s, kept: only a commit hands the iterator out"), Kind.Name), Kept.IsValid() == !bAbort);
				if (Kept.IsValid())
				{
					CHECK_MESSAGE(FString::Printf(TEXT("%s, kept: the iterator works after the commit"), Kind.Name), CollectBoundaries(*Kept, LatinText) == Expected);
				}
			}

			// Made outside, iterated and destroyed inside the transaction
			{
				TSharedPtr<IBreakIterator> Iterator = Kind.Create();
				TArray<int32> Boundaries;
				const bool bEnded = RunInTransaction(bAbort, [&Iterator, &Boundaries]()
				{
					KeepThroughAbort(Boundaries, CollectBoundaries(*Iterator, LatinText));
					Iterator.Reset();
				});
				CHECK_MESSAGE(FString::Printf(TEXT("%s, destroyed in the transaction: the transaction %s"), Kind.Name, Ending), bEnded);
				CHECK_MESSAGE(FString::Printf(TEXT("%s, destroyed in the transaction: the boundaries match"), Kind.Name), Boundaries == Expected);
				CHECK_MESSAGE(FString::Printf(TEXT("%s, destroyed in the transaction: only an abort brings the iterator back"), Kind.Name), Iterator.IsValid() == bAbort);
				if (Iterator.IsValid())
				{
					CHECK_MESSAGE(FString::Printf(TEXT("%s: the iterator works after the abort"), Kind.Name), CollectBoundaries(*Iterator, LatinText) == Expected);
				}
			}

			// An iterator that survives the transaction carries on from its state before an abort, or after a commit
			{
				const TSharedRef<IBreakIterator> Iterator = Kind.Create();
				Iterator->SetString(FString(LatinText));
				const int32 First = Iterator->MoveToNext();
				int32 InTransaction = INDEX_NONE;
				const bool bEnded = RunInTransaction(bAbort, [&Iterator, &InTransaction]()
				{
					// Both a new owned string and a view of a string that the transaction frees
					Iterator->SetString(FString(OtherText));
					Iterator->MoveToNext();
					const FString Local = OtherText;
					Iterator->SetStringRef(Local);
					KeepThroughAbort(InTransaction, Iterator->MoveToNext());
				});
				CHECK_MESSAGE(FString::Printf(TEXT("%s, surviving: the transaction %s"), Kind.Name, Ending), bEnded);
				CHECK_MESSAGE(FString::Printf(TEXT("%s, surviving: the iterator moves on the new text in the transaction"), Kind.Name), InTransaction == ExpectedOther[0]);
				if (bAbort)
				{
					CHECK_MESSAGE(FString::Printf(TEXT("%s, surviving: the abort restores the position"), Kind.Name), Iterator->GetCurrentPosition() == First);
					TArray<int32> Rest;
					for (int32 Position = Iterator->MoveToNext(); Position != INDEX_NONE; Position = Iterator->MoveToNext())
					{
						Rest.Add(Position);
					}
					CHECK_MESSAGE(FString::Printf(TEXT("%s, surviving: the abort restores the text, and iteration carries on"), Kind.Name), Rest == TArray<int32>(Expected.GetData() + 1, Expected.Num() - 1));
				}
				else
				{
					CHECK_MESSAGE(FString::Printf(TEXT("%s, surviving: the commit keeps the position"), Kind.Name), Iterator->GetCurrentPosition() == ExpectedOther[0]);
					CHECK_MESSAGE(FString::Printf(TEXT("%s, surviving: the commit keeps the text, which the iterator owns"), Kind.Name), Iterator->MoveToNext() == ExpectedOther[1]);
				}
			}
		}

		// Bidi, through a bidi object and through the free functions
		{
			const TUniquePtr<TextBiDi::ITextBiDi> OutsideBiDi = TextBiDi::CreateTextBiDi();
			const FString Expected = ComputeDirection(*OutsideBiDi, MixedText);
			const FString ExpectedFree = ComputeDirection(MixedText);
			CHECK_MESSAGE(TEXT("Bidi: the text has runs of both directions"), Expected.Contains(TEXT(",1]")) && Expected.Contains(TEXT(",0]")));

			FString Made, Used, Free;
			TUniquePtr<TextBiDi::ITextBiDi> Destroyed = TextBiDi::CreateTextBiDi();
			TUniquePtr<TextBiDi::ITextBiDi> Kept;
			const bool bEnded = RunInTransaction(bAbort, [&Made, &Used, &Free, &OutsideBiDi, &Destroyed, &Kept]()
			{
				const TUniquePtr<TextBiDi::ITextBiDi> BiDi = TextBiDi::CreateTextBiDi();
				KeepThroughAbort(Made, ComputeDirection(*BiDi, MixedText));
				KeepThroughAbort(Used, ComputeDirection(*OutsideBiDi, MixedText));
				KeepThroughAbort(Free, ComputeDirection(MixedText));
				Destroyed.Reset();
				Kept = TextBiDi::CreateTextBiDi();
			});
			CHECK_MESSAGE(FString::Printf(TEXT("Bidi: the transaction %s"), Ending), bEnded);
			CHECK_MESSAGE(TEXT("Bidi: a bidi object made in the transaction gives the same runs"), Made == Expected);
			CHECK_MESSAGE(TEXT("Bidi: a bidi object made outside gives the same runs"), Used == Expected);
			CHECK_MESSAGE(TEXT("Bidi: the free functions give the same result"), Free == ExpectedFree);
			CHECK_MESSAGE(TEXT("Bidi: only an abort brings back the object destroyed in the transaction"), Destroyed.IsValid() == bAbort);
			CHECK_MESSAGE(TEXT("Bidi: only a commit hands out the object made in the transaction"), Kept.IsValid() == !bAbort);
			for (const TUniquePtr<TextBiDi::ITextBiDi>* Survivor : { &Destroyed, &Kept })
			{
				if (Survivor->IsValid())
				{
					CHECK_MESSAGE(TEXT("Bidi: an object that survives the transaction works"), ComputeDirection(**Survivor, MixedText) == Expected);
				}
			}
			CHECK_MESSAGE(TEXT("Bidi: the object made outside works afterwards"), ComputeDirection(*OutsideBiDi, MixedText) == Expected);
		}

		// FTextChar
		{
			const FString Expected = ClassifyCharacters();
			FString Classified;
			const bool bEnded = RunInTransaction(bAbort, [&Classified]()
			{
				KeepThroughAbort(Classified, ClassifyCharacters());
			});
			CHECK_MESSAGE(FString::Printf(TEXT("FTextChar: the transaction %s"), Ending), bEnded);
			CHECK_MESSAGE(TEXT("FTextChar: the same classification in the transaction"), Classified == Expected);
		}

		// Regex
		{
			const FRegexPattern OutsidePattern(WordPattern);
			FRegexMatcher OutsideMatcher(OutsidePattern, LatinText);
			const FString Expected = CollectMatches(OutsideMatcher);
			FRegexMatcher LimitedMatcher(OutsidePattern, LatinText);
			LimitedMatcher.SetLimits(4, 20);
			const FString ExpectedLimited = CollectMatches(LimitedMatcher);
			const FString ExpectedReplaced = FRegexMatcher(OutsidePattern, LatinText).ReplaceAll(TEXT("<$1>"));
			CHECK_MESSAGE(TEXT("Regex: the text has several matches"), Expected.Len() > 0 && ExpectedLimited.Len() > 0 && ExpectedLimited != Expected);

			FString Made, Limited, Replaced;
			bool bValid = false;
			TOptional<FRegexMatcher> Kept;
			TOptional<FRegexMatcher> Destroyed;
			Destroyed.Emplace(OutsidePattern, LatinText);

			// A matcher that survives the transaction, and has found its first match before it
			FRegexMatcher Surviving(OutsidePattern, LatinText);
			Surviving.FindNext();
			const int32 FirstBeginning = Surviving.GetMatchBeginning();

			const bool bEnded = RunInTransaction(bAbort, [&]()
			{
				const FRegexPattern Pattern(WordPattern);
				FRegexMatcher Matcher(Pattern, LatinText);
				KeepThroughAbort(bValid, Pattern.IsValid() && Matcher.IsValid());
				KeepThroughAbort(Made, CollectMatches(Matcher));

				FRegexMatcher InnerLimited(OutsidePattern, LatinText);
				InnerLimited.SetLimits(4, 20);
				KeepThroughAbort(Limited, CollectMatches(InnerLimited));
				KeepThroughAbort(Replaced, FRegexMatcher(Pattern, LatinText).ReplaceAll(TEXT("<$1>")));

				Surviving.FindNext();
				Surviving.FindNext();
				Destroyed.Reset();
				Kept.Emplace(Pattern, OtherText);
			});
			CHECK_MESSAGE(FString::Printf(TEXT("Regex: the transaction %s"), Ending), bEnded);
			CHECK_MESSAGE(TEXT("Regex: the pattern and matcher made in the transaction are valid"), bValid);
			CHECK_MESSAGE(TEXT("Regex: the same matches in the transaction"), Made == Expected);
			CHECK_MESSAGE(TEXT("Regex: the same matches within limits in the transaction"), Limited == ExpectedLimited);
			CHECK_MESSAGE(TEXT("Regex: the same replacement in the transaction"), Replaced == ExpectedReplaced);
			CHECK_MESSAGE(TEXT("Regex: only an abort brings back the matcher destroyed in the transaction"), Destroyed.IsSet() == bAbort);
			CHECK_MESSAGE(TEXT("Regex: only a commit hands out the matcher made in the transaction"), Kept.IsSet() == !bAbort);
			if (Destroyed.IsSet())
			{
				CHECK_MESSAGE(TEXT("Regex: the matcher brought back works"), CollectMatches(*Destroyed) == Expected);
			}
			if (Kept.IsSet())
			{
				FRegexMatcher Fresh(OutsidePattern, OtherText);
				CHECK_MESSAGE(TEXT("Regex: the matcher handed out works"), CollectMatches(*Kept) == CollectMatches(Fresh));
			}

			// The surviving matcher carries on from its first match after an abort, and from its third after a commit
			FRegexMatcher Reference(OutsidePattern, LatinText);
			const int32 MatchesBefore = bAbort ? 1 : 3;
			for (int32 Index = 0; Index < MatchesBefore; ++Index)
			{
				Reference.FindNext();
			}
			CHECK_MESSAGE(TEXT("Regex: the surviving matcher is at the right match"), Surviving.GetMatchBeginning() == Reference.GetMatchBeginning());
			if (bAbort)
			{
				CHECK_MESSAGE(TEXT("Regex: the abort puts the surviving matcher back at its first match"), Surviving.GetMatchBeginning() == FirstBeginning);
			}
			CHECK_MESSAGE(TEXT("Regex: the surviving matcher finds the rest of the matches"), CollectMatches(Surviving) == CollectMatches(Reference));
		}

		// A replacement that fails part-way leaves the matcher at the match where it stopped, which an abort must restore
		{
			const FRegexPattern GroupPattern(TEXT("(a)"));
			const FString GroupText = TEXT("a a");
			FRegexMatcher Failing(GroupPattern, GroupText);
			// The pattern has no second capture group, so ICU stops at the first match
			Failing.ReplaceAll(TEXT("$2"));
			FRegexMatcher Reference(GroupPattern, GroupText);
			Reference.FindNext();
			const int32 FirstBeginning = Reference.GetMatchBeginning();
			Reference.FindNext();
			const int32 SecondBeginning = Reference.GetMatchBeginning();
			CHECK_MESSAGE(TEXT("Failed replacement: the text has two matches"), FirstBeginning != SecondBeginning);
			CHECK_MESSAGE(TEXT("Failed replacement: the matcher stops at the first match"), Failing.GetMatchBeginning() == FirstBeginning);

			int32 InTransaction = INDEX_NONE;
			const bool bEnded = RunInTransaction(bAbort, [&Failing, &InTransaction]()
			{
				Failing.FindNext();
				KeepThroughAbort(InTransaction, Failing.GetMatchBeginning());
			});
			CHECK_MESSAGE(FString::Printf(TEXT("Failed replacement: the transaction %s"), Ending), bEnded);
			CHECK_MESSAGE(TEXT("Failed replacement: the matcher finds the second match in the transaction"), InTransaction == SecondBeginning);
			if (bAbort)
			{
				CHECK_MESSAGE(TEXT("Failed replacement: the abort puts the matcher back at the first match"), Failing.GetMatchBeginning() == FirstBeginning);
				CHECK_MESSAGE(TEXT("Failed replacement: the matcher finds the second match again"), Failing.FindNext() && Failing.GetMatchBeginning() == SecondBeginning);
			}
			else
			{
				CHECK_MESSAGE(TEXT("Failed replacement: the matcher stays at the second match"), Failing.GetMatchBeginning() == SecondBeginning);
			}
			CHECK_MESSAGE(TEXT("Failed replacement: the matcher has no third match"), !Failing.FindNext());
		}
	}
}

TEST_CASE_NAMED(FICUInTransactionBorrowedTextTest, "System::Core::Internationalization::ICUTransactionBorrowedText", "[.][EditorContext][ClientContext][EngineFilter]")
{
	using namespace UE::Core::Tests::Private::ICUInTransaction;

	if (!CanRunTransactions())
	{
		return;
	}

	// The text that an iterator borrows through SetStringRef can be gone by the time the iterator gets new text in a
	// transaction. A page that can't be read stands for that memory, so any read of it faults.
	const SIZE_T PageSize = FPlatformMemory::GetConstants().BinnedPageSize;
	TCHAR* const Page = static_cast<TCHAR*>(FPlatformMemory::BinnedAllocFromOS(PageSize));
	FMemory::Memcpy(Page, *LatinText, LatinText.Len() * sizeof(TCHAR));
	const FStringView View(Page, LatinText.Len());

	for (const bool bAbort : { false, true })
	{
		const TCHAR* const Ending = bAbort ? TEXT("aborts") : TEXT("commits");

		for (const FIteratorKind& Kind : GetIteratorKinds())
		{
			const TArray<int32> Expected = CollectBoundaries(*Kind.Create(), LatinText);
			const TArray<int32> ExpectedOther = CollectBoundaries(*Kind.Create(), OtherText);
			if (!(Expected.Num() > 1 && ExpectedOther.Num() > 1))
			{
				CHECK_MESSAGE(FString::Printf(TEXT("%s, borrowed: both texts have boundaries"), Kind.Name), false);
				continue;
			}

			const TSharedRef<IBreakIterator> Iterator = Kind.Create();
			Iterator->SetStringRef(View);
			const int32 First = Iterator->MoveToNext();

			FPlatformMemory::PageProtect(Page, PageSize, /*bCanRead*/false, /*bCanWrite*/false);
			int32 InTransaction = INDEX_NONE;
			const bool bEnded = RunInTransaction(bAbort, [&Iterator, &InTransaction]()
			{
				Iterator->SetString(FString(OtherText));
				KeepThroughAbort(InTransaction, Iterator->MoveToNext());
			});
			FPlatformMemory::PageProtect(Page, PageSize, /*bCanRead*/true, /*bCanWrite*/true);

			CHECK_MESSAGE(FString::Printf(TEXT("%s, borrowed: the transaction %s without reading the old text"), Kind.Name, Ending), bEnded);
			CHECK_MESSAGE(FString::Printf(TEXT("%s, borrowed: the iterator moves on the new text in the transaction"), Kind.Name), InTransaction == ExpectedOther[0]);
			if (bAbort)
			{
				CHECK_MESSAGE(FString::Printf(TEXT("%s, borrowed: the abort restores the position"), Kind.Name), First == Expected[0] && Iterator->GetCurrentPosition() == First);
				CHECK_MESSAGE(FString::Printf(TEXT("%s, borrowed: the abort gives back the borrowed text"), Kind.Name), Iterator->MoveToNext() == Expected[1]);
			}
			else
			{
				CHECK_MESSAGE(FString::Printf(TEXT("%s, borrowed: the commit keeps the position"), Kind.Name), Iterator->GetCurrentPosition() == ExpectedOther[0]);
				CHECK_MESSAGE(FString::Printf(TEXT("%s, borrowed: the commit keeps the new text"), Kind.Name), Iterator->MoveToNext() == ExpectedOther[1]);
			}
			Iterator->ClearString();
		}
	}

	FPlatformMemory::BinnedFreeToOS(Page, PageSize);
}

TEST_CASE_NAMED(FICUInTransactionBorrowedTextEditedTest, "System::Core::Internationalization::ICUTransactionEditedBorrowedText", "[.][EditorContext][ClientContext][EngineFilter]")
{
	using namespace UE::Core::Tests::Private::ICUInTransaction;

	if (!CanRunTransactions())
	{
		return;
	}

	// The transaction edits the borrowed string in place before it gives the iterator new text. The abort restores the
	// string, and the iterator must see the restored string, not the edit.
	for (const FIteratorKind& Kind : GetIteratorKinds())
	{
		const TArray<int32> Expected = CollectBoundaries(*Kind.Create(), LatinText);

		FString Borrowed = LatinText;
		const TSharedRef<IBreakIterator> Iterator = Kind.Create();
		Iterator->SetStringRef(Borrowed);
		const bool bEnded = RunInTransaction(/*bAbort*/true, [&Iterator, &Borrowed]()
		{
			// Joins "The" and "quick", which moves the word and line boundaries
			Borrowed[3] = TEXT('x');
			Iterator->SetString(FString(OtherText));
		});
		CHECK_MESSAGE(FString::Printf(TEXT("%s, edited: the transaction aborts"), Kind.Name), bEnded);
		CHECK_MESSAGE(FString::Printf(TEXT("%s, edited: the abort restores the string"), Kind.Name), Borrowed == LatinText);
		CHECK_MESSAGE(FString::Printf(TEXT("%s, edited: the iterator has the restored text"), Kind.Name), CollectBoundariesFromTheStart(*Iterator) == Expected);
		Iterator->ClearString();
	}
}

TEST_CASE_NAMED(FICUInTransactionOpenCallsTest, "System::Core::Internationalization::ICUTransactionOpenCalls", "[.][EditorContext][ClientContext][EngineFilter]")
{
	using namespace UE::Core::Tests::Private::ICUInTransaction;

	if (!CanRunTransactions())
	{
		return;
	}

	// Open code inside a transaction gives the iterator new text and moves it. An abort doesn't undo open code, so the
	// text and the position stay together.
	for (const bool bAbort : { false, true })
	{
		const TCHAR* const Ending = bAbort ? TEXT("aborts") : TEXT("commits");

		for (const FIteratorKind& Kind : GetIteratorKinds())
		{
			const TArray<int32> ExpectedOther = CollectBoundaries(*Kind.Create(), OtherText);
			if (ExpectedOther.Num() <= 1)
			{
				CHECK_MESSAGE(FString::Printf(TEXT("%s, open: the other text has boundaries"), Kind.Name), false);
				continue;
			}

			const TSharedRef<IBreakIterator> Iterator = Kind.Create();
			Iterator->SetString(FString(LatinText));
			Iterator->MoveToNext();
			const bool bEnded = RunInTransaction(bAbort, [&Iterator]()
			{
				UE_AUTORTFM_OPEN
				{
					Iterator->SetString(FString(OtherText));
					Iterator->MoveToNext();
				};
			});
			CHECK_MESSAGE(FString::Printf(TEXT("%s, open: the transaction %s"), Kind.Name, Ending), bEnded);
			CHECK_MESSAGE(FString::Printf(TEXT("%s, open: the position from the open code stays"), Kind.Name), Iterator->GetCurrentPosition() == ExpectedOther[0]);
			CHECK_MESSAGE(FString::Printf(TEXT("%s, open: the text from the open code stays"), Kind.Name), Iterator->MoveToNext() == ExpectedOther[1]);
		}
	}
}

TEST_CASE_NAMED(FICUInTransactionExhaustedTest, "System::Core::Internationalization::ICUTransactionExhaustedIterator", "[.][EditorContext][ClientContext][EngineFilter]")
{
	using namespace UE::Core::Tests::Private::ICUInTransaction;

	if (!CanRunTransactions())
	{
		return;
	}

	// An abort after the iterator ran off the end leaves it as exhausted as it was. The line iterator keeps its own position
	// and doesn't restore ICU's, so this covers the others.
	for (const FIteratorKind& Kind : GetIteratorKinds())
	{
		if (FCString::Strcmp(Kind.Name, TEXT("Line")) == 0)
		{
			continue;
		}

		const TSharedRef<IBreakIterator> Reference = Kind.Create();
		Reference->SetString(FString(LatinText));
		while (Reference->MoveToNext() != INDEX_NONE)
		{
		}
		const int32 ReferenceEnd = Reference->GetCurrentPosition();
		const int32 ReferenceNext = Reference->MoveToNext();
		const int32 ReferencePrevious = Reference->MoveToPrevious();

		const TSharedRef<IBreakIterator> Iterator = Kind.Create();
		Iterator->SetString(FString(LatinText));
		while (Iterator->MoveToNext() != INDEX_NONE)
		{
		}
		const bool bEnded = RunInTransaction(/*bAbort*/true, [&Iterator]()
		{
			Iterator->MoveToCandidateBefore(4);
			Iterator->MoveToPrevious();
		});
		CHECK_MESSAGE(FString::Printf(TEXT("%s, exhausted: the transaction aborts"), Kind.Name), bEnded);
		CHECK_MESSAGE(FString::Printf(TEXT("%s, exhausted: the position is the end of the text"), Kind.Name), ReferenceEnd == LatinText.Len() && Iterator->GetCurrentPosition() == ReferenceEnd);
		CHECK_MESSAGE(FString::Printf(TEXT("%s, exhausted: there is still no next boundary"), Kind.Name), ReferenceNext == INDEX_NONE && Iterator->MoveToNext() == ReferenceNext);
		CHECK_MESSAGE(FString::Printf(TEXT("%s, exhausted: the previous boundary is the same"), Kind.Name), Iterator->MoveToPrevious() == ReferencePrevious);
	}
}

#endif // WITH_TESTS && UE_ENABLE_ICU
