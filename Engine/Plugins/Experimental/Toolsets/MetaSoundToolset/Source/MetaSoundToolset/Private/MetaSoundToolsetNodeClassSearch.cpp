// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaSoundToolsetNodeClassSearch.h"

#include "Containers/Ticker.h"
#include "MetasoundEditorNodeClassTypes.h"
#include "MetasoundEditorSubsystem.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::MetaSoundToolset::NodeClassSearch::Private
{
	/**
	 * Segment text, empty for none. "None" reads as a real name, and every variantless class would
	 * match "one".
	 */
	static FString SegmentName(const FName Segment)
	{
		return Segment.IsNone() ? FString() : Segment.ToString();
	}

	/** One matched class awaiting grouping. */
	struct FRankedClass
	{
		int32 SearchPosition = 0;
		FMetaSoundNodeClassInfo Info;

		/** Variant, or name suffix in a suffix group. Set at grouping. */
		FName Discriminator;
	};

	/** Classes to list. Caps only where the cap at least halves the list. */
	static int32 CountToList(int32 Total, int32 MaxPerGroup)
	{
		if (MaxPerGroup <= 0)
		{
			return Total;
		}

		// Not MaxPerGroup * 2, which a caller-supplied maximum can overflow.
		const int32 Excess = Total - MaxPerGroup;
		return Excess > MaxPerGroup ? MaxPerGroup : Total;
	}

	/** "Audio Mixer (Mono, 2)" -> "Audio Mixer", "(Mono, 2)". False without a " (...)" tail. */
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

	/** Group identity. */
	struct FGroupKey
	{
		FName Namespace;
		FName Name;

		/** Suffix groups only; variant groups collapse over it. */
		FName Variant;
		int32 MajorVersion = 0;

		/** Keeps a family's variant classes and suffix classes in separate groups. */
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
	 * One group per node, best first.
	 *
	 * Variant is a data-type or channel discriminator, so classes sharing namespace and name are one
	 * node. Namespace stays in the key: UE.Multiply and Experimental.Multiply are different
	 * implementations. Major stays so a group's version holds for all its classes.
	 *
	 * Nodes generated per channel or input count say so in the name, so they group on its prefix and
	 * list suffixes. Their variant joins the key, giving the crossfades one group per type. Keying
	 * every group on variant would split the wave players per channel configuration.
	 */
	static TArray<FMetaSoundNodeClassGroup> GroupMatches(TArray<FRankedClass>&& Matched,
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
			Key.MajorVersion = Match.Info.MajorVersion;
			Key.bBySuffix = bBySuffix;
			Grouped.FindOrAdd(Key).Add(MoveTemp(Match));
		}

		struct FRankedGroup
		{
			int32 SearchPosition = 0;
			FGroupKey Key;
			FMetaSoundNodeClassGroup Group;
		};

		TArray<FRankedGroup> Ranked;
		Ranked.Reserve(Grouped.Num());
		for (TPair<FGroupKey, TArray<FRankedClass>>& Entry : Grouped)
		{
			TArray<FRankedClass>& Members = Entry.Value;
			Members.Sort([](const FRankedClass& A, const FRankedClass& B) { return A.SearchPosition < B.SearchPosition; });

			// Siblings' descriptions differ only by restating the variant name.
			const FMetaSoundNodeClassInfo& Best = Members[0].Info;

			FMetaSoundNodeClassGroup Group;
			Group.Namespace = SegmentName(Entry.Key.Namespace);
			Group.Name = SegmentName(Entry.Key.Name);
			Group.MajorVersion = Entry.Key.MajorVersion;
			Group.MinorVersion = Best.MinorVersion;
			Group.Description = Best.Description;
			Group.Category = Best.Category;

			// Only where all agree: the mixers' best is "Mono Mixer (2)", wrong for the Stereo half.
			Group.DisplayName = Best.DisplayName;
			for (const FRankedClass& Member : Members)
			{
				if (Member.Info.DisplayName != Group.DisplayName)
				{
					Group.DisplayName.Reset();
					break;
				}
			}

			TArray<FString>& Discriminators =
				Entry.Key.bBySuffix ? Group.Suffixes : Group.Variants;

			// Shared by a suffix group's classes. Reported so the variant always reads off one field.
			if (Entry.Key.bBySuffix)
			{
				Group.Variants.Add(SegmentName(Entry.Key.Variant));
			}

			const int32 Listed = CountToList(Members.Num(), MaxPerGroup);
			Group.TotalClasses = Members.Num();
			Discriminators.Reserve(Listed);
			Group.ClassNames.Reserve(Listed);
			for (int32 Index = 0; Index < Listed; ++Index)
			{
				Discriminators.Add(SegmentName(Members[Index].Discriminator));
				Group.ClassNames.Add(Members[Index].Info.ClassName);
			}

			Ranked.Add(FRankedGroup{ Members[0].SearchPosition, Entry.Key, MoveTemp(Group) });
		}

		Ranked.Sort([](const FRankedGroup& A, const FRankedGroup& B) { return A.SearchPosition < B.SearchPosition; });

		TArray<FMetaSoundNodeClassGroup> Groups;
		Groups.Reserve(Ranked.Num());
		for (FRankedGroup& Entry : Ranked)
		{
			Groups.Add(MoveTemp(Entry.Group));
		}
		return Groups;
	}

	/**
	 * One page of the ordered groups. MaxResults <= 0 returns all from FirstResult on.
	 *
	 * Total read separately: reading Num() while another argument moves the array is unsequenced.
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

	static FMetaSoundNodeClassSearchResult GroupAndPage(TArray<FMetaSoundNodeClassInfo>&& Ranked, const FSearchArgs& Args)
	{
		TArray<FRankedClass> Matched;
		Matched.Reserve(Ranked.Num());
		for (int32 Index = 0; Index < Ranked.Num(); ++Index)
		{
			Matched.Add(FRankedClass{ Index, MoveTemp(Ranked[Index]) });
		}
		return MakeSearchResult(GroupMatches(MoveTemp(Matched), Args.MaxPerGroup), Args.FirstResult, Args.MaxResults);
	}

	class FNodeClassSearch : public TSharedFromThis<FNodeClassSearch>
	{
	public:
		FNodeClassSearch(FSearchArgs&& InArgs, UMetaSoundNodeClassListAsyncResult* InListing)
			: Args(MoveTemp(InArgs))
			, Listing(InListing)
			, Result(NewObject<UMetaSoundNodeClassSearchAsyncResult>())
		{
		}

		static UMetaSoundNodeClassSearchAsyncResult* Start(FSearchArgs&& Args)
		{
			UMetaSoundNodeClassListAsyncResult* Listing = UMetaSoundEditorSubsystem::FindNodeClasses(
				Args.Pattern, Args.Inputs, Args.Outputs, Args.bIncludeNonAddable);
			if (Listing->bIsComplete)
			{
				UMetaSoundNodeClassSearchAsyncResult* Ready = NewObject<UMetaSoundNodeClassSearchAsyncResult>();
				Complete(*Listing, Args, *Ready);
				return Ready;
			}
			return MakeShared<FNodeClassSearch>(MoveTemp(Args), Listing)->Begin().Get();
		}

	private:
		static void Complete(UMetaSoundNodeClassListAsyncResult& CompletedListing, const FSearchArgs& SearchArgs,
			UMetaSoundNodeClassSearchAsyncResult& Search)
		{
			if (!CompletedListing.Error.IsEmpty())
			{
				Search.SetError(CompletedListing.Error);
				return;
			}
			Search.SetValue(GroupAndPage(MoveTemp(CompletedListing.Value), SearchArgs));
		}

		TStrongObjectPtr<UMetaSoundNodeClassSearchAsyncResult> Begin()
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
			// Resolved even when canceled; nothing else will.
			if (Result->IsCanceled())
			{
				Result->SetError(TEXT("Canceled."));
				return false;
			}
			if (!Listing->bIsComplete)
			{
				return true;
			}
			Complete(*Listing, Args, *Result);
			return false;
		}

		FSearchArgs Args;
		TStrongObjectPtr<UMetaSoundNodeClassListAsyncResult> Listing;
		TStrongObjectPtr<UMetaSoundNodeClassSearchAsyncResult> Result;
	};
}

UMetaSoundNodeClassSearchAsyncResult* UE::MetaSoundToolset::NodeClassSearch::StartSearch(FSearchArgs&& Args)
{
	return Private::FNodeClassSearch::Start(MoveTemp(Args));
}
