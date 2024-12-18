// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeStatePath.h"

#include "StateTree.h"
#include "StateTreeTypes.h"

namespace UE::StateTree
{
	const FActiveFrameId FActiveFrameId::Invalid = FActiveFrameId();
	const FActiveStateId FActiveStateId::Invalid = FActiveStateId();

	FActiveStatePath::FActiveStatePath(TNotNull<const UStateTree*> InStateTree, const TArrayView<const FElement> InElements)
		: StateTree(InStateTree)
		, States(InElements)
	{
#if WITH_STATETREE_DEBUG
		bool bIsValid = true;
		for (const FElement& Element : InElements)
		{
			if (!Element.GetHandle().IsValid() || Element.GetHandle().IsCompletionState())
			{
				bIsValid = false;
				break;
			}
		}
		checkf(bIsValid, TEXT("Contains an invalid handle."));
#endif
	}

	FActiveStatePath::FActiveStatePath(TNotNull<const UStateTree*> InStateTree, TArray<FElement> InElements)
		: StateTree(InStateTree)
		, States(MoveTemp(InElements))
	{
#if WITH_STATETREE_DEBUG
		bool bIsValid = true;
		for (const FElement& Element : InElements)
		{
			if (!Element.GetHandle().IsValid() || Element.GetHandle().IsCompletionState())
			{
				bIsValid = false;
				break;
			}
		}
		checkf(bIsValid, TEXT("Contains an invalid handle."));
#endif
	}

	bool FActiveStatePath::Matches(const FActiveStatePath& Other) const
	{
		return States.Num() == Other.States.Num() && Intersect(Other).Num() == States.Num();
	}

	bool FActiveStatePath::Matches(FElement Other) const
	{
		return States.Num() > 0 && States.Last() == Other;
	}
	
	bool FActiveStatePath::Matches(FActiveStateId Other) const
	{
		return States.Num() > 0 && States.Last().GetActiveStateId() == Other;
	}

	const TArrayView<const FActiveStatePath::FElement> FActiveStatePath::Intersect(const FActiveStatePath& Other) const
	{
		// If the id is the same, then are equal.
		if (States.Num() == Other.States.Num()
			&& States.Num() > 0
			&& States.Last() == Other.States.Last())
		{
			return States;
		}

		int32 MatchIndex = 0;
		const int32 MinNum = FMath::Min(States.Num(), Other.States.Num());
		for (MatchIndex = 0; MatchIndex < MinNum; ++MatchIndex)
		{
			if (States[MatchIndex] != Other.States[MatchIndex])
			{
				break;
			}
		}
		return MakeConstArrayView(States.GetData(), MatchIndex);
	}

	bool FActiveStatePath::StartsWith(const FActiveStatePath& Other) const
	{
		// No need to check all the element. If the first and last match then they all matches.
		return Other.States.Num() > 0 ? Contains(Other.States.Last()) && States[0] == Other.States[0] : false;
	}

	bool FActiveStatePath::Contains(FElement Other) const
	{
		for (int32 Index = States.Num() - 1; Index >= 0; --Index)
		{
			if (States[Index] == Other)
			{
				return true;
			}
		}
		return false;
	}

	bool FActiveStatePath::Contains(FActiveStateId Other) const
	{
		if (Other.IsValid())
		{
			for (int32 Index = States.Num() - 1; Index >= 0; --Index)
			{
				if (States[Index].GetActiveStateId() == Other)
				{
					return true;
				}
			}
		}
		return false;
	}

	TValueOrError<FString, void> FActiveStatePath::Describe() const
	{
		const UStateTree* CurrentTree = StateTree.Get();
		if (CurrentTree == nullptr)
		{
			return MakeError();
		}

		TStringBuilder<256> Builder;
		bool bNewTree = true;
		for (const FElement& Element : States)
		{
			if (!Element.GetHandle().IsValid() || Element.GetHandle().IsCompletionState())
			{
				return MakeError();
			}

			{
				if (Builder.Len() > 0)
				{
					Builder << TEXT("; ");
				}
				if (bNewTree)
				{
					Builder << TEXT('{');
					CurrentTree->GetPathName(nullptr, Builder);
					Builder << TEXT('}');
					bNewTree = false;
				}

				if (CurrentTree->GetStates().IsValidIndex(Element.GetHandle().Index))
				{
					return MakeError();
				}

				const FCompactStateTreeState& State = CurrentTree->GetStates()[Element.GetHandle().Index];
				Builder << State.Name;
				Builder << TEXT('(');
				Builder << Element.GetHandle().Index;
				Builder << TEXT(')');

				if (State.Type == EStateTreeStateType::LinkedAsset)
				{
					CurrentTree = State.LinkedAsset;
					if (CurrentTree == nullptr)
					{
						return MakeError();
					}
				}
			}
		}
		return MakeValue(Builder.ToString());
	}

}