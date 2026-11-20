// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Delegates/Delegate.h"

class UWorld;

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

class FContentScopeGuard;

VERSENATIVE_API FVersePredictsNode& GetTLSPredictsClientContextNodeID();

/** Whether this thread is inside the server's run of a <predicts> handler (FScopedServerPredictsContext). */
VERSENATIVE_API bool IsInServerPredictsContext();

/**
 * Brackets the server's invocation of a <predicts> handler,
 * so native code the handler reaches can tell a predicted write from any other server write:
 * a transform written inside one travels with the frame's <predicts> payload (transform_component).
 * Brackets nest.
 * bEnter false brackets nothing.
 */
class FScopedServerPredictsContext
{
public:
	VERSENATIVE_API explicit FScopedServerPredictsContext(bool bEnter);
	VERSENATIVE_API ~FScopedServerPredictsContext();

	FScopedServerPredictsContext(const FScopedServerPredictsContext&) = delete;
	FScopedServerPredictsContext(FScopedServerPredictsContext&&) = delete;
	FScopedServerPredictsContext& operator=(const FScopedServerPredictsContext&) = delete;
	FScopedServerPredictsContext& operator=(FScopedServerPredictsContext&&) = delete;

private:
	bool bEntered = false;
};

class FScopedClientPredictsContext
{
public:
	// The content guard outlives this context so budget restoration precedes its exit-time check.
	VERSENATIVE_API explicit FScopedClientPredictsContext(FVersePredictsNode Node, FContentScopeGuard& ContentScopeGuard);
	VERSENATIVE_API ~FScopedClientPredictsContext();

	FScopedClientPredictsContext(const FScopedClientPredictsContext&) = delete;
	FScopedClientPredictsContext(FScopedClientPredictsContext&&) = delete;
	FScopedClientPredictsContext& operator=(const FScopedClientPredictsContext&) = delete;
	FScopedClientPredictsContext& operator=(FScopedClientPredictsContext&&) = delete;

	bool CanExecute() const { return bCanExecute; }

private:
	struct FBudgetSave
	{
		double StartingTime = 0.0;
		double TotalOverheadTime = 0.0;
		float HangDetectionThresholdSeconds = 0.0f;
		int32 MaxLoopIterations = 0;
		bool bRaiseRuntimeErrorOnExecutionTimeLimit = false;
	};

	static FBudgetSave ApplyBudget(double RemainingBudgetSeconds);
	static double RestoreBudget(FBudgetSave& Saved);

	FVersePredictsNode PreviousPredictsClientNodeID;
	FBudgetSave BudgetSave;
	bool bEnteredTopLevel = false;
	bool bCanExecute = true;
};

/** A client's circuit breaker as read now, for the systems that share its per-tick budget; reading it changes nothing. */
struct FClientCircuitBreakerState
{
	/** Verse.Predicts.ClientPerTickBudgetSeconds, what this tick has spent of it, and what is left: 0 once tripped or once a call aborted this tick. */
	double BudgetSeconds = 0.0;
	double SpentSeconds = 0.0;
	double RemainingSeconds = 0.0;
	/** The abort bucket leaked to now, the level that trips it (Verse.Predicts.CircuitBreakerCapacity) and its leak per second. */
	double Level = 0.0;
	double Capacity = 0.0;
	double LeakRate = 0.0;
	bool bAbortedThisFrame = false;
	bool bTripped = false;
};

struct FPredictsContextDelegates
{
	static VERSENATIVE_API TDelegate<bool(const UObject*)> IsRunnable;
	static VERSENATIVE_API TDelegate<double(FVersePredictsNode)> GetClientExecutionTimeRemaining;
	static VERSENATIVE_API TDelegate<void(FVersePredictsNode, double)> EndClientExecution;
	static VERSENATIVE_API TDelegate<bool(const UWorld*)> IsClientCircuitBreakerTripped;
	static VERSENATIVE_API TMulticastDelegate<void(const UWorld*)> OnClientCircuitBreakerChanged;
	/** The circuit breaker of the client bound to World; false with no such client (a server, a world without predicts). */
	static VERSENATIVE_API TDelegate<bool(const UWorld*, FClientCircuitBreakerState&)> GetClientCircuitBreakerState;
	static VERSENATIVE_API TMulticastDelegate<void()> OnTopLevelPredictsContextExited;
};

} // namespace verse
