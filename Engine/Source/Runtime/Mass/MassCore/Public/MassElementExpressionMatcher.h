// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/ConvertibleTo.h"
#include "CoreTypes.h"
#include "MassElementExpression.h"

namespace UE::Mass
{

		/**
		 * Concept for expression traversal result types. TResult must support:
		 *   operator!   — NOT negation (e.g. bool !, or zero-mask + flip-matched)
		 *   operator&&  — AND combination (e.g. bool &&, or mask-union-on-both-match)
		 *   operator||  — OR combination  (e.g. bool ||, or mask-union-on-either-match)
		 *   static_cast<bool> — truthiness check for short-circuit decisions
		 * For bool all of these are the built-in operators with no overhead.
		 */
		template<typename TResult>
		concept CMassExpressionResult = requires(TResult Left, TResult Right)
			{
				{ !Left } -> CConvertibleTo<TResult>;
				{ Left && Right } -> CConvertibleTo<TResult>;
				{ Left || Right } -> CConvertibleTo<TResult>;
				static_cast<bool>(Left);
			};
			
	/**
	 * Core expression traversal. Walks the token stream calling
	 * ElementCheckCallback(Element, ElementIndex) for each leaf position.
	 * ElementCheckCallback receives the FElementBase reference and its index, and returns
	 * true if that element matches.
	 * Handles And/Or, Not negation, and scope grouping.
	 * An empty expression (no elements) always returns true.
	 */
	template<CMassExpression TExpression, typename FElementCheckCallback>
		requires requires(FElementCheckCallback Callback, const TExpression& Expr, int32 Index)
		{
			{ Callback(Expr.GetElement(Index), Index) } -> CConvertibleTo<bool>;
		}
	bool TraverseExpression(const TExpression& Expression, FElementCheckCallback&& ElementCheckCallback);

	/** Controls which matching branches contribute element bits in MatchExpressionWithMask. */
	enum class EMassExpressionContributionMode : uint8
	{
		/** First matching OR branch contributes its elements; remaining branches are skipped. */
		Greedy,
		/** All matching OR branches contribute their elements (union of masks). */
		Inclusive,
	};

	/**
	 * Result of a bitmask expression match. Bit i is set when element i positively
	 * contributed to the overall match. NOT-prefixed elements never set their bit.
	 * Satisfies CMassExpressionResult — operators define AND/OR/NOT combination semantics.
	 */
	struct FMassExpressionBitmaskResult
	{
		uint64 ContributingMask = 0;
		bool bMatched = false;

		explicit operator bool() const;
	};

	FMassExpressionBitmaskResult operator!(FMassExpressionBitmaskResult Value);
	FMassExpressionBitmaskResult operator&&(FMassExpressionBitmaskResult Left, FMassExpressionBitmaskResult Right);
	FMassExpressionBitmaskResult operator||(FMassExpressionBitmaskResult Left, FMassExpressionBitmaskResult Right);

	/**
	 * Concept for element check callbacks used by expression traversal.
	 * The callback must accept (const ElementBase&, int32 ElementIndex) and return
	 * something convertible to TResult.
	 */
	template<typename FCallback, typename TExpression, typename TResult>
	concept CMassExpressionElementCallback = requires(FCallback Callback, const TExpression & Expr, int32 Index)
	{
		{ Callback(Expr.GetElement(Index), Index) } -> CConvertibleTo<TResult>;
	};

	/**
	 * Matches Expression against an element set and returns which elements positively contributed.
	 * ElementCheckCallback(Element, ElementIndex) returns true when the element matches.
	 *
	 * AND:  both operands always evaluated; mask is the union of both masks when both match, 0 otherwise.
	 * OR:   Greedy stops at the first matching branch (short-circuit); Inclusive unions all matching branches.
	 * NOT:  always contributes 0 to the mask regardless of outcome.
	 *
	 * An empty expression returns {0, true}.
	 */
	template<CMassExpression TExpression, typename FElementCheckCallback>
		requires CMassExpressionElementCallback<FElementCheckCallback, TExpression, FMassExpressionBitmaskResult>
	FMassExpressionBitmaskResult MatchExpressionWithMask(
		const TExpression& Expression, FElementCheckCallback&& ElementCheckCallback, EMassExpressionContributionMode ContributionMode);

	/**
	 * Computes the minimum number of positive (non-negated) elements that must be satisfied
	 * for Expression to match. Inspects the token structure only — elements are not evaluated.
	 *
	 * AND operands sum their minimums. OR operands take the minimum of both sides.
	 * NOT (single element or scoped) contributes 0. An empty expression returns 0.
	 */
	template<CMassExpression TExpression>
	uint8 ComputeExpressionMinPositive(const TExpression& Expression);

	/**
	 * Evaluates a compiled expression against a match context.
	 * Each element in the expression is tested using FElementBase::Match.
	 * An empty expression always returns true.
	 */
	template<
		typename CompileArguments = FMassNoCompileArguments, 
		typename MatchArguments = FMassNoMatchArguments, 
		CMassExpressionStreamType StreamArguments = FMassExpressionStream, 
		typename Instance = FMassEntityHandle>
	struct TMassElementExpressionMatcher
	{
		using FDomain = TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>;
		using FExpression = typename FDomain::FExpression;

