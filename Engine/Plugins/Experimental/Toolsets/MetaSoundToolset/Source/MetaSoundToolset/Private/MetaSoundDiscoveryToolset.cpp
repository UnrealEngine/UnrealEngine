// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaSoundDiscoveryToolset.h"

#include "Containers/Ticker.h"
#include "HAL/PlatformTime.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MetaSoundToolsetLibrary.h"
#include "MetaSoundToolsetUtils.h"
#include "MetasoundEngineNodesNames.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::MetaSoundToolset::Private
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

	// Whether the query, taken whole instead of split into terms, simply is the node's name. Ranked
	// ahead of any per-term sum: "Wave Player" naming UE.Wave Player outranks everything that merely
	// contains both words, however strongly each word scored.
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

	/**
	 * One class's searchable text, all lowercase. Comparisons are case-sensitive, so a term that has
	 * not been lowercased matches nothing.
	 */
	struct FClassSearchText
	{
		FString Namespace;
		FString Name;
		FString Variant;
		FString DisplayName;
		FString Description;
		TArray<FString> Keywords;
		TArray<FString> Categories;

		/** Words across name, variant, label and keywords. One set probe per term beats re-splitting. */
		TSet<FString> IdentityWords;
	};

	/**
	 * A triple segment as text, empty where it is none.
	 *
	 * An absent segment stringifies to "None", which reads as a segment actually named that: it
	 * matches as if it were the name -- every unvariated class answers to "one" as a substring, and
	 * they are exactly the classes with no variant text to tell them apart -- and reported back it is
	 * a name the caller cannot tell from a real one.
	 */
	static FString SegmentName(const FName Segment)
	{
		return Segment.IsNone() ? FString() : Segment.ToString();
	}

	/** Lowercased, since matching compares case-sensitively against already-lowercased terms. */
	static FString SegmentText(const FName Segment)
	{
		return SegmentName(Segment).ToLower();
	}

	static FClassSearchText MakeClassSearchText(const Metasound::Frontend::FMetaSoundClassInfo& Info)
	{
		const FMetaSoundClassSearchInfo& Search = Info.InterfaceInfo.SearchInfo;

		FClassSearchText SearchText;
		SearchText.Namespace = SegmentText(Info.ClassName.Namespace);
		SearchText.Name = SegmentText(Info.ClassName.Name);
		SearchText.Variant = SegmentText(Info.ClassName.Variant);
		SearchText.Description = Search.ClassDescription.ToString().ToLower();

		// Resolved, not read off the search info: an asset-backed class serializes none and is named
		// by GUID, so without this a patch answers to nothing typeable.
		SearchText.DisplayName = Library::GetClassDisplayName(Info).ToLower();

		SearchText.Keywords.Reserve(Search.Keywords.Num());
		for (const FText& Keyword : Search.Keywords)
		{
			SearchText.Keywords.Add(Keyword.ToString().ToLower());
		}

		SearchText.Categories.Reserve(Search.Hierarchy.Num());
		for (const FText& Category : Search.Hierarchy)
		{
			SearchText.Categories.Add(Category.ToString().ToLower());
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

		// Namespace joins the identity fields at this tier only: where a node came from is worth a
		// substring hit but is not what it is called.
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

	/**
	 * True when every requirement is satisfied by Vertices. Requirements AND, "|" ORs.
	 * Whole-name match after lowercasing both sides, so Float does not satisfy a Float:Array
	 * requirement the way a substring test would.
	 */
	static bool MatchesTypeFilter(const TArray<FMetaSoundClassVertexInfo>& Vertices,
		const TArray<FString>& Requirements)
	{
		if (Requirements.IsEmpty())
		{
			return true;
		}

		TSet<FString> Present;
		Present.Reserve(Vertices.Num());
		for (const FMetaSoundClassVertexInfo& Vertex : Vertices)
		{
			Present.Add(Vertex.TypeName.ToString().ToLower());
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

	/**
	 * The class types a caller can add to a graph
	 */
	static bool IsAddableClassType(EMetasoundFrontendClassType ClassType)
	{
		return ClassType == EMetasoundFrontendClassType::External
			|| ClassType == EMetasoundFrontendClassType::Graph;
	}

	/**
	 * Whether a caller could actually add this class to a graph.
	 */
	static bool IsAddable(const Metasound::Frontend::FMetaSoundClassInfo& Info)
	{
		return IsAddableClassType(Info.ClassType)
			&& EnumHasAnyFlags(Info.AccessFlags, EMetasoundFrontendClassAccessFlags::Referenceable);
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

		// Rejoined from the terms rather than merely trimmed, so a query spaced irregularly still
		// reads as the phrase it names.
		Query.Phrase = FString::Join(Query.Terms, TEXT(" "));
		Query.CompactPhrase = Compact(Query.Phrase);
		Query.TermSet.Append(Query.Terms);
		return Query;
	}

	/**
	 * How well one class answered the query, in the order the fields are compared.
	 */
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

	/**
	 * Which tier a namespace sits in.
	 */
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

	/**
	 * Where the query, taken whole rather than split, is the class's name or label.
	 */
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

	/**
	 * Words the query left unaccounted for in the class's name or label, whichever accounts for more.
	 */
	static int32 CountExtraWords(const FClassSearchText& SearchText, const TSet<FString>& Terms)
	{
		const int32 FromName = CountExtraWords(SearchText.Name, Terms);

		if (SearchText.DisplayName.IsEmpty())
		{
			return FromName;
		}
		return FMath::Min(FromName, CountExtraWords(SearchText.DisplayName, Terms));
	}

	/**
	 * Ranks a class against the query, or false when it does not match. An empty query matches
	 * everything at one rank, leaving the caller's triple tie-break to order a plain listing.
	 */
	static bool MatchClass(const Metasound::Frontend::FMetaSoundClassInfo& Info, const FQuery& Query,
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

	/** One matched class awaiting grouping. */
	struct FRankedClass
	{
		FMatchRank Rank;
		Metasound::Frontend::FMetaSoundClassInfo Info;

		/**
		 * Variant segment, or the name suffix when the class discriminates by name. Last because
		 * which one it is falls out of grouping: GroupMatches fills it, and matching leaves it None.
		 */
		FName Discriminator;
	};

	/**
	 * How many of a group's classes to list, given the caller's maximum.
	 *
	 * A cut has to at least halve the list to be worth making. Nodes registered per data type still cut,
	 * since there the saving is most of the list.
	 */
	static int32 CountToList(int32 Total, int32 MaxPerGroup)
	{
		if (MaxPerGroup <= 0)
		{
			return Total;
		}

		// Subtraction rather than MaxPerGroup * 2, which a caller-supplied maximum can overflow.
		const int32 Excess = Total - MaxPerGroup;
		return Excess > MaxPerGroup ? MaxPerGroup : Total;
	}

	/**
	 * Splits "Audio Mixer (Mono, 2)" into the prefix "Audio Mixer" and the suffix "(Mono, 2)". False
	 * when the name carries no parenthesised tail, which is most of them.
	 *
	 * Requires the space before the bracket and the bracket to close the name, so a name that merely
	 * contains a bracket is left whole.
	 */
	static bool SplitNameSuffix(const FName Name, FName& OutPrefix, FName& OutSuffix)
	{
		const FString Text = Name.ToString();

		int32 Open = INDEX_NONE;
		if (!Text.FindLastChar(TEXT('('), Open) || Open < 2 || !Text.EndsWith(TEXT(")")))
		{
			return false;
		}
		if (Text[Open - 1] != TEXT(' '))
		{
			return false;
		}

		OutPrefix = FName(*Text.Left(Open - 1));
		OutSuffix = FName(*Text.Mid(Open));
		return true;
	}

	/**
	 * What makes two matches one group, and the order groups sort in once relevance has tied.
	 *
	 * Kept as names rather than the reported text: this is identity, and it has to stay a total order
	 * over the unset segments that the reported form deliberately blanks.
	 */
	struct FGroupKey
	{
		FName Namespace;
		FName Name;

		/** Keyed on only for a suffix group; a variant group collapses over it and leaves this none. */
		FName Variant;
		int32 MajorVersion = 0;

		/**
		 * In the key so a family registering both "Audio Mixer" with variants and "Audio Mixer
		 * (Mono, 2)" without could not land in one group and populate both lists.
		 */
		bool bBySuffix = false;

		bool operator==(const FGroupKey& Other) const
		{
			return Namespace == Other.Namespace
				&& Name == Other.Name
				&& Variant == Other.Variant
				&& MajorVersion == Other.MajorVersion
				&& bBySuffix == Other.bBySuffix;
		}

		friend uint32 GetTypeHash(const FGroupKey& Key)
		{
			return GetTypeHash(MakeTuple(
				Key.Namespace, Key.Name, Key.Variant, Key.MajorVersion, Key.bBySuffix));
		}
	};

	/**
	 * Collapses matches sharing a namespace, name and major version into one group each, best first.
	 *
	 * Variant is a data-type or channel-configuration discriminator by construction, so classes
	 * sharing the other two segments of the triple are the same node offered over different types
	 * and belong on one line. Namespace stays in the key: UE.Multiply.Float and
	 * Experimental.Multiply.Float are different implementations, not variants of each other. Major
	 * version stays in it so a group can report one, which is what adding a node needs -- nothing
	 * makes a node's variants register at the same major, and a group spanning two could only report
	 * a version wrong for some of its own variants.
	 *
	 * A group ranks by its best member, and members rank among themselves by the same key, so a
	 * query naming a type ("wave player stereo") leads with the variant it named.
	 *
	 * A node that spends its Name on the configuration instead -- the audio mixers, the crossfades, one
	 * class per channel count or input count -- has nothing in the variant to group by, so those group
	 * on the name's prefix and list suffixes.
	 *
	 * The variant joins the key for those, which is what lets a family using both axes collapse: the
	 * crossfades number their name and type their variant, so keying on the variant too gives one
	 * group per type, each listing its input counts. It joins the key only there. Keying on it
	 * always would split the wave players back into one group per channel configuration, which is the
	 * collapse this exists for.
	 *
	 * So exactly one list is ever the thing to choose from, and the variant a suffix group reports is
	 * the single one shared by every class in it. Neither list has to say which segment it completes,
	 * and no part of a name has to be parsed to rebuild a triple.
	 */
	static TArray<FMetaSoundToolsetNodeClassGroup> GroupMatches(TArray<FRankedClass>&& Matched,
		int32 MaxPerGroup)
	{
		TMap<FGroupKey, TArray<FRankedClass>> Grouped;
		Grouped.Reserve(Matched.Num());
		for (FRankedClass& Match : Matched)
		{
			const FMetasoundFrontendClassName& ClassName = Match.Info.ClassName;

			FName GroupName = ClassName.Name;
			FName Suffix;
			const bool bBySuffix = SplitNameSuffix(ClassName.Name, GroupName, Suffix);

			Match.Discriminator = bBySuffix ? Suffix : ClassName.Variant;

			FGroupKey Key;
			Key.Namespace = ClassName.Namespace;
			Key.Name = GroupName;
			Key.Variant = bBySuffix ? ClassName.Variant : FName();
			Key.MajorVersion = Match.Info.Version.Major;
			Key.bBySuffix = bBySuffix;
			Grouped.FindOrAdd(Key).Add(MoveTemp(Match));
		}

		struct FRankedGroup
		{
			FMatchRank Rank;
			FGroupKey Key;
			FMetaSoundToolsetNodeClassGroup Group;
		};

		TArray<FRankedGroup> Ranked;
		Ranked.Reserve(Grouped.Num());
		for (TPair<FGroupKey, TArray<FRankedClass>>& Entry : Grouped)
		{
			TArray<FRankedClass>& Members = Entry.Value;
			Members.Sort([](const FRankedClass& A, const FRankedClass& B)
			{
				const int32 Compared = CompareRank(A.Rank, B.Rank);
				if (Compared != 0)
				{
					return Compared < 0;
				}
				return A.Discriminator.LexicalLess(B.Discriminator);
			});

			// The best member speaks for the group's description. Where siblings describe themselves
			// differently they only restate the variant name -- "Multiplies floats." for Multiply's
			// Float -- so the list of names carries it without the prose.
			const Metasound::Frontend::FMetaSoundClassInfo& Best = Members[0].Info;

			FMetaSoundToolsetNodeClassGroup Group;
			Group.Namespace = SegmentName(Entry.Key.Namespace);
			Group.Name = SegmentName(Entry.Key.Name);
			Group.MajorVersion = Entry.Key.MajorVersion;
			Group.Description = Best.InterfaceInfo.SearchInfo.ClassDescription.ToString();

			// The label, unlike the description, has to be one the whole group answers to, so it is
			// only carried where every class agrees on it. Taking the best member's would have the
			// audio mixers -- Mono and Stereo in one group -- labelled "Mono Mixer (2)", which reads
			// as excluding half of what the group holds. Empty falls back to the class name, which is
			// the prefix the group is keyed on and describes all of them.
			// Resolved, so a group found by asset name reports it back. Otherwise a patch is findable
			// but unidentifiable: its Name is a GUID.
			Group.DisplayName = Library::GetClassDisplayName(Best);
			for (const FRankedClass& Member : Members)
			{
				if (Library::GetClassDisplayName(Member.Info) != Group.DisplayName)
				{
					Group.DisplayName.Reset();
					break;
				}
			}

			TArray<FString>& Discriminators =
				Entry.Key.bBySuffix ? Group.Suffixes : Group.Variants;

			// A suffix group's variant is in its key, so every class in it shares one. Reported as the
			// single entry of the other list, so the caller reads a variant off the same field either
			// way rather than learning where each mode keeps it.
			if (Entry.Key.bBySuffix)
			{
				Group.Variants.Add(SegmentName(Entry.Key.Variant));
			}

			const int32 Listed = CountToList(Members.Num(), MaxPerGroup);
			Group.TotalClasses = Members.Num();
			Discriminators.Reserve(Listed);
			for (int32 Index = 0; Index < Listed; ++Index)
			{
				Discriminators.Add(SegmentName(Members[Index].Discriminator));
			}

			Ranked.Add(FRankedGroup{ Members[0].Rank, Entry.Key, MoveTemp(Group) });
		}

		// Namespace tier, then the whole group key. Registry order varies with plugin load order, and
		// the key is unique per group, so this is a total order and a capped slice is stable across
		// sessions.
		//
		// The tier goes ahead of the name rather than only breaking same-name ties: matching the query
		// equally well is what makes two groups comparable, and among equals the engine's own nodes
		// are the ones to read first. Without it "wave player" leads with Experimental's over UE's on
		// nothing but E sorting before U.
		Ranked.Sort([](const FRankedGroup& A, const FRankedGroup& B)
		{
			const int32 Compared = CompareRank(A.Rank, B.Rank);
			if (Compared != 0)
			{
				return Compared < 0;
			}
			const int32 TierA = RankNamespace(A.Key.Namespace);
			const int32 TierB = RankNamespace(B.Key.Namespace);
			if (TierA != TierB)
			{
				return TierA < TierB;
			}
			if (A.Key.Name != B.Key.Name)
			{
				return A.Key.Name.LexicalLess(B.Key.Name);
			}
			if (A.Key.Namespace != B.Key.Namespace)
			{
				return A.Key.Namespace.LexicalLess(B.Key.Namespace);
			}
			if (A.Key.MajorVersion != B.Key.MajorVersion)
			{
				return A.Key.MajorVersion < B.Key.MajorVersion;
			}
			// The rest of the key. Two suffix groups of one node differ only by the variant they were
			// keyed on -- the crossfades' Audio and Float -- and a suffix group can otherwise share
			// everything above with a variant-grouped one.
			if (A.Key.Variant != B.Key.Variant)
			{
				return A.Key.Variant.LexicalLess(B.Key.Variant);
			}
			return !A.Key.bBySuffix && B.Key.bBySuffix;
		});

		TArray<FMetaSoundToolsetNodeClassGroup> Groups;
		Groups.Reserve(Ranked.Num());
		for (FRankedGroup& Entry : Ranked)
		{
			Groups.Add(MoveTemp(Entry.Group));
		}
		return Groups;
	}

	/**
	 * Narrows a fully ordered group list to one slice, reporting the total it came from. Zero or less
	 * for MaxResults returns everything from FirstResult on.
	 *
	 * Reads the total in its own statement: reading Num() from one argument while another moves the
	 * same array is unsequenced, and MSVC evaluates right to left.
	 */
	static FMetaSoundToolsetNodeClassSearchResult MakeSearchResult(TArray<FMetaSoundToolsetNodeClassGroup>&& Ordered,
		int32 FirstResult, int32 MaxResults)
	{
		FMetaSoundToolsetNodeClassSearchResult Result;
		Result.TotalMatches = Ordered.Num();
		Result.FirstResult = FMath::Clamp(FirstResult, 0, Result.TotalMatches);

		Result.Results = MoveTemp(Ordered);
		if (Result.FirstResult > 0)
		{
			Result.Results.RemoveAt(0, Result.FirstResult, EAllowShrinking::No);
		}
		if (MaxResults > 0 && Result.Results.Num() > MaxResults)
		{
			Result.Results.SetNum(MaxResults);
		}
		return Result;
	}

	/**
	 * True when every term appears in the type's name or display name. Terms are already lowercase.
	 * Substring, not the tiered ranking node classes get: a data type has nothing else to rank on.
	 */
	static bool MatchesDataTypeTerms(const FMetaSoundToolsetDataTypeInfo& Info, const TArray<FString>& Terms)
	{
		if (Terms.IsEmpty())
		{
			return true;
		}

		const FString Name = Info.TypeName.ToString().ToLower();
		const FString DisplayName = Info.DisplayName.ToLower();
		for (const FString& Term : Terms)
		{
			if (!Name.Contains(Term, ESearchCase::CaseSensitive)
				&& !DisplayName.Contains(Term, ESearchCase::CaseSensitive))
			{
				return false;
			}
		}
		return true;
	}
}

namespace UE::MetaSoundToolset::Private
{
	/** A search held while the listing settles, so it can run against the arguments it arrived with. */
	struct FSearchArgs
	{
		FString Pattern;
		TArray<FString> Inputs;
		TArray<FString> Outputs;
		bool bIncludeNonAddable = false;
		int32 MaxResults = 0;
		int32 FirstResult = 0;
		int32 MaxPerGroup = 0;
	};

	static FMetaSoundToolsetNodeClassSearchResult RunSearch(const FSearchArgs& Args);

	/**
	 * Waits for the class listing, then searches it.
	 *
	 * The listing is built from the asset scan, which only advances while the editor ticks. Holding
	 * the game thread until it finished would stall the very work being waited on, so the wait rides
	 * the ticker and the tool call completes late instead.
	 */
	class FNodeClassSearch : public TSharedFromThis<FNodeClassSearch>
	{
	public:
		static constexpr double TimeoutSeconds = 10.0;

		explicit FNodeClassSearch(FSearchArgs&& InArgs)
			: Args(MoveTemp(InArgs))
			, Result(NewObject<UMetaSoundToolsetNodeClassSearchAsyncResult>())
			, StartTime(FPlatformTime::Seconds())
		{
		}

		static UMetaSoundToolsetNodeClassSearchAsyncResult* Start(FSearchArgs&& Args)
		{
			return MakeShared<FNodeClassSearch>(MoveTemp(Args))->Begin().Get();
		}

	private:
		TStrongObjectPtr<UMetaSoundToolsetNodeClassSearchAsyncResult> Begin()
		{
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
				[This = AsShared().ToSharedPtr()](float) mutable -> bool
				{
					const bool bContinue = This->OnTick();
					if (!bContinue)
					{
						This.Reset();
					}
					return bContinue;
				}));
			return Result;
		}

		/** True to keep waiting. */
		bool OnTick()
		{
			// Completed even when cancelled: nothing else resolves the call, so abandoning the result
			// here would leave the caller waiting on it forever.
			if (Result->IsCanceled())
			{
				Result->SetError(TEXT("Canceled."));
				return false;
			}

			// Idempotent, so re-priming each tick costs nothing once the request is in.
			if (!Library::TryPrimeNodeClasses())
			{
				if (FPlatformTime::Seconds() - StartTime > TimeoutSeconds)
				{
					Result->SetError(TEXT("Timed out waiting for the MetaSound asset scan."));
					return false;
				}
				return true;
			}

			Result->SetValue(RunSearch(Args));
			return false;
		}

		FSearchArgs Args;
		TStrongObjectPtr<UMetaSoundToolsetNodeClassSearchAsyncResult> Result;
		double StartTime;
	};
}

bool UMetaSoundDiscoveryToolset::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	// Every tool here serves placing nodes, which a restricted editor withholds.
	return Super::IsToolsetHidden_Implementation(Provider) || UE::MetaSoundToolset::IsRestrictedMode();
}

UMetaSoundToolsetNodeClassSearchAsyncResult* UMetaSoundDiscoveryToolset::FindNodeClasses(
	const FString& Pattern,
	const TArray<FString>& Inputs,
	const TArray<FString>& Outputs,
	bool bIncludeNonAddable,
	int32 MaxResults,
	int32 FirstResult,
	int32 MaxPerGroup)
{
	using namespace UE::MetaSoundToolset;

	Private::FSearchArgs Args;
	Args.Pattern = Pattern;
	Args.Inputs = Inputs;
	Args.Outputs = Outputs;
	Args.bIncludeNonAddable = bIncludeNonAddable;
	Args.MaxResults = MaxResults;
	Args.FirstResult = FirstResult;
	Args.MaxPerGroup = MaxPerGroup;
	return Private::FNodeClassSearch::Start(MoveTemp(Args));
}

UE::MetaSoundToolset::FMetaSoundToolsetNodeClassSearchResult UE::MetaSoundToolset::Private::RunSearch(
	const FSearchArgs& Args)
{
	using namespace UE::MetaSoundToolset;

	TArray<Metasound::Frontend::FMetaSoundClassInfo> Classes = Library::GetNodeClasses();

	const Private::FQuery Query = Private::MakeQuery(Args.Pattern);

	// Both filters and the match run before grouping, so a group only ever lists variants that
	// survived them: asking for Audio inputs collapses Multiply to the variants taking one.
	TArray<Private::FRankedClass> Matched;
	Matched.Reserve(Classes.Num());
	for (Metasound::Frontend::FMetaSoundClassInfo& Info : Classes)
	{
		if (!Args.bIncludeNonAddable && !Private::IsAddable(Info))
		{
			continue;
		}
		if (!Private::MatchesTypeFilter(Info.InterfaceInfo.Inputs, Args.Inputs))
		{
			continue;
		}
		if (!Private::MatchesTypeFilter(Info.InterfaceInfo.Outputs, Args.Outputs))
		{
			continue;
		}

		Private::FMatchRank Rank;
		if (!Private::MatchClass(Info, Query, Rank))
		{
			continue;
		}
		Matched.Add(Private::FRankedClass{ Rank, MoveTemp(Info) });
	}

	return Private::MakeSearchResult(
		Private::GroupMatches(MoveTemp(Matched), Args.MaxPerGroup), Args.FirstResult, Args.MaxResults);
}

UE::MetaSoundToolset::FMetaSoundToolsetNodeInterface UMetaSoundDiscoveryToolset::DescribeNodeClass(
	const FString& Namespace, const FString& Name, const FString& Variant)
{
	using namespace UE::MetaSoundToolset;

	FMetasoundFrontendClassName ClassName;
	ClassName.Namespace = FName(*Namespace);
	ClassName.Name = FName(*Name);
	ClassName.Variant = FName(*Variant);

	EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
	FMetaSoundToolsetNodeInterface Interface = Library::GetNodeClassInterface(ClassName, Result);
	if (Result != EMetaSoundBuilderResult::Succeeded)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("No registered MetaSound class '%s.%s.%s'. Call FindNodeClasses to discover the exact ")
			TEXT("class triple."),
			*Namespace, *Name, *Variant));
		return FMetaSoundToolsetNodeInterface();
	}
	return Interface;
}

