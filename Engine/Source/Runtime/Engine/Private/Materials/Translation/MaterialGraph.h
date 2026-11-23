// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Materials/MaterialInsights.h"
#include "Materials/MaterialParameters.h"
#include "Materials/SubstrateTranslatorCommon.h"
#include "Materials/Translation/MaterialEmitter.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRUtils.h"
#include "Misc/Optional.h"

class UMaterialExpression;
class UMaterialExpressionNamedRerouteDeclaration;
class UMaterialFunctionInterface;
class UObject;
struct FExpressionInput;
struct FExpressionOutput;
class FMaterialFrontend;
namespace MIR { class FEmitter; }

// Tracks a subgraph scope opened by a UMaterialExpression. Chains form via Parent up to the root
// (which carries a null SubgraphExpression). The (SubgraphExpression, Parent) pair uniquely
// identifies every instantiation, including nested and duplicate subgraphs. The Outputs[] flexible
// array at the tail is allocated with the context.
struct FMaterialSubgraphContext
{
	// The expression that declared this subgraph scope (null for root).
	UMaterialExpression* SubgraphExpression{};

	// Parent scope from which this subgraph was instantiated (null for root).
	FMaterialSubgraphContext* Parent{};

	// User-friendly label for this scope (e.g. the called function asset's name). Used by error
	// reporting to print a readable callstack. NAME_None on the root scope.
	FName Name;

	// Number of inputs.
	int32 NumInputs;

	// One bit per input, tracks which parent-side connection insights have already been pushed.
	uint64* InputInsightsBitField;

	// Length of Outputs[].
	int32 NumOutputs;

	// Parameter owner scope for this subgraph (layer/blend disambiguation for parameter expressions).
	FMaterialParameterInfo ParameterOwner;

	// The material function whose expressions build in this scope.
	UMaterialFunctionInterface* Function{};

	// The expressions and their output indices generating this subgraph's outputs.
	FMaterialSubgraphOutputMapping Outputs[];
};

// Returns the "outer -> ... -> inner" chain of the subgraph calls Subgraph was instantiated through, empty at root.
FString FormatSubgraphCallChain(const FMaterialSubgraphContext* Subgraph);

// The state of a material expression graph build: the values bound to expression outputs, the subgraph instances, the
// build stack, and the scope (expression, subgraph instance, Substrate position, variant and requested output) the
// current expression is built in. It resolves the inputs an expression reads, pushing the producers not built yet,
// but never builds an expression itself: the translator (MaterialTranslator_MIR.cpp) drives the traversal and calls Build().
struct FMaterialGraph
{
	// Substrate operator position an expression is built for. The Substrate topology pass registers one FSubstrateOperator
	// per position in the tree, so a node whose SubstrateData output fans out to several operator inputs occupies several
	// positions, each with its own operator and closure indices, thickness and layer flags. Such a node is built once per
	// position, and only outputs carrying SubstrateData are keyed by position, everything else is built once and shared
	// across positions.
	struct FSubstratePosition
	{
		int32 OperatorIndex = INDEX_NONE;
		Substrate::ESubstrateCompilationContext CompilationContext = Substrate::ESubstrateCompilationContext::SCC_Default;

		bool IsSet() const { return OperatorIndex != INDEX_NONE; }

		bool operator==(const FSubstratePosition& Other) const
		{
			return OperatorIndex == Other.OperatorIndex && CompilationContext == Other.CompilationContext;
		}

		friend uint32 GetTypeHash(const FSubstratePosition& Position)
		{
			return MIR::HashCombineAll(Position.OperatorIndex, static_cast<uint8>(Position.CompilationContext));
		}
	};

	// Identifies one build of an expression. The same expression builds separately per subgraph instantiation, per
	// Substrate operator position, per variant its consumers request (see FMaterialEmitter::TryInput) and, when breaking a
	// loop, per requested output (see PerOutputExpressions).
	struct FExpressionKey
	{
		UMaterialExpression* Expression{};
		FMaterialSubgraphContext* Context{};
		FSubstratePosition Position; // MIR_TODO: the Substrate operator position is also chosen by the consumer (see TrySubstrateInput); consider folding it into Variant.
		uint64 Variant = 0;
		int32 RequestedOutput = INDEX_NONE;

