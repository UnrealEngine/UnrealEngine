// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundEditorNodeClassSearch.h"

#include "MetasoundEditorNodeClassList.h"
#include "MetasoundEditorNodeClassTypes.h"
#include "MetasoundEngineNodesNames.h"

namespace Metasound::Editor::NodeClass::Private
{
	// Match tiers, best first. Keywords rank with the class name: they are the author naming the node
	// as people ask for it ("gain" on Multiply), where a description hit is only prose mentioning it.
	static constexpr int32 MatchExactName = 0;
	static constexpr int32 MatchExactDisplay = 1;
	static constexpr int32 MatchWordInName = 2;
	static constexpr int32 MatchSubstringInName = 3;
	static constexpr int32 MatchCategory = 4;
	static constexpr int32 MatchDescription = 5;
	static constexpr int32 MatchNone = 99;

	// The whole query is the node's name. Outranks any per-term sum.
	static constexpr int32 PhraseExactName = 0;
	static constexpr int32 PhraseExactDisplay = 1;
	static constexpr int32 PhraseNone = 2;

	/** Split already-lowercased text into alphanumeric word tokens. */
	static void SplitWords(const FString& Text, TArray<FString>& OutWords)
	{
		OutWords.Reset();

		FString Current;
		for (const TCHAR Char : Text)
		{
			if (FChar::IsAlnum(Char))
			{
				Current.AppendChar(Char);
			}
			else if (!Current.IsEmpty())
			{
				OutWords.Add(MoveTemp(Current));
				Current.Reset();
			}
		}
		if (!Current.IsEmpty())
		{
			OutWords.Add(MoveTemp(Current));
		}
	}

	static bool AnyFieldContains(const TArray<FString>& Fields, const FString& Term)
	{
		for (const FString& Field : Fields)
		{
			if (Field.Contains(Term, ESearchCase::CaseSensitive))
			{
				return true;
			}
		}
		return false;
	}

	/** Text reduced to its alphanumeric run, for comparing names that differ only in spacing. */
	static FString Compact(const FString& Text)
	{
		FString Result;
		Result.Reserve(Text.Len());
		for (const TCHAR Char : Text)
		{
			if (FChar::IsAlnum(Char))
			{
				Result.AppendChar(Char);
			}
		}
		return Result;
	}

	/** One class's searchable text, lowercase; matching is case-sensitive. */
	struct FClassSearchText
	{
		FString Namespace;
		FString Name;
		FString Variant;
		FString DisplayName;
		FString Description;
		TArray<FString> Keywords;
		TArray<FString> Categories;

		/** Words across name, variant, label and keywords, split once for set probes. */
		TSet<FString> IdentityWords;
	};

	static FString SegmentText(const FName Segment)
	{
		return SegmentName(Segment).ToLower();
	}

	static FClassSearchText MakeClassSearchText(const FMetaSoundNodeClassInfo& Info)
	{
		FClassSearchText SearchText;
		SearchText.Namespace = SegmentText(Info.ClassName.Namespace);
		SearchText.Name = SegmentText(Info.ClassName.Name);
		SearchText.Variant = SegmentText(Info.ClassName.Variant);
		SearchText.Description = Info.Description.ToLower();

		// Resolved, so an asset class matches by asset name, not just its GUID.
		SearchText.DisplayName = Info.DisplayName.ToLower();

		SearchText.Keywords.Reserve(Info.Keywords.Num());
		for (const FString& Keyword : Info.Keywords)
		{
			SearchText.Keywords.Add(Keyword.ToLower());
		}

		SearchText.Categories.Reserve(Info.Category.Num());
		for (const FString& Category : Info.Category)
		{
			SearchText.Categories.Add(Category.ToLower());
		}

		TArray<FString> Words;
		auto AppendWords = [&SearchText, &Words](const FString& Field)
		{
			SplitWords(Field, Words);
			SearchText.IdentityWords.Append(Words);
		};
		AppendWords(SearchText.Name);
		AppendWords(SearchText.Variant);
		AppendWords(SearchText.DisplayName);
		for (const FString& Keyword : SearchText.Keywords)
		{
			AppendWords(Keyword);
		}
		return SearchText;
	}