		/**
		 * Evaluates Expression against Context by calling FElementBase::Match on each element.
		 * An empty expression (no elements) always returns true.
		 */
		static bool Match(const FExpression& Expression, MatchArguments& Context);
	};

	/** Default matcher for domains with no compile-time or match-time context. */
	using TMassDefaultExpressionMatcher = TMassElementExpressionMatcher<>;

	/**
	 * Stateful per-instance expression matcher for batch evaluation. Caches element results
	 * that are invariant across instances from the bound match arguments. Call
	 * ResetMatchArguments() to rebuild the cache when the match arguments change.
	 */
	template<
		typename CompileArguments = FMassNoCompileArguments, 
		typename MatchArguments = FMassNoMatchArguments, 
		CMassExpressionStreamType StreamArguments = FMassExpressionStream, 
		typename Instance = FMassEntityHandle>
	struct TMassInstanceExpressionMatcher
	{
		using FDomain = TMassExpressionDomain<CompileArguments, MatchArguments, StreamArguments, Instance>;
		using FExpression = typename FDomain::FExpression;

		/**
		 * Binds Expression and Args, then evaluates and caches all archetype-only element results.
		 * The caller must keep InExpression alive for the entire lifetime of this matcher — it is stored
		 * by pointer, not by value. Destroying or move-assigning the expression while a matcher is live
		 * produces a dangling pointer and undefined behavior.
		 */
		TMassInstanceExpressionMatcher(const FExpression& InExpression, MatchArguments& InArgs);

		/**
		 * Rebinds to a new set of match arguments and rebuilds the cache.
		 */
		void ResetMatchArguments(MatchArguments& NewArgs);

		/**
		 * Evaluates the expression for one instance. The cache is used to prevent re-evaluating data
		 * that is not dependent on the instance.
		 */
		bool Match(Instance InInstance);

		/**
		 * Evaluates the expression for a batch of instances, writing results as a pass mask:
		 * bit i = 1 means instance i passed, bit i = 0 means it failed.
		 * When no narrowing elements are present all bits are set (all pass) with no element evaluation.
		 */
		void BatchMatchInstances(FMassExpressionMask& PassMask, TConstArrayView<Instance> Instances);

		/**
		 * FMemStack overload: writes results directly into PassMask without an internal heap copy.
		 * PassMask must be pre-allocated to Instances.Num() bits by the caller under an active FMemMark
		 * before this call — use SetNumUninitialized(Instances.Num()) since bit values are irrelevant.
		 */
		void BatchMatchInstances(FMassExpressionFrameMask& PassMask, TConstArrayView<Instance> Instances);

		/**
		 * True when the last cache build determined that Match() will always reach a narrowing
		 * element before a result is decided. False means the expression is fully determined by
		 * pure-archetype elements — callers may skip per-row filtering for the whole archetype.
		 */
		bool IsNarrowingRequired() const;

	private:
		const FExpression* BoundExpression = nullptr;
		MatchArguments* BoundArgs = nullptr;
		/** Bit i set when invariant element i matched when the cache was last built. Per-instance element bits are always zero. */
		uint64 CachedInvariantResults = 0;
		/** Bit i set when pure-archetype scope i evaluated to true during the last cache build. */
		uint64 CachedScopeResults = 0;
		bool bMatchUsesNarrowingElements = false;

		void RebuildCache();
		bool SupportsNarrowing(int32 Index) const;
		bool CachedResultFor(int32 Index) const;
		bool IsPureArchetypeScope(int32 ScopeIndex) const;
	};

	/** Default per-instance matcher for domains with no compile-time or match-time context. */
	using TMassDefaultInstanceExpressionMatcher = TMassInstanceExpressionMatcher<>;

	/**
	 * Convenience function that deduces CompileArguments and MatchArguments directly from
	 * the expression type, so callers don't need to name the domain explicitly.
	 *
	 * Requires FExpression::FCompileArguments and FExpression::FMatchArguments, which
	 * TMassExpressionDomain::FExpression exposes as associated type aliases.
	 */
	template<typename TExpression>
	bool MatchExpression(const TExpression& Expression, typename TExpression::FMatchArguments& Context);

	/**
	 * No-context overload for domains where MatchArguments is FMassNoMatchArguments.
	 * Allows calling MatchExpression(Expression) without supplying a context object.
	 */
	template<typename TExpression> requires std::is_same_v<typename TExpression::FMatchArguments, FMassNoMatchArguments>
	bool MatchExpression(const TExpression& Expression);

	/**
	 * Evaluates Expression against Context for each instance in one call, writing pass/fail
	 * results into Results (bit i=1 = passed, bit i=0 = failed). Intended for one-shot use
	 * where the expression is evaluated against a single set of instances. When the same
	 * expression is evaluated across multiple chunks, construct TMassInstanceExpressionMatcher
	 * directly to avoid rebuilding the archetype-level cache on every call.
	 */
	template<typename TExpression>
	void BatchMatchInstances(FMassExpressionMask& Results, const TExpression& Expression, typename TExpression::FMatchArguments& Context, 
		TConstArrayView<typename TExpression::FInstance> Instances);

} // namespace UE::Mass

#include "MassElementExpressionMatcher.inl"
