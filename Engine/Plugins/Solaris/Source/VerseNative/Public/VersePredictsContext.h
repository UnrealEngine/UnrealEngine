// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Delegates/Delegate.h"

struct FVersePredictsNode
{
	static inline constexpr int32 InvalidID{-1};
	static inline constexpr int32 ServerID{0};

	static FVersePredictsNode Server() { return FVersePredictsNode{ServerID}; }

	int32 Value{InvalidID};

	FVersePredictsNode() = default;
	FVersePredictsNode(bool) = delete;

	explicit FVersePredictsNode(int32 InValue) : Value{InValue} {}
	operator int32() const { return Value; }

	bool operator==(const FVersePredictsNode&) const = default;
	bool IsValid() const { return Value >= 0; }
	bool IsServer() const { return FVersePredictsNode::IsServer(Value); }
	bool IsClient() const { return IsValid() && !IsServer(); }
	static bool IsServer(int32 Value) { return Value == ServerID; }
};
inline uint32 GetTypeHash(const FVersePredictsNode Node)
{
	const auto& [A] = Node;
	return GetTypeHash(A);
}

namespace verse
{

VERSENATIVE_API FVersePredictsNode& GetTLSPredictsClientContextNodeID();

class FScopedClientPredictsContext
{
public:
	VERSENATIVE_API explicit FScopedClientPredictsContext(FVersePredictsNode Node);
	VERSENATIVE_API ~FScopedClientPredictsContext();

	FScopedClientPredictsContext(const FScopedClientPredictsContext&) = delete;
	FScopedClientPredictsContext(FScopedClientPredictsContext&&) = delete;
	FScopedClientPredictsContext& operator=(const FScopedClientPredictsContext&) = delete;
	FScopedClientPredictsContext& operator=(FScopedClientPredictsContext&&) = delete;

private:
	struct FBudgetSave
	{
		double StartingTime = 0.0;
		double TotalOverheadTime = 0.0;
		float HangDetectionThresholdSeconds = 0.0f;
		int32 MaxLoopIterations = 0;
	};

	static FBudgetSave ApplyBudget();
	static void RestoreBudget(FBudgetSave& Saved);

	FVersePredictsNode PreviousPredictsClientNodeID;
	FBudgetSave BudgetSave;
	bool bEnteredTopLevel = false;
};

struct FPredictsContextDelegates
{
	static VERSENATIVE_API TDelegate<bool(const UObject*)> IsRunnable;
	static VERSENATIVE_API TMulticastDelegate<void()> OnTopLevelPredictsContextExited;
};

} // namespace verse