	/** Best (lowest) tier at which Term matches this class, or MatchNone. Term is already lowercase. */
	static int32 TermRank(const FClassSearchText& SearchText, const FString& Term)
	{
		if (Term == SearchText.Name || SearchText.Keywords.Contains(Term))
		{
			return MatchExactName;
		}
		if (Term == SearchText.DisplayName)
		{
			return MatchExactDisplay;
		}
		if (SearchText.IdentityWords.Contains(Term))
		{
			return MatchWordInName;
		}

		// Namespace only at this tier: where a node came from, not what it is called.
		if (SearchText.Name.Contains(Term, ESearchCase::CaseSensitive)
			|| SearchText.Variant.Contains(Term, ESearchCase::CaseSensitive)
			|| SearchText.DisplayName.Contains(Term, ESearchCase::CaseSensitive)
			|| SearchText.Namespace.Contains(Term, ESearchCase::CaseSensitive)
			|| AnyFieldContains(SearchText.Keywords, Term))
		{
			return MatchSubstringInName;
		}

		if (AnyFieldContains(SearchText.Categories, Term))
		{
			return MatchCategory;
		}
		if (SearchText.Description.Contains(Term, ESearchCase::CaseSensitive))
		{
			return MatchDescription;
		}
		return MatchNone;
	}

	/** Sum of per-term tiers, or false when any term fails to match anywhere. Terms AND. */
	static bool ScoreClass(const FClassSearchText& SearchText, const TArray<FString>& Terms, int32& OutScore)
	{
		OutScore = 0;
		for (const FString& Term : Terms)
		{
			const int32 Rank = TermRank(SearchText, Term);
			if (Rank == MatchNone)
			{
				return false;
			}
			OutScore += Rank;
		}
		return true;
	}

	/** Requirements AND, "|" ORs. Whole type names, so Float misses Float:Array. */
	static bool MatchesTypeFilter(const TArray<FName>& TypeNames, const TArray<FString>& Requirements)
	{
		if (Requirements.IsEmpty())
		{
			return true;
		}

		TSet<FString> Present;
		Present.Reserve(TypeNames.Num());
		for (const FName TypeName : TypeNames)
		{
			Present.Add(TypeName.ToString().ToLower());
		}

		for (const FString& Requirement : Requirements)
		{
			TArray<FString> Alternatives;
			Requirement.ParseIntoArray(Alternatives, TEXT("|"), /*InCullEmpty*/ false);

			bool bSatisfied = false;
			for (FString& Alternative : Alternatives)
			{
				if (Present.Contains(Alternative.TrimStartAndEnd().ToLower()))
				{
					bSatisfied = true;
					break;
				}
			}
			if (!bSatisfied)
			{
				return false;
			}
		}
		return true;
	}

	/** The query in the forms ranking needs: whole, compacted, split, and as a set for coverage. */
	struct FQuery
	{
		FString Phrase;
		FString CompactPhrase;
		TArray<FString> Terms;
		TSet<FString> TermSet;
	};

	static FQuery MakeQuery(const FString& Pattern)
	{
		FQuery Query;
		Pattern.ToLower().ParseIntoArrayWS(Query.Terms);

		// Rejoined from terms so irregular spacing still reads as the phrase.
		Query.Phrase = FString::Join(Query.Terms, TEXT(" "));
		Query.CompactPhrase = Compact(Query.Phrase);
		Query.TermSet.Append(Query.Terms);
		return Query;
	}

	/** Compared in field order. */
	struct FMatchRank
	{
		int32 PhraseRank = PhraseNone;
		int32 Score = 0;
		int32 ExtraWords = 0;
	};

	// Namespace tiers, best first.
	static constexpr int32 NamespaceStandard = 0;
	static constexpr int32 NamespaceOrdinary = 1;
	static constexpr int32 NamespaceExperimental = 2;

	static const FLazyName ExperimentalNamespace = "Experimental";

	static int32 RankNamespace(const FName Namespace)
	{
		if (Namespace == Metasound::EngineNodes::Namespace)
		{
			return NamespaceStandard;
		}
		if (Namespace == ExperimentalNamespace)
		{
			return NamespaceExperimental;
		}
		return NamespaceOrdinary;
	}

	/** Negative when A ranks better, positive when B does, zero when they tie. */
	static int32 CompareRank(const FMatchRank& A, const FMatchRank& B)
	{
		if (A.PhraseRank != B.PhraseRank)
		{
			return A.PhraseRank - B.PhraseRank;
		}
		if (A.Score != B.Score)
		{
			return A.Score - B.Score;
		}
		return A.ExtraWords - B.ExtraWords;
	}

