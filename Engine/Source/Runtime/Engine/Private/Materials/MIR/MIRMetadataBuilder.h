// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Materials/MIR/MIRCommon.h"
#include "Materials/MaterialInsights.h"

#if WITH_EDITOR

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
struct FMetadataBuilder
{
	// Connects this instance to the target insights. Passing nullptr disables recording.
	void Setup(FMaterialInsights* InInsights);

	// Whether recording is active.
	bool IsActive() const { return Insights != nullptr; }

	// Access to the connected insights, or nullptr when recording is disabled.
	FMaterialInsights* GetInsights() const { return Insights; }

	// A new subgraph scope has been created. Context identifies the scope for later
	// OnEnteredExpression calls. A null SubgraphExpression creates a transparent scope.
	void OnSubgraphContextCreated(const FSubgraphContext* Context, const FSubgraphContext* ParentContext, const UMaterialExpression* SubgraphExpression);

	// Translation has entered a new scope. Subsequent OnValueEmitted calls attribute to
	// this (OriginExpression, Context) pair until the next OnEnteredExpression. A null
	// OriginExpression denotes values synthesized by the translator itself.
	void OnEnteredExpression(UMaterialExpression* OriginExpression, const FSubgraphContext* Context);

	// A new MIR value was emitted in the current scope. SourceExpression is the expression that
	// emitted the value, captured into the value-to-source map on first emission alongside the
	// subgraph scope last seen by OnEnteredExpression.
	void OnValueEmitted(const MIR::FValue* NewValue, UMaterialExpression* SourceExpression);

	// A vector operator was scalarized: TryFoldComponentwiseOperator rewrote Op(A, B) over splat operands into
	// Cast(Op(A[0], B[0])), so VectorResult is only a splat wrapper and ScalarResult is the op that actually runs.
	// Recorded because the two can resolve to different precisions -- the backward pass demotes the wrapper from
	// whatever consumes it (a half material output, say) while the scalar op keeps the precision its operands
	// resolved to -- and it is the scalar op that describes the operands.
	void OnOperatorScalarized(const MIR::FValue* VectorResult, const MIR::FValue* ScalarResult);

	// An expression-input edge should be recorded in the connection insights.
	// ConsumerValue is the value the consuming expression produced, used as the precision fallback when OutputValue
	// turns out to carry no precision of its own.  It may be null when the consumer isn't known or isn't built yet.
	void OnConnection(const UObject* InputObject, int32 InputIndex, const UMaterialExpression* OutputExpression, int32 OutputIndex, const MIR::FValue* OutputValue, const MIR::FValue* ConsumerValue);

	// Follows the ScalarizedOperators remapping to the value that does the actual work, or returns Value unchanged.
	const MIR::FValue* ResolveScalarizedOperator(const MIR::FValue* Value) const;

	// Walks the recorded connection insights, setting bInLoop from the producing values' scopes, and bIsHalf from their Analysis_Half flags.
	// Producing values that carry no precision decision of their own -- never analyzed, or constant -- fall back to
	// the precision their consumer emits them at (setting bPrecisionInherited).  Sets bPrecisionUnresolved when
	// even that is unavailable, so callers can identify potentially unhandled cases.
	void FinalizeConnectionInsights();

	// Records the expression that first emitted a value alongside the subgraph scope active at the
	// time. Both are surfaced during analysis to attribute errors and to print a subgraph callstack.
	struct FValueSource
	{
		UMaterialExpression* Expression{};
		const FSubgraphContext* Subgraph{};
	};

	// Returns the source recorded on first emission of Value: the expression that emitted it and the
	// subgraph scope active at the time. Either field may be null if unknown.
	FValueSource FindValueSource(const MIR::FValue* Value) const;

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

	struct FConnectionInsightData
	{
		// The producing MIR value for each insight, captured during OnConnection.  Read by FinalizeConnectionInsights
		// after the analyzer's forward and backward precision passes have resolved Analysis_Half.
		const MIR::FValue* Output;

		// The value the consuming expression produced, used as the precision fallback for producers that carry none of their own.
		// Entries may be null.
		const MIR::FValue* Consumer;
	};

	FMaterialInsights* Insights{};

	// Resolves subgraph contexts to their interned insight node.
	TMap<const FSubgraphContext*, const FMaterialInsights::FValueContextInsight*> ContextKeyToInsight;

	// Content-keyed dedup for nodes allocated in the insights allocator.
	TSet<const FMaterialInsights::FValueOriginInsight*, FValueOriginInsightKeyFuncs> ValueOriginInsightSet;
	TSet<const FMaterialInsights::FValueContextInsight*, FValueContextInsightKeyFuncs> ValueContextInsightSet;

	// Origin attributed to emissions since the last OnEnteredExpression.
	const FMaterialInsights::FValueOriginInsight* CurrentOrigin{};

	// Subgraph scope last announced by OnEnteredExpression, copied into FValueSource for new emissions.
	const FSubgraphContext* CurrentSubgraph{};

	// Maps each value to its first-emission source. Populated by the emitter on first emission, then
	// queried during analysis to attribute errors and trace the subgraph chain back to root.
	TMap<const MIR::FValue*, FValueSource> ValueToSource;

	// Extra data parallel to Insights->ConnectionInsights.  Cleared after finalization.
	TArray<FConnectionInsightData> ConnectionInsightsData;

	// Maps the splat wrapper a scalarized vector operator returned to the scalar operator underneath it.
	// See OnOperatorScalarized.  Cleared after finalization.
	TMap<const MIR::FValue*, const MIR::FValue*> ScalarizedOperators;
};

} // namespace MIR

#endif // WITH_EDITOR
