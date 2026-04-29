// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Materials/MaterialIRCommon.h"
#include "Materials/MaterialInsights.h"

#if WITH_EDITOR

class UMaterialExpression;

namespace MIR
{

// Translator-internal helper that gathers editor-facing metadata while MIR is being built.
// The metadata feeds the material editor's debugging and UI surfaces: things like accurate
// per-edge type information for semantic wire coloring, the origin expression and subgraph
// context behind each emitted value (used to display semantic info on expressions and to
// trace values back through nested function calls), and so on.
//
// The design is event-driven: the translator calls OnXXX hooks as semantic events occur
// (a subgraph scope is opened, translation enters an expression, a value is emitted, an
// edge is connected) and this builder records them into the target FMaterialInsights,
// interning and deduplicating along the way. This keeps editor-only bookkeeping out of
// the hot translation paths.
struct FMaterialIRMetadataBuilder
{
	// Connects this instance to the target insights. Passing nullptr disables recording.
	void Setup(FMaterialInsights* InInsights);

	// Whether recording is active.
	bool IsActive() const { return Insights != nullptr; }

	// Access to the connected insights, or nullptr when recording is disabled.
	FMaterialInsights* GetInsights() const { return Insights; }

	// A new subgraph scope has been created. ContextKey identifies the scope for later
	// OnEnteredExpression calls. A null SubgraphExpression creates a transparent scope.
	void OnSubgraphContextCreated(const void* ContextKey, const void* ParentContextKey, const UMaterialExpression* SubgraphExpression);

	// Translation has entered a new scope. Subsequent OnValueEmitted calls attribute to
	// this (OriginExpression, Context) pair until the next OnEnteredExpression. A null
	// OriginExpression denotes values synthesized by the translator itself.
	void OnEnteredExpression(UMaterialExpression* OriginExpression, const void* ContextKey);

	// A new MIR value was emitted in the current scope.
	void OnValueEmitted(const MIR::FValue* NewValue);

	// An expression-input edge should be recorded in the connection insights.
	void OnConnection(const UObject* InputObject, int32 InputIndex, const UMaterialExpression* OutputExpression, int32 OutputIndex, MIR::FType Type);

	/* Internal */

	struct FValueOriginInsightKeyFuncs : DefaultKeyFuncs<const FMaterialInsights::FValueOriginInsight*>
	{
		static bool Matches(KeyInitType A, KeyInitType B);
		static uint32 GetKeyHash(KeyInitType Key);
	};

	struct FValueContextInsightKeyFuncs : DefaultKeyFuncs<const FMaterialInsights::FValueContextInsight*>
	{
		static bool Matches(KeyInitType A, KeyInitType B);
		static uint32 GetKeyHash(KeyInitType Key);
	};

	FMaterialInsights* Insights{};

	// Resolves caller-supplied context keys to their interned insight node.
	TMap<const void*, const FMaterialInsights::FValueContextInsight*> ContextKeyToInsight;

	// Content-keyed dedup for nodes allocated in the insights allocator.
	TSet<const FMaterialInsights::FValueOriginInsight*, FValueOriginInsightKeyFuncs> ValueOriginInsightSet;
	TSet<const FMaterialInsights::FValueContextInsight*, FValueContextInsightKeyFuncs> ValueContextInsightSet;

	// Origin attributed to emissions since the last OnEnteredExpression.
	const FMaterialInsights::FValueOriginInsight* CurrentOrigin{};
};

} // namespace MIR

#endif // WITH_EDITOR