		bool operator==(const FExpressionKey& Other) const = default;

		friend uint32 GetTypeHash(const FExpressionKey& Key)
		{
			return MIR::HashCombineAll(Key.Expression, Key.Context, Key.Position, Key.Variant, Key.RequestedOutput);
		}
	};

	// InRootFunction is the material function whose expressions build in the root scope, null when the root scope holds
	// the expressions of a material. Its function inputs read their preview or default value.
	FMaterialGraph(MIR::FEmitter& InEmitter, FMaterialFrontend& InFrontend, Substrate::FSubstrateTranslatorData& InSubstrateTranslatorData, bool bInBreakLoopsPerOutput, UMaterialFunctionInterface* InRootFunction = nullptr);

	// Returns to the root material scope: no current expression, root subgraph context, no variant and no Substrate
	// position. Requests made from here resolve SubstrateData producers to the root operator of the active compilation
	// context, and new values are attributed to the material itself.
	void ResetToRootScope();

	// Makes the root of the Substrate tree in CompilationContext the active Substrate position, if the topology pass
	// registered one. FMaterialEmitter::GetSubstrateOperator() resolves against it.
	void EnterSubstrateRoot(Substrate::ESubstrateCompilationContext CompilationContext);

	// Queues Expression for building in the current scope, as a root of the traversal.
	void QueueExpression(UMaterialExpression* Expression);

	// Enters the expression on top of the build stack and requests its inputs, unless it requests them on demand.
	// Returns the expression to call Build() on, or null when it must not be built now: it was built already, its inputs
	// pushed dependencies to build first, or a loop was broken and the traversal restarted.
	UMaterialExpression* BeginTopExpression();

	// Completes the build of the top expression once Build() ran, unless it deferred on a pending input: binds FInvalid
	// to the outputs it left unbound on error, records its connection insights and marks it built.
	void EndTopExpression();

	// Resolves the value for a given expression input. If the expression has declared a subgraph
	// scope (via Subgraph), resolves through to the mapped inner expression in the
	// subgraph context. Pushes unbuilt dependencies and returns an empty TOptional (caller should
	// defer). Returns TOptional with the value (possibly nullptr for disconnected inputs) when
	// available.
	// Variant selects the build of the producer to read, see FMaterialEmitter::TryInput.
	// A producer whose connected output carries SubstrateData is built at a Substrate operator position.
	// SubstrateChildOperatorIndex names it explicitly, INDEX_NONE inherits.
	TOptional<MIR::FValue*> RequestInputValue(const FExpressionInput* Input, uint64 Variant = 0, int32 SubstrateChildOperatorIndex = INDEX_NONE);

	// Fetches the value from the subgraph expression's input pin at the given index, resolving in the parent scope.
	TOptional<MIR::FValue*> RequestSubgraphInputValue(int32 InputIndex, uint64 Variant = 0);

	// Registers the current expression as a subgraph with its own scope. Function is the material function whose
	// expressions build in the scope, if any, see FMaterialSubgraphContext::Function.
	void DeclareSubgraph(FName Name, int32 NumInputs, TConstArrayView<FMaterialSubgraphOutputMapping> Outputs, FMaterialParameterInfo const& ParameterOwner = FMaterialParameterInfo{}, UMaterialFunctionInterface* Function = nullptr);

	// Returns the parameter owner of the nearest ancestor subgraph context with a non-global association,
	// or a default GlobalParameter FMaterialParameterInfo if no layer/blend scope is active.
	FMaterialParameterInfo GetCurrentParameterOwner() const;

	// Applies a parameter override from the active subgraph chain to InOutMeta, if the function of any enclosing scope
	// overrides the given parameter (see FMaterialSubgraphContext::Function). The outermost scope wins.
	void ApplySubgraphParameterOverride(FName ParameterName, FMaterialParameterMetadata& InOutMeta) const;

	// Binds Value to Output of the current expression build.
	void BindOutput(const FExpressionOutput* Output, MIR::FValue* Value);