	/** Whether the whole query is the class's name or label. */
	static int32 RankPhrase(const FClassSearchText& SearchText, const FQuery& Query)
	{
		if (Query.Phrase.IsEmpty())
		{
			return PhraseNone;
		}

		// Compacted on demand: this runs only for a class that matched every term.
		auto Names = [&Query](const FString& Field)
		{
			if (Field.IsEmpty())
			{
				return false;
			}
			return Field == Query.Phrase
				|| (!Query.CompactPhrase.IsEmpty() && Compact(Field) == Query.CompactPhrase);
		};

		if (Names(SearchText.Name))
		{
			return PhraseExactName;
		}
		if (Names(SearchText.DisplayName))
		{
			return PhraseExactDisplay;
		}
		return PhraseNone;
	}

	/** Words in Field that no term accounts for. */
	static int32 CountExtraWords(const FString& Field, const TSet<FString>& Terms)
	{
		TArray<FString> Words;
		SplitWords(Field, Words);

		int32 Extra = 0;
		for (const FString& Word : Words)
		{
			if (!Terms.Contains(Word))
			{
				++Extra;
			}
		}
		return Extra;
	}

	/** Unmatched words in name or label, whichever has fewer. */
	static int32 CountExtraWords(const FClassSearchText& SearchText, const TSet<FString>& Terms)
	{
		const int32 FromName = CountExtraWords(SearchText.Name, Terms);

		if (SearchText.DisplayName.IsEmpty())
		{
			return FromName;
		}
		return FMath::Min(FromName, CountExtraWords(SearchText.DisplayName, Terms));
	}

	/** False when the class does not match. An empty query matches all at one rank. */
	static bool MatchClass(const FMetaSoundNodeClassInfo& Info, const FQuery& Query,
		FMatchRank& OutRank)
	{
		OutRank = FMatchRank();
		if (Query.Terms.IsEmpty())
		{
			return true;
		}

		// After the early-out: a plain listing lowercases nothing.
		const FClassSearchText SearchText = MakeClassSearchText(Info);
		if (!ScoreClass(SearchText, Query.Terms, OutRank.Score))
		{
			return false;
		}
		OutRank.PhraseRank = RankPhrase(SearchText, Query);
		OutRank.ExtraWords = CountExtraWords(SearchText, Query.TermSet);
		return true;
	}

	struct FRankedClass
	{
		FMatchRank Rank;
		FMetaSoundNodeClassInfo Info;
	};
}

TArray<FMetaSoundNodeClassInfo> Metasound::Editor::NodeClass::SearchNodeClasses(
	TArray<FMetaSoundNodeClassInfo>&& Classes, const FSearchArgs& Args)
{
	using namespace Private;

	const FQuery Query = MakeQuery(Args.Pattern);

	TArray<FRankedClass> Matched;
	Matched.Reserve(Classes.Num());
	for (FMetaSoundNodeClassInfo& Info : Classes)
	{
		if (!Args.bIncludeNonAddable && !Info.bIsAddable)
		{
			continue;
		}
		if (!MatchesTypeFilter(Info.InputTypeNames, Args.Inputs))
		{
			continue;
		}
		if (!MatchesTypeFilter(Info.OutputTypeNames, Args.Outputs))
		{
			continue;
		}

		FMatchRank Rank;
		if (!MatchClass(Info, Query, Rank))
		{
			continue;
		}
		Matched.Add(FRankedClass{ Rank, MoveTemp(Info) });
	}

	// Then namespace tier, then the whole class name: a total order, so results are stable whatever the
	// plugin load order. Tier before name so equal matches list UE's nodes first.
	Matched.Sort([](const FRankedClass& A, const FRankedClass& B)
	{
		const int32 Compared = CompareRank(A.Rank, B.Rank);
		if (Compared != 0)
		{
			return Compared < 0;
		}
		const FMetasoundFrontendClassName& NameA = A.Info.ClassName;
		const FMetasoundFrontendClassName& NameB = B.Info.ClassName;
		const int32 TierA = RankNamespace(NameA.Namespace);
		const int32 TierB = RankNamespace(NameB.Namespace);
		if (TierA != TierB)
		{
			return TierA < TierB;
		}
		if (NameA.Name != NameB.Name)
		{
			return NameA.Name.LexicalLess(NameB.Name);
		}
		if (NameA.Namespace != NameB.Namespace)
		{
			return NameA.Namespace.LexicalLess(NameB.Namespace);
		}
		if (A.Info.MajorVersion != B.Info.MajorVersion)
		{
			return A.Info.MajorVersion < B.Info.MajorVersion;
		}
		return NameA.Variant.LexicalLess(NameB.Variant);
	});

	TArray<FMetaSoundNodeClassInfo> Ranked;
	Ranked.Reserve(Matched.Num());
	for (FRankedClass& Match : Matched)
	{
		Ranked.Add(MoveTemp(Match.Info));
	}
	return Ranked;
}
