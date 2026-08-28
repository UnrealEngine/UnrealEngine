// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaSoundDiscoveryToolset.h"

#include "Kismet/KismetSystemLibrary.h"
#include "MetaSoundToolsetLibrary.h"
#include "MetasoundEngineNodesNames.h"

namespace UE::MetaSoundToolset::Private
{
	using Metasound::Frontend::FMetaSoundClassInfo;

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

	static bool AnyFieldHasWord(const TArray<FString>& Fields, const FString& Term)
	{
		TArray<FString> Words;
		for (const FString& Field : Fields)
		{
			SplitWords(Field, Words);
			if (Words.Contains(Term))
			{
				return true;
			}
		}
		return false;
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

	/** Best (lowest) tier at which Term matches this class, or MatchNone. Term is already lowercase. */
	static int32 TermRank(const FMetaSoundClassInfo& Info, const FString& Term)
	{
		const FMetaSoundClassSearchInfo& Search = Info.InterfaceInfo.SearchInfo;

		const FString Namespace = Info.ClassName.Namespace.ToString().ToLower();
		const FString Name = Info.ClassName.Name.ToString().ToLower();
		const FString Variant = Info.ClassName.Variant.ToString().ToLower();
		const FString DisplayName = Search.ClassDisplayName.ToString().ToLower();
		const FString Description = Search.ClassDescription.ToString().ToLower();

		TArray<FString> Keywords;
		Keywords.Reserve(Search.Keywords.Num());
		for (const FText& Keyword : Search.Keywords)
		{
			Keywords.Add(Keyword.ToString().ToLower());
		}

		TArray<FString> IdentityFields;
		IdentityFields.Reserve(Keywords.Num() + 3);
		IdentityFields.Add(Name);
		IdentityFields.Add(Variant);
		IdentityFields.Add(DisplayName);
		IdentityFields.Append(Keywords);

		if (Term == Name || Keywords.Contains(Term))
		{
			return MatchExactName;
		}
		if (Term == DisplayName)
		{
			return MatchExactDisplay;
		}
		if (AnyFieldHasWord(IdentityFields, Term))
		{
			return MatchWordInName;
		}

		TArray<FString> SubstringFields;
		SubstringFields.Reserve(IdentityFields.Num() + 1);
		SubstringFields.Add(Namespace);
		SubstringFields.Append(IdentityFields);
		if (AnyFieldContains(SubstringFields, Term))
		{
			return MatchSubstringInName;
		}

		for (const FText& Category : Search.Hierarchy)
		{
			if (Category.ToString().ToLower().Contains(Term, ESearchCase::CaseSensitive))
			{
				return MatchCategory;
			}
		}
		if (Description.Contains(Term, ESearchCase::CaseSensitive))
		{
			return MatchDescription;
		}
		return MatchNone;
	}

	/** Sum of per-term tiers, or false when any term fails to match anywhere. Terms AND. */
	static bool ScoreClass(const FMetaSoundClassInfo& Info, const TArray<FString>& Terms, int32& OutScore)
	{
		OutScore = 0;
		for (const FString& Term : Terms)
		{
			const int32 Rank = TermRank(Info, Term);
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
	 * The class types a caller can add to a graph; everything else the registry reports is generated
	 * scaffolding. Graph covers loaded MetaSound assets.
	 *
	 * Filter on ClassType, never on the class triple's namespace: Convert.* nodes are ordinary
	 * External classes the editor does offer, so a namespace exclusion drops addable nodes.
	 */
	static bool IsAddableClassType(EMetasoundFrontendClassType ClassType)
	{
		return ClassType == EMetasoundFrontendClassType::External
			|| ClassType == EMetasoundFrontendClassType::Graph;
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
	 *
	 * The per-term sum alone ties far too readily. Every class carrying both words of "wave player"
	 * anywhere in its name or label scores the same 4, so the triple tie-break decided it lexically
	 * and Music Stems Player, Polyphony Wave Player and Transport Wave Player Controller all sorted
	 * above the Wave Player that was asked for. PhraseRank settles the case where the query simply
	 * is the node's name; ExtraWords settles the rest by how much of the name the query left over.
	 */
	struct FMatchRank
	{
		int32 PhraseRank = PhraseNone;
		int32 Score = 0;
		int32 ExtraWords = 0;
	};

	// Namespace tiers, best first. Consulted only once two groups answered the query equally well, so
	// this orders equals rather than overriding relevance.
	static constexpr int32 NamespaceStandard = 0;
	static constexpr int32 NamespaceOrdinary = 1;
	static constexpr int32 NamespaceExperimental = 2;

	static const FLazyName ExperimentalNamespace = "Experimental";

	/**
	 * Which tier a namespace sits in.
	 *
	 * UE is the engine's standard node namespace, declared by both StandardNodes and EngineNodes; the
	 * toolset already depends on the latter, so it is referenced rather than spelled. Experimental has
	 * no constant to reference -- it is only a convention the nodes registering under it share -- so
	 * it is matched by name, and a namespace that merely reads as experimental is not covered.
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
	 *
	 * Compared compacted as well as as-typed, because MetaSound is inconsistent about spacing in
	 * class names -- the wave player registers as "Wave Player" and the Harmonix controller as
	 * "TransportWavePlayerController" -- so either spelling of a query should count as naming it.
	 */
	static int32 RankPhrase(const FMetaSoundClassInfo& Info, const FQuery& Query)
	{
		if (Query.Phrase.IsEmpty())
		{
			return PhraseNone;
		}

		auto Names = [&Query](const FString& Field)
		{
			if (Field.IsEmpty())
			{
				return false;
			}
			return Field == Query.Phrase
				|| (!Query.CompactPhrase.IsEmpty() && Compact(Field) == Query.CompactPhrase);
		};

		if (Names(Info.ClassName.Name.ToString().ToLower()))
		{
			return PhraseExactName;
		}
		if (Names(Info.InterfaceInfo.SearchInfo.ClassDisplayName.ToString().ToLower()))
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
	 *
	 * "wave player" leaves nothing over in "Wave Player" and three words over in "Music Transport
	 * Wave Player Controller", which is exactly the difference between the node asked for and a node
	 * that merely mentions it. An empty display name is skipped rather than counted as nothing left
	 * over, which would hand every unlabelled class the best possible coverage.
	 */
	static int32 CountExtraWords(const FMetaSoundClassInfo& Info, const TSet<FString>& Terms)
	{
		const int32 FromName = CountExtraWords(Info.ClassName.Name.ToString().ToLower(), Terms);

		const FString DisplayName = Info.InterfaceInfo.SearchInfo.ClassDisplayName.ToString().ToLower();
		if (DisplayName.IsEmpty())
		{
			return FromName;
		}
		return FMath::Min(FromName, CountExtraWords(DisplayName, Terms));
	}

	/**
	 * Ranks a class against the query, or false when it does not match. An empty query matches
	 * everything at one rank, leaving the caller's triple tie-break to order a plain listing.
	 */
	static bool MatchClass(const FMetaSoundClassInfo& Info, const FQuery& Query, FMatchRank& OutRank)
	{
		OutRank = FMatchRank();
		if (Query.Terms.IsEmpty())
		{
			return true;
		}
		if (!ScoreClass(Info, Query.Terms, OutRank.Score))
		{
			return false;
		}
		OutRank.PhraseRank = RankPhrase(Info, Query);
		OutRank.ExtraWords = CountExtraWords(Info, Query.TermSet);
		return true;
	}

	/** One matched class awaiting grouping. */
	struct FRankedClass
	{
		FMatchRank Rank;
		FMetaSoundClassInfo Info;

		/**
		 * Variant segment, or the name suffix when the class discriminates by name. Last because
		 * which one it is falls out of grouping: GroupMatches fills it, and matching leaves it None.
		 */
		FName Discriminator;
	};

	/**
	 * How many of a group's classes to list, given the caller's maximum.
	 *
	 * A cut has to at least halve the list to be worth making. Trimming the 14 audio mixers to 8 hides
	 * six to save six lines, and hides them systematically rather than as a fair sample: lexical order
	 * puts every Mono before any Stereo, so the caller sees one stereo mixer and no sign the rest
	 * exist. Nodes registered per data type still cut, since there the saving is most of the list.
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
	 * Splits "Audio Mixer (Mono, 2)" into the stem "Audio Mixer" and the suffix "(Mono, 2)". False
	 * when the name carries no parenthesised tail, which is most of them.
	 *
	 * Requires the space before the bracket and the bracket to close the name, so a name that merely
	 * contains a bracket is left whole.
	 */
	static bool SplitNameSuffix(const FName Name, FName& OutStem, FName& OutSuffix)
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

		OutStem = FName(*Text.Left(Open - 1));
		OutSuffix = FName(*Text.Mid(Open));
		return true;
	}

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
	 * on the name's stem and list suffixes.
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
	static TArray<FMetaSoundNodeClassGroup> GroupMatches(TArray<FRankedClass>&& Matched,
		int32 MaxPerGroup)
	{
		// The suffix flag is part of the key so a family registering both "Audio Mixer" with variants
		// and "Audio Mixer (Mono, 2)" without could not land in one group and populate both lists.
		using FGroupKey = TTuple<FName, FName, FName, int32, int32>;

		TMap<FGroupKey, TArray<FRankedClass>> Grouped;
		Grouped.Reserve(Matched.Num());
		for (FRankedClass& Match : Matched)
		{
			const FMetasoundFrontendClassName& ClassName = Match.Info.ClassName;

			FName GroupName = ClassName.Name;
			FName Suffix;
			const bool bBySuffix = SplitNameSuffix(ClassName.Name, GroupName, Suffix);

			Match.Discriminator = bBySuffix ? Suffix : ClassName.Variant;

			const FGroupKey Key(ClassName.Namespace, GroupName,
				bBySuffix ? ClassName.Variant : FName(), Match.Info.Version.Major, bBySuffix ? 1 : 0);
			Grouped.FindOrAdd(Key).Add(MoveTemp(Match));
		}

		struct FRankedGroup
		{
			FMatchRank Rank;
			FMetaSoundNodeClassGroup Group;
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
			const FMetaSoundClassInfo& Best = Members[0].Info;

			FMetaSoundNodeClassGroup Group;
			Group.Namespace = Entry.Key.Get<0>();
			Group.Name = Entry.Key.Get<1>();
			Group.MajorVersion = Entry.Key.Get<3>();
			Group.Description = Best.InterfaceInfo.SearchInfo.ClassDescription.ToString();

			// The label, unlike the description, has to be one the whole group answers to, so it is
			// only carried where every class agrees on it. Taking the best member's would have the
			// audio mixers -- Mono and Stereo in one group -- labelled "Mono Mixer (2)", which reads
			// as excluding half of what the group holds. Empty falls back to the class name, which is
			// the stem the group is keyed on and describes all of them.
			Group.DisplayName = Best.InterfaceInfo.SearchInfo.ClassDisplayName.ToString();
			for (const FRankedClass& Member : Members)
			{
				if (Member.Info.InterfaceInfo.SearchInfo.ClassDisplayName.ToString() != Group.DisplayName)
				{
					Group.DisplayName.Reset();
					break;
				}
			}

			const bool bBySuffix = Entry.Key.Get<4>() != 0;
			TArray<FName>& Discriminators = bBySuffix ? Group.Suffixes : Group.Variants;

			// A suffix group's variant is in its key, so every class in it shares one. Reported as the
			// single entry of the other list, so the caller reads a variant off the same field either
			// way rather than learning where each mode keeps it.
			if (bBySuffix)
			{
				Group.Variants.Add(Entry.Key.Get<2>());
			}

			const int32 Listed = CountToList(Members.Num(), MaxPerGroup);
			Group.TotalClasses = Members.Num();
			Discriminators.Reserve(Listed);
			for (int32 Index = 0; Index < Listed; ++Index)
			{
				Discriminators.Add(Members[Index].Discriminator);
			}

			Ranked.Add(FRankedGroup{ Members[0].Rank, MoveTemp(Group) });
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
			const int32 TierA = RankNamespace(A.Group.Namespace);
			const int32 TierB = RankNamespace(B.Group.Namespace);
			if (TierA != TierB)
			{
				return TierA < TierB;
			}
			if (A.Group.Name != B.Group.Name)
			{
				return A.Group.Name.LexicalLess(B.Group.Name);
			}
			if (A.Group.Namespace != B.Group.Namespace)
			{
				return A.Group.Namespace.LexicalLess(B.Group.Namespace);
			}
			if (A.Group.MajorVersion != B.Group.MajorVersion)
			{
				return A.Group.MajorVersion < B.Group.MajorVersion;
			}
			// The rest of the key. Two suffix groups of one node differ only by the variant they were
			// keyed on -- the crossfades' Audio and Float -- and a suffix group can otherwise share
			// everything above with a variant-grouped one. Both lists are non-empty by construction.
			if (A.Group.Variants[0] != B.Group.Variants[0])
			{
				return A.Group.Variants[0].LexicalLess(B.Group.Variants[0]);
			}
			return A.Group.Suffixes.IsEmpty() && !B.Group.Suffixes.IsEmpty();
		});

		TArray<FMetaSoundNodeClassGroup> Groups;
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
	static FMetaSoundNodeClassSearchResult MakeSearchResult(TArray<FMetaSoundNodeClassGroup>&& Ordered,
		int32 FirstResult, int32 MaxResults)
	{
		FMetaSoundNodeClassSearchResult Result;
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
	static bool MatchesDataTypeTerms(const FMetaSoundDataTypeInfo& Info, const TArray<FString>& Terms)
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

	// Unfiltered registry listing, cached to skip rebuilding it each call; filters are applied per
	// call. Value data only -- no UObject references, so this needs no GC root.
	static TArray<FMetaSoundClassInfo> NodeClassCache;
	static bool bNodeClassCacheValid = false;
}

UE::MetaSoundToolset::FMetaSoundNodeClassSearchResult UMetaSoundDiscoveryToolset::FindNodeClasses(
	const FString& Pattern,
	const TArray<FString>& Accepts,
	const TArray<FString>& Returns,
	bool bIncludeNonAddable,
	int32 MaxResults,
	int32 FirstResult,
	int32 MaxPerGroup,
	bool bRefresh)
{
	using namespace UE::MetaSoundToolset;
	using Metasound::Frontend::FMetaSoundClassInfo;

	if (bRefresh || !Private::bNodeClassCacheValid)
	{
		Private::NodeClassCache = Library::GetNodeClasses();
		Private::bNodeClassCacheValid = true;
	}

	const Private::FQuery Query = Private::MakeQuery(Pattern);

	// Both filters and the match run before grouping, so a group only ever lists variants that
	// survived them: asking for Audio inputs collapses Multiply to the variants taking one.
	TArray<Private::FRankedClass> Matched;
	Matched.Reserve(Private::NodeClassCache.Num());
	for (const FMetaSoundClassInfo& Info : Private::NodeClassCache)
	{
		if (!bIncludeNonAddable && !Private::IsAddableClassType(Info.ClassType))
		{
			continue;
		}
		if (!Private::MatchesTypeFilter(Info.InterfaceInfo.Inputs, Accepts))
		{
			continue;
		}
		if (!Private::MatchesTypeFilter(Info.InterfaceInfo.Outputs, Returns))
		{
			continue;
		}

		Private::FMatchRank Rank;
		if (!Private::MatchClass(Info, Query, Rank))
		{
			continue;
		}
		Matched.Add(Private::FRankedClass{ Rank, Info });
	}

	return Private::MakeSearchResult(
		Private::GroupMatches(MoveTemp(Matched), MaxPerGroup), FirstResult, MaxResults);
}

UE::MetaSoundToolset::FMetaSoundNodeInterface UMetaSoundDiscoveryToolset::DescribeNodeClass(
	const FString& Namespace, const FString& Name, const FString& Variant)
{
	using namespace UE::MetaSoundToolset;

	FMetasoundFrontendClassName ClassName;
	ClassName.Namespace = FName(*Namespace);
	ClassName.Name = FName(*Name);
	ClassName.Variant = FName(*Variant);

	EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
	FMetaSoundNodeInterface Interface = Library::GetNodeClassInterface(ClassName, Result);
	if (Result != EMetaSoundBuilderResult::Succeeded)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("No registered MetaSound class '%s.%s.%s'. Call FindNodeClasses to discover the exact ")
			TEXT("class triple."),
			*Namespace, *Name, *Variant));
		return FMetaSoundNodeInterface();
	}
	return Interface;
}

TArray<FMetasoundFrontendVersion> UMetaSoundDiscoveryToolset::FindInterfaces()
{
	return UE::MetaSoundToolset::Library::GetInterfaces();
}

TArray<UE::MetaSoundToolset::FMetaSoundDataTypeInfo> UMetaSoundDiscoveryToolset::FindDataTypes(
	const FString& Pattern)
{
	using namespace UE::MetaSoundToolset;

	const FString Lowered = Pattern.ToLower();

	TArray<FString> Terms;
	Lowered.ParseIntoArrayWS(Terms);

	TArray<FMetaSoundDataTypeInfo> All = Library::GetDataTypeInfos();
	TArray<FMetaSoundDataTypeInfo> Results;
	Results.Reserve(All.Num());
	for (FMetaSoundDataTypeInfo& Info : All)
	{
		if (Private::MatchesDataTypeTerms(Info, Terms))
		{
			Results.Add(MoveTemp(Info));
		}
	}

	// Exact name leads because terms match as substrings: without it "waveasset" buries the type
	// actually named among WaveAsset:Array and friends, in whatever order the registry held them.
	const FString ExactName = Lowered.TrimStartAndEnd();
	Results.Sort([&ExactName](const FMetaSoundDataTypeInfo& A, const FMetaSoundDataTypeInfo& B)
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