	// Binds Value to every output of the current expression build that has no value yet. Does nothing at root scope.
	void BindUnboundOutputs(MIR::FValue* Value);

	// Records Value as what every output of the current expression build was masked from (the legacy component mask
	// reapplies Input->Mask on it in compatibility mode). Does nothing at root scope.
	void BindPreMaskOutputs(MIR::FValue* Value);

	// Identifies one value produced by an expression output, see FExpressionKey.
	struct FOutputKey
	{
		const FExpressionOutput* Output{};
		FMaterialSubgraphContext* Context{};
		FSubstratePosition Position;
		uint64 Variant = 0;
		int32 RequestedOutput = INDEX_NONE;

		bool operator==(const FOutputKey& Other) const = default;

		friend uint32 GetTypeHash(const FOutputKey& Key)
		{
			return MIR::HashCombineAll(Key.Output, Key.Context, Key.Position, Key.Variant, Key.RequestedOutput);
		}
	};

	// Depth-first build state of each expression build the traversal has encountered. Only Building entries are inside
	// Build(), so only those are ancestors that flag real cycles; Queued ones are on the stack but not entered yet.
	enum class EExpressionBuildState : uint8
	{
		Queued,
		Building,
		Built,
	};

	// Emitter the expressions are built with. Entering an expression attributes its new values and errors to it.
	MIR::FEmitter& Emitter;
	MIR::FModule* Module;

	// The module's own allocator, as its errors keep pointing at the subgraph contexts and value sources allocated here.
	FMemStackBase& ContextAllocator;
	FMaterialFrontend* Frontend;
	Substrate::FSubstrateTranslatorData& SubstrateTranslatorData;

	// Whether loops are broken by building on-demand expressions per requested output, see PerOutputExpressions.
	bool bBreakLoopsPerOutput = false;

	// Root context (no subgraph, no parent), used for top-level expressions.
	FMaterialSubgraphContext* RootContext{};

	// The expression build in progress: its expression (null at root scope), subgraph instance, Substrate position (unset
	// outside the Substrate tree), and the variant and single requested output it is built for, see
	// FMaterialEmitter::GetVariant() and FMaterialEmitter::GetRequestedOutput().
	FExpressionKey Current;

	// Whether the current expression opts into on-demand input resolution via UMaterialExpression::GetBuildParams.
	bool bCurrentRequestsInputsOnDemand = false;

	// Expressions found on a loop, built once per requested output from then on. A graph can loop at the granularity of
	// whole values while no output depends on itself, e.g. an aggregate with a pin fed by another slot of that aggregate.
	TSet<UMaterialExpression*> PerOutputExpressions;

	// Values the expression being built read from its inputs once a loop was broken, used for its connection insights.
	TMap<const FExpressionInput*, MIR::FValue*> BuiltInputValues;

	// Set when a loop was broken; in-flight builds must be discarded before the traversal continues.
	bool bRestartTraversal = false;

	// Expression build stack, entries from any context interleave naturally.
	TArray<FExpressionKey> ExpressionStack;
	TMap<FExpressionKey, EExpressionBuildState> ExpressionStates;

	// Values bound to expression outputs, and in compatibility mode the values they were masked from, see
	// BindPreMaskOutputs.
	TMap<FOutputKey, MIR::FValue*> OutputValues;
	TMap<FOutputKey, MIR::FValue*> PreMaskOutputValues;

	// Maps (SubgraphExpression, ParentContext) to the subgraph context for that instantiation.
	TMap<TPair<UMaterialExpression*, FMaterialSubgraphContext*>, FMaterialSubgraphContext*> SubgraphContexts;

	// Named reroute declarations whose input-wire connection insight has already been recorded.  A declaration is
	// bypassed during translation (usages read Declaration->Input directly) and its node is only built when its own
	// output pin is connected, so the edge feeding it is emitted from a usage instead and deduped across usages here.
	TSet<const UMaterialExpressionNamedRerouteDeclaration*> RerouteDeclarationInsightsRecorded;
};

#endif // WITH_EDITOR
