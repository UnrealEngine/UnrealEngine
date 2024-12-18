// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Misc/NotNull.h"
#include "StateTreeTypes.h"

class UStateTree;
struct FStateTreeExecutionFrame;

namespace UE::StateTree
{
	/** A unique id for FStateTreeExecutionFrame. */
	struct FActiveFrameId
	{
	private:
		static constexpr uint32 InvalidValue = 0;

	public:
		static const FActiveFrameId Invalid;

		explicit FActiveFrameId() = default;		
		explicit FActiveFrameId(uint32 NewId)
			: Value(NewId)
		{
			check(NewId != InvalidValue);
		}

		[[nodiscard]] bool operator==(const FActiveFrameId&) const = default;
		[[nodiscard]] bool operator!=(const FActiveFrameId&) const = default;

		[[nodiscard]] bool IsValid() const
		{
			return Value != InvalidValue;
		}
		
	private:
		uint32 Value = InvalidValue;
	};
	
	/** A unique id for FStateTreeActiveStates state. */
	struct FActiveStateId
	{
	private:
		static constexpr uint32 InvalidValue = 0;

	public:
		static const FActiveStateId Invalid;

		explicit FActiveStateId() = default;
		explicit FActiveStateId(uint32 NewId)
			: Value(NewId)
		{
			check(NewId != InvalidValue);
		}
		
		[[nodiscard]] bool operator==(const FActiveStateId&) const = default;
		[[nodiscard]] bool operator!=(const FActiveStateId&) const = default;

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
	class STATETREEMODULE_API FActiveStatePath
	{
	public:
		/** An state entry in the state path. */
		struct FElement
		{
			explicit FElement(FStateTreeStateHandle InHandle, FActiveStateId InStateId)
				: ActiveStateId(InStateId)
				, TreeStateIndex(InHandle)
			{}

			[[nodiscard]] bool operator==(const FElement&) const = default;
			[[nodiscard]] bool operator!=(const FElement&) const = default;

			[[nodiscard]] bool IsValid() const
			{
				return TreeStateIndex.IsValid();
			}

			[[nodiscard]] FActiveStateId GetActiveStateId() const
			{
				return ActiveStateId;
			}

			[[nodiscard]] FStateTreeStateHandle GetHandle() const
			{
				return TreeStateIndex;
			}

		private:
			/** The unique id of the state for this instance. */
			FActiveStateId ActiveStateId;
			/** The index of the state inside the state tree asset. */
			FStateTreeStateHandle TreeStateIndex;
		};

	public:
		explicit FActiveStatePath() = default;
		explicit FActiveStatePath(TNotNull<const UStateTree*> InStateTree, const TArrayView<const FElement> InElements);
		explicit FActiveStatePath(TNotNull<const UStateTree*> InStateTree, TArray<FElement> InElements);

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
		[[nodiscard]] bool Matches(const FActiveStatePath& Other) const;

		/** @return true if the last element in the path matches. */
		[[nodiscard]] bool Matches(FElement Other) const;

		/** @return true if the last element in the path matches. */
		[[nodiscard]] bool Matches(FActiveStateId Other) const;

		/** @return the path where the 2 paths intersect. */
		[[nodiscard]] const TArrayView<const FElement> Intersect(const FActiveStatePath& Other) const;

		/** @return the path that is not in the other path. */
		[[nodiscard]] const TArrayView<const FElement> Difference(const FActiveStatePath& Other) const;

		/** @return true if this path starts with and contains the other path. */
		[[nodiscard]] bool StartsWith(const FActiveStatePath& Other) const;

		/** @return true if this path contains anywhere the other element. */
		[[nodiscard]] bool Contains(FElement Other) const;

		/** @return true if this path contains anywhere the other element. */
		[[nodiscard]] bool Contains(FActiveStateId Other) const;

		/** @return debugging information about the path. */
		[[nodiscard]] TValueOrError<FString, void> Describe() const;

	private:
		TWeakObjectPtr<const UStateTree> StateTree;
		TArray<FElement> States;
	};
}