TArray<FMetasoundFrontendVersion> UMetaSoundDiscoveryToolset::FindInterfaces()
{
	return UE::MetaSoundToolset::Library::GetInterfaces();
}

TArray<UE::MetaSoundToolset::FMetaSoundToolsetDataTypeInfo> UMetaSoundDiscoveryToolset::FindDataTypes(
	const FString& Pattern)
{
	using namespace UE::MetaSoundToolset;

	const FString Lowered = Pattern.ToLower();

	TArray<FString> Terms;
	Lowered.ParseIntoArrayWS(Terms);

	TArray<FMetaSoundToolsetDataTypeInfo> All = Library::GetDataTypeInfos();
	TArray<FMetaSoundToolsetDataTypeInfo> Results;
	Results.Reserve(All.Num());
	for (FMetaSoundToolsetDataTypeInfo& Info : All)
	{
		if (Private::MatchesDataTypeTerms(Info, Terms))
		{
			Results.Add(MoveTemp(Info));
		}
	}

	// Exact name leads because terms match as substrings: without it "waveasset" buries the type
	// actually named among WaveAsset:Array and friends, in whatever order the registry held them.
	const FString ExactName = Lowered.TrimStartAndEnd();
	Results.Sort([&ExactName](const FMetaSoundToolsetDataTypeInfo& A, const FMetaSoundToolsetDataTypeInfo& B)
	{
		const bool bAExact = A.TypeName.ToString().ToLower() == ExactName;
		const bool bBExact = B.TypeName.ToString().ToLower() == ExactName;
		if (bAExact != bBExact)
		{
			return bAExact;
		}
		return A.TypeName.LexicalLess(B.TypeName);
	});

	return Results;
}

TArray<FName> UMetaSoundDiscoveryToolset::FindRegisteredPages()
{
	return UE::MetaSoundToolset::Library::GetProjectPages();
}
