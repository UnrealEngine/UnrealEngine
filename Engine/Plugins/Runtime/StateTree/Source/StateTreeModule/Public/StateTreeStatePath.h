// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Misc/NotNull.h"
#include "StateTreeTypes.h"

#define UE_API STATETREEMODULE_API

class UStateTree;
struct FStateTreeExecutionFrame;

namespace UE::StateTree
{
	/** A unique ID for FStateTreeExecutionFrame. */
	struct FActiveFrameID
	{
	private:
		static constexpr uint32 InvalidValue = 0;

	public:
		static const FActiveFrameID Invalid;

		explicit FActiveFrameID() = default;
		explicit FActiveFrameID(uint32 NewID)
			: Value(NewID)
		{
			check(NewID != InvalidValue);
		}

		[[nodiscard]] bool operator==(const FActiveFrameID&) const = default;
		[[nodiscard]] bool operator!=(const FActiveFrameID&) const = default;

		[[nodiscard]] bool IsValid() const
		{
			return Value != InvalidValue;
		}
		
	private:
		uint32 Value = InvalidValue;
	};
	
	/** A unique ID for FStateTreeActiveStates state. */
	struct FActiveStateID
	{
	private:
		static constexpr uint32 InvalidValue = 0;

	public:
		static const FActiveStateID Invalid;

		explicit FActiveStateID() = default;
		explicit FActiveStateID(uint32 NewID)
			: Value(NewID)
		{
			check(NewID != InvalidValue);
		}
		
		[[nodiscard]] bool operator==(const FActiveStateID&) const = default;
		[[nodiscard]] bool operator!=(const FActiveStateID&) const = default;

		[[nodiscard]] bool IsValid() const
		{
			return Value != InvalidValue;
		}
	
	private:
		uint32 Value = InvalidValue;
	};

	/**
	 * Describe the state list used to get to a specific state.
	 * Since a state can be a subtree and can be linked to other states, the path to activate the subtree can be different.
	 * A state can enter, then exit, then reenter. It is considered the same state path but not the same unique state path.
	 * For a tree like
	 * RootA(0)
	 *   StateA(1)
	 *   StateB(2)
	 *     LinkedStateA(3)
	 *   StateC(4)
	 *     LinkedStateA(5)
	 * SubTreeA(6)
	 *   StateD(7)
	 * The path to get to StateD can be RootA.StateB.LinkedStateA.SubTreeA.StateD(0.2.3.6.7)
	 */
	class FActiveStatePath
	{
	public:
		/** An state entry in the state path. */
		struct FElement
		{
			explicit FElement(FStateTreeStateHandle InHandle, FActiveStateID InStateID)
				: ActiveStateID(InStateID)
				, TreeStateIndex(InHandle)
			{}

			[[nodiscard]] bool operator==(const FElement&) const = default;
			[[nodiscard]] bool operator!=(const FElement&) const = default;

			[[nodiscard]] bool IsValid() const
			{
				return TreeStateIndex.IsValid();
			}

			[[nodiscard]] FActiveStateID GetActiveStateID() const
			{
				return ActiveStateID;
			}

			[[nodiscard]] FStateTreeStateHandle GetHandle() const
			{
				return TreeStateIndex;
			}

		private:
			/** The unique ID of the state for this instance. */
			FActiveStateID ActiveStateID;
			/** The index of the state inside the state tree asset. */
			FStateTreeStateHandle TreeStateIndex;
		};

	public:
		explicit FActiveStatePath() = default;
		UE_API explicit FActiveStatePath(TNotNull<const UStateTree*> InStateTree, const TArrayView<const FElement> InElements);
		UE_API explicit FActiveStatePath(TNotNull<const UStateTree*> InStateTree, TArray<FElement> InElements);

		/** @return the number of elements in the path. */
		[[nodiscard]] int32 Num() const
		{
			return States.Num();
		}

		/** @return a view of the states in the path. */
		[[nodiscard]] const TArrayView<const FElement> GetView() const
		{
			return States;
		}

		/** @return true if both paths match exactly. */
		[[nodiscard]] UE_API bool Matches(const FActiveStatePath& Other) const;

		/** @return true if the last element in the path matches. */
		[[nodiscard]] UE_API bool Matches(FElement Other) const;

		/** @return true if the last element in the path matches. */
		[[nodiscard]] UE_API bool Matches(FActiveStateID Other) const;

		/** @return the path where the 2 paths intersect. */
		[[nodiscard]] UE_API const TArrayView<const FElement> Intersect(const FActiveStatePath& Other) const;

		/** @return the path that is not in the other path. */
		[[nodiscard]] UE_API const TArrayView<const FElement> Difference(const FActiveStatePath& Other) const;

		/** @return true if this path starts with and contains the other path. */
		[[nodiscard]] UE_API bool StartsWith(const FActiveStatePath& Other) const;

		/** @return true if this path contains anywhere the other element. */
		[[nodiscard]] UE_API bool Contains(FElement Other) const;

		/** @return true if this path contains anywhere the other element. */
		[[nodiscard]] UE_API bool Contains(FActiveStateID Other) const;

		/** @return debugging information about the path. */
		[[nodiscard]] UE_API TValueOrError<FString, void> Describe() const;

	private:
		TWeakObjectPtr<const UStateTree> StateTree;
		TArray<FElement> States;
	};
}

#undef UE_API
