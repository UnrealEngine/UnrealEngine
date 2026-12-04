// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Materials/Translation/MaterialGraph.h"
#include "Materials/Translation/MaterialFrontend.h"
#include "Materials/Translation/Utility.h"
#include "Algo/Reverse.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionNamedReroute.h"
#include "Materials/MaterialFunctionInterface.h"
#include "MaterialExpressionIO.h"
#include "MIR/MIREmitter.h"
#include "MIR/MIRValues.h"
#include "UObject/Package.h"

// Allocates a subgraph context into Allocator, with default inputs and outputs and its input insight bits.
static FMaterialSubgraphContext* CreateSubgraphContext(FMemStackBase& Allocator, UMaterialExpression* InSubgraphExpression, FMaterialSubgraphContext* InParent, FName InName, int32 InNumInputs, int32 InNumOutputs)
{
	FMaterialSubgraphContext* Ctx = new (Allocator.Alloc(sizeof(FMaterialSubgraphContext), alignof(FMaterialSubgraphContext))) FMaterialSubgraphContext{};
	Ctx->SubgraphExpression = InSubgraphExpression;
	Ctx->Parent = InParent;
	Ctx->Name = InName;

	if (InNumInputs > 0)
	{
		Ctx->NumInputs = InNumInputs;
		Ctx->Inputs = (FMaterialSubgraphContext::FInput*) Allocator.Alloc(sizeof(FMaterialSubgraphContext::FInput) * InNumInputs, alignof(FMaterialSubgraphContext::FInput));
		for (int32 InputIndex = 0; InputIndex < InNumInputs; ++InputIndex)
		{
			new (&Ctx->Inputs[InputIndex]) FMaterialSubgraphContext::FInput{};
		}

		const int32 NumInputBitFieldPages = (InNumInputs + 63) / 64;
		Ctx->InputInsightsBitField = (uint64*) Allocator.Alloc(sizeof(uint64) * NumInputBitFieldPages, alignof(uint64));
		FMemory::Memzero(Ctx->InputInsightsBitField, sizeof(uint64) * NumInputBitFieldPages);
	}

	if (InNumOutputs > 0)
	{
		Ctx->NumOutputs = InNumOutputs;
		Ctx->Outputs = (FMaterialSubgraphContext::FOutput*) Allocator.Alloc(sizeof(FMaterialSubgraphContext::FOutput) * InNumOutputs, alignof(FMaterialSubgraphContext::FOutput));
		for (int32 OutputIndex = 0; OutputIndex < InNumOutputs; ++OutputIndex)
		{
			new (&Ctx->Outputs[OutputIndex]) FMaterialSubgraphContext::FOutput{};
		}
	}
	return Ctx;
}

// Allocates the context of the scope Declaration describes. Its inputs read their connections and its outputs come from
// its own expressions: what refers to a nested scope is bound by the caller once every nested scope exists.
static FMaterialSubgraphContext* CreateSubgraphContext(FMemStackBase& Allocator, UMaterialExpression* InSubgraphExpression, FMaterialSubgraphContext* InParent, const FMaterialSubgraphDeclaration& Declaration)
{
	FMaterialSubgraphContext* Ctx = CreateSubgraphContext(Allocator, InSubgraphExpression, InParent, Declaration.Name, Declaration.Inputs.Num(), Declaration.Outputs.Num());
	Ctx->ParameterOwner = Declaration.ParameterOwner;
	Ctx->Function = Declaration.Function;
	Ctx->OutputPrecision = Declaration.OutputPrecision;

	for (int32 InputIndex = 0; InputIndex < Declaration.Inputs.Num(); ++InputIndex)
	{
		Ctx->Inputs[InputIndex].Connection = Declaration.Inputs[InputIndex].Connection;
		Ctx->Inputs[InputIndex].Reader = Declaration.Inputs[InputIndex].Reader;
	}

	for (int32 OutputIndex = 0; OutputIndex < Declaration.Outputs.Num(); ++OutputIndex)
	{
		Ctx->Outputs[OutputIndex].Expression = Declaration.Outputs[OutputIndex].Expression;
		Ctx->Outputs[OutputIndex].OutputIndex = Declaration.Outputs[OutputIndex].OutputIndex;
		Ctx->Outputs[OutputIndex].Context = Ctx;
	}
	return Ctx;
}

FString MaterialTranslation::FormatSubgraphCallChain(const FMaterialSubgraphContext* Subgraph)
{
	// Collect the subgraph calls inner-most first, then print them in reverse to get the call sequence.
	TArray<const FMaterialSubgraphContext*, TInlineAllocator<8>> Chain;
	for (const FMaterialSubgraphContext* Context = Subgraph; Context; Context = Context->Parent)
	{
		if (Context->SubgraphExpression)
		{
			Chain.Add(Context);
		}
	}

	FString Result;
	for (int32 Index = Chain.Num() - 1; Index >= 0; --Index)
	{
		if (Index != Chain.Num() - 1)
		{
			Result.Append(TEXT(" -> "));
		}
		Result.Append(Chain[Index]->Name.IsNone() ? Chain[Index]->SubgraphExpression->GetName() : Chain[Index]->Name.ToString());
	}
	return Result;
}

// Identifies the value Output produces in the expression build Build.
static FMaterialGraph::FOutputKey MakeOutputKey(const FExpressionOutput* Output, const FMaterialGraph::FExpressionKey& Build)
{
	return { Output, Build.Context, Build.Variant, Build.RequestedOutput };
}

// Makes Build the expression build in progress: errors and new values are attributed to its expression.
static void EnterExpression(FMaterialGraph& Graph, const FMaterialGraph::FExpressionKey& Build)
{
	Graph.Current = Build;
	Graph.Frontend->SetCurrentSource(Graph.Frontend->FindOrAddSource(Build.Expression, Build.Context));
}

// Compatibility mode only: honor the legacy connection-mask form.
// When Input->Mask is set with MaskR/G/B/A flags that mismatch the connected output's natural mask
// flags, the asset was serialized with a stale mask (see VER_UE4_FIX_REFRACTION_INPUT_MASKING).
// Legacy translation applies the input mask AFTER resolving OutputIndex against the upstream value.
// MIR pre-masks at producer time, so to mirror legacy we re-fetch the unmasked source and apply
// Input->Mask as a swizzle. Returns the remapped value when the legacy mask applies, or the
// original value otherwise.
static MIR::FValue* ApplyLegacyComponentMask(FMaterialGraph& Graph, FExpressionInput const* Input, FMaterialGraph::FOutputKey const& OutputKey, MIR::FValue* Value)
{
	FExpressionOutput const* Output = OutputKey.Output;
	if (!Value || !Output || Input->Mask == 0)
	{
		return Value;
	}

	const bool bMatchesNaturalMask =
		Output->Mask == Input->Mask &&
		Output->MaskR == Input->MaskR &&
		Output->MaskG == Input->MaskG &&
		Output->MaskB == Input->MaskB &&
		Output->MaskA == Input->MaskA;

	if (bMatchesNaturalMask)
	{
		return Value;
	}

	MIR::FValue** PreMaskValue = Graph.PreMaskOutputValues.Find(OutputKey);
	if (!PreMaskValue)
	{
		return Value;
	}

	MIR::FSwizzleMask SwizzleMask{(bool)Input->MaskR, (bool)Input->MaskG, (bool)Input->MaskB, (bool)Input->MaskA};
	if (SwizzleMask.NumComponents <= 0)
	{
		return Value;
	}

	// Guard against a pathological producer that registered a value too narrow
	// for the requested channels, which would produce FInvalid out of Swizzle.
	int32 MaxComponentIndex = 0;
	for (int32 SwizzleIndex = 0; SwizzleIndex < SwizzleMask.NumComponents; ++SwizzleIndex)
	{
		MaxComponentIndex = FMath::Max(MaxComponentIndex, (int32)SwizzleMask.Components[SwizzleIndex]);
	}
	const TOptional<MIR::FPrimitive> PreMaskPrimitive = (*PreMaskValue)->Type.AsPrimitive();
	if (PreMaskPrimitive && PreMaskPrimitive->NumComponents() > MaxComponentIndex)
	{
		return Graph.Emitter.Swizzle(MIR::FValueRef{*PreMaskValue, Input}, SwizzleMask);
	}
	return Value;
}

// Outcome of trying to push an expression build onto the build stack.
enum class EPushResult : uint8
{
	Pushed,  // First time seen, or surfaced from deeper in the stack: now on top.
	Pending, // Already on top, a sibling input just pushed it.
	Cycle,   // One of the ancestors of the current build: the graph loops back on itself.
	Built,   // Done: the value is ready to read from OutputValues.
};

// Enqueues the (Expression, Context) key for building if it isn't already known, and classifies the
// result for the caller, distinguishing already-built deps, ancestors (cycles), and fresh
// pushes. A Queued entry deep in the stack is re-pushed so it surfaces before the caller
// resumes; only Building entries represent true ancestors.
static EPushResult PushDependencyOnStack(FMaterialGraph& Graph, const FMaterialGraph::FExpressionKey& Key)
{
	using EExpressionBuildState = FMaterialGraph::EExpressionBuildState;
	EExpressionBuildState State;
	if (MIR::Find(Graph.ExpressionStates, Key, State))
	{
		if (State == EExpressionBuildState::Built)
		{
			return EPushResult::Built;
		}
		if (State == EExpressionBuildState::Building)
		{
			// True ancestor, currently inside Build above us on the stack.
			return EPushResult::Cycle;
		}
		// Queued: already pending on the stack but not yet entered.
		if (!Graph.ExpressionStack.IsEmpty() && Graph.ExpressionStack.Last() == Key)
		{
			// Already at the top, a sibling input request just pushed it.
			return EPushResult::Pending;
		}
		// Lower in the stack (pushed by an earlier sibling of an ancestor). Push a duplicate
		// so it becomes the new top and gets processed before we resume; the older entry is
		// reaped when it next reaches the top, by which point its state will be Built.
		Graph.ExpressionStack.Push(Key);
		return EPushResult::Pushed;
	}
	Graph.ExpressionStates.Add(Key, EExpressionBuildState::Queued);
	Graph.ExpressionStack.Push(Key);
	return EPushResult::Pushed;
}

// Formats the cycle as a callstack: error Expression, then its consumers walked outward, closed back on the target.
static FString FormatCycle(const FMaterialGraph& Graph, const FMaterialGraph::FExpressionKey& CycleTarget)
{
	auto FormatExpressionLine = [](int32 CycleIndex, const FMaterialGraph::FExpressionKey& Key) -> FString
	{
		const int32 ChopCount = FCString::Strlen(TEXT("MaterialExpression"));
		const FString& ClassName = Key.Expression->GetClass()->GetName();
		FString Line = FString::Printf(TEXT("[%d] %s"), CycleIndex, *ClassName + ChopCount);

		if (Key.Variant != 0)
		{
			Line.Appendf(TEXT(" [Variant %llu]"), Key.Variant);
		}
		if (Key.RequestedOutput != INDEX_NONE)
		{
			Line.Appendf(TEXT(" [Output %d]"), Key.RequestedOutput);
		}

		const FString CallChain = MaterialTranslation::FormatSubgraphCallChain(Key.Context);
		if (!CallChain.IsEmpty())
		{
			Line.Appendf(TEXT(" (CalledFrom: %s)"), *CallChain);
		}
		return Line;
	};

	const TArray<FMaterialGraph::FExpressionKey>& ExpressionStack = Graph.ExpressionStack;
	int32 TargetIndex = INDEX_NONE;
	for (int32 Index = 0; Index < ExpressionStack.Num(); ++Index)
	{
		if (ExpressionStack[Index] == CycleTarget)
		{
			TargetIndex = Index;
			break;
		}
	}

	int32 CycleIndex = 0;
	FString Result = TEXT("\n");
	Result.Append(FormatExpressionLine(CycleIndex++, CycleTarget));

	if (TargetIndex == INDEX_NONE)
	{
		return Result;
	}

	// Only Building entries are real ancestors; Queued entries are siblings on the stack.
	for (int32 Index = ExpressionStack.Num() - 1; Index > TargetIndex; --Index)
	{
		FMaterialGraph::EExpressionBuildState State;
		if (MIR::Find(Graph.ExpressionStates, ExpressionStack[Index], State) && State == FMaterialGraph::EExpressionBuildState::Building)
		{
			Result.Append(TEXT("\n"));
			Result.Append(FormatExpressionLine(CycleIndex++, ExpressionStack[Index]));
		}
	}

	Result.Append(TEXT("\n"));
	Result.Append(FormatExpressionLine(CycleIndex, CycleTarget));
	return Result;
}

// A graph can loop at the granularity of whole values while no output depends on itself, e.g. an aggregate with a
// pin fed by another slot of that same aggregate. When allowed, the on-demand expressions with several outputs on
// the cycle switch to one build per requested output, so each can request only the variant of its inputs that output
// needs, and the traversal restarts keeping built work. Returns false when there is nothing new to switch, meaning
// the loop is real.
static bool TryBreakLoop(FMaterialGraph& Graph, const FMaterialGraph::FExpressionKey& CycleTarget)
{
	if (!Graph.bBreakLoopsPerOutput)
	{
		return false;
	}

	bool bAddedAny = false;
	auto AddIfSplittable = [&Graph, &bAddedAny](UMaterialExpression* Expression)
	{
		if (Expression->GetBuildParams().bOnDemandInputRequest && Expression->GetOutputs().Num() > 1)
		{
			bool bAlreadyInSet = false;
			Graph.PerOutputExpressions.Add(Expression, &bAlreadyInSet);
			bAddedAny |= !bAlreadyInSet;
		}
	};

	// The cycle is the target plus the expressions still building above its last stack entry, see FormatCycle.
	AddIfSplittable(CycleTarget.Expression);
	const int32 TargetIndex = Graph.ExpressionStack.FindLast(CycleTarget);
	for (int32 Index = TargetIndex + 1; TargetIndex != INDEX_NONE && Index < Graph.ExpressionStack.Num(); ++Index)
	{
		FMaterialGraph::EExpressionBuildState State;
		if (MIR::Find(Graph.ExpressionStates, Graph.ExpressionStack[Index], State) && State == FMaterialGraph::EExpressionBuildState::Building)
		{
			AddIfSplittable(Graph.ExpressionStack[Index].Expression);
		}
	}

	// In-flight builds may be waiting on keys that now resolve per output, so they get discarded once
	// BuildTopExpression unwinds, see RestartTraversal.
	Graph.bRestartTraversal = bAddedAny;
	return bAddedAny;
}

// Discards the in-flight builds, keeping everything already built. The build loops re-request their roots once the
// stack is empty, which traverses the graph again with the new per-output expressions.
static void RestartTraversal(FMaterialGraph& Graph)
{
	for (const FMaterialGraph::FExpressionKey& Key : Graph.ExpressionStack)
	{
		FMaterialGraph::EExpressionBuildState State;
		if (MIR::Find(Graph.ExpressionStates, Key, State) && State != FMaterialGraph::EExpressionBuildState::Built)
		{
			Graph.ExpressionStates.Remove(Key);
		}
	}
	Graph.ExpressionStack.Reset();
	Graph.bRestartTraversal = false;
}

// The value an expression produced, used as the precision fallback for the wires feeding into it: an operand that
// carries no precision of its own is emitted at whatever precision its consumer resolved to.  Only valid once the
// expression's Build() has bound its outputs.  The fallback generally applies to constants (which adopt the precision
// of their counterpart in a math op), and folded operations (such as adding a zero constant or multiplying by one),
// where the precision of the input provides no signal, due to being optimized out, and therefore similarly adopts
// the precision of its counterpart.
//
// An expression doesn't record which of its outputs consumed which of its inputs, so the first bound output stands
// in for all of them.  That's exact for the single-output nodes this typically applies to (math ops, ComponentMask,
// AppendVector) and an approximation for multi-output ones.
static MIR::FValue* FindExpressionConsumerValue(FMaterialGraph& Graph, UMaterialExpression* Expression)
{
	for (FExpressionOutput& Output : Expression->GetOutputs())
	{
		MIR::FValue** ValuePtr = Graph.OutputValues.Find(MakeOutputKey(&Output, Graph.Current));
		if (ValuePtr && *ValuePtr && !(*ValuePtr)->IsInvalid())
		{
			return *ValuePtr;
		}
	}
	return nullptr;
}

// Records a single connection insight for an expression input that has a built value flowing into it.
// Resolves through subgraph output mappings, mirroring the producer side of RequestInputValue.
// ConsumerValue may be null, in which case a producer with no precision of its own leaves the wire unresolved.
static void PushInputConnectionInsight(FMaterialGraph& Graph, const UObject* InputObject, const FExpressionInput* Input, int32 InputIndex, const MIR::FValue* ConsumerValue)
{
	const int32 OutputIndex = Input->GetConnectedOutputIndex();
	if (OutputIndex == INDEX_NONE || !Input->Expression)
	{
		return;
	}

	// Once a loop was broken, producers can be built per variant or per output under keys only their consumer knows (see
	// RequestInputValue), so use the value the expression read from this input while being built.
	if (!Graph.PerOutputExpressions.IsEmpty())
	{
		if (MIR::FValue** ValuePtr = Graph.BuiltInputValues.Find(Input))
		{
			Graph.Frontend->OnConnection(InputObject, InputIndex, Input->Expression, OutputIndex, *ValuePtr, ConsumerValue);
		}
		return;
	}

	UMaterialExpression* Expression = Input->Expression;
	int32 CurrentOutputIndex = OutputIndex;
	FExpressionOutput* Output = Expression->GetOutput(CurrentOutputIndex);

	// Resolve through subgraph output mappings if the connected expression declares a subgraph.
	FMaterialSubgraphContext* Context = Graph.Current.Context;
	FMaterialSubgraphContext* SubgraphCtx;
	while (MIR::Find(Graph.SubgraphContexts, { Expression, Context }, SubgraphCtx)
		&& CurrentOutputIndex < SubgraphCtx->NumOutputs
		&& SubgraphCtx->Outputs[CurrentOutputIndex].Expression)
	{
		const FMaterialSubgraphContext::FOutput& Mapping = SubgraphCtx->Outputs[CurrentOutputIndex];
		Expression = Mapping.Expression;
		CurrentOutputIndex = Mapping.OutputIndex;
		Output = Expression->GetOutput(CurrentOutputIndex);
		Context = Mapping.Context;
	}

	if (MIR::FValue** ValuePtr = Graph.OutputValues.Find({ Output, Context }))
	{
		Graph.Frontend->OnConnection(InputObject, InputIndex, Input->Expression, OutputIndex, *ValuePtr, ConsumerValue);
	}
}

// Adds an expression connection insight to the MaterialInsights instance, if any.
static void PushExpressionConnectionInsights(FMaterialGraph& Graph, UMaterialExpression* Expression)
{
	if (!Graph.Frontend->IsCollectingInsights() || Graph.Current.Context != Graph.RootContext)
	{
		return;
	}

	// Subgraph expressions (e.g. function calls) get their input pin insights from
	// RequestSubgraphInputValue, ignore them here as they haven't been built yet.
	bool bIsExpressionSubgraph = Graph.SubgraphContexts.Contains({ Expression, Graph.Current.Context });
	if (bIsExpressionSubgraph)
	{
		return;
	}

	// This runs after Build(), so the expression's outputs are bound and can serve as the precision fallback for
	// any input whose own value was folded away or is a constant.
	MIR::FValue* ConsumerValue = FindExpressionConsumerValue(Graph, Expression);

	// Go over all expression inputs and emit the connection insights for those that have a value coming in.
	for (FExpressionInputIterator It{ Expression }; It; ++It)
	{
		PushInputConnectionInsight(Graph, Expression, It.Input, It.Index, ConsumerValue);
	}

	// Named Reroute Usages can reference a Declaration node without a direct input wire, so we need to treat those as
	// virtual inputs, and record insights for the parent Declaration.  Without this, pins/wires feeding into a
	// Declaration don't have any color.  Deduped so a declaration referenced by several usages records the edge once.
	if (UMaterialExpressionNamedRerouteUsage* Usage = ::Cast<UMaterialExpressionNamedRerouteUsage>(Expression))
	{
		UMaterialExpressionNamedRerouteDeclaration* Declaration = Usage->Declaration;
		if (Declaration && !Graph.RerouteDeclarationInsightsRecorded.Contains(Declaration))
		{
			Graph.RerouteDeclarationInsightsRecorded.Add(Declaration);

			// The usage's output is a verbatim passthrough of the declaration's input, so the usage's value is
			// also the consumer of that edge.
			PushInputConnectionInsight(Graph, Declaration, &Declaration->Input, /*InputIndex*/ 0, ConsumerValue);
		}
	}
}

FMaterialGraph::FMaterialGraph(MIR::FEmitter& InEmitter, FMaterialFrontend& InFrontend, bool bInBreakLoopsPerOutput, UMaterialFunctionInterface* InRootFunction)
	: Emitter(InEmitter)
	, Module(&InEmitter.GetModule())
	, ContextAllocator(InEmitter.GetModule().GetAllocator())
	, Frontend(&InFrontend)
	, bBreakLoopsPerOutput(bInBreakLoopsPerOutput)
{
	// Root scope for values emitted at the material level.
	RootContext = CreateSubgraphContext(ContextAllocator, nullptr, nullptr, NAME_None, 0, 0);
	RootContext->Function = InRootFunction;
	Frontend->OnSubgraphContextCreated(RootContext, nullptr, nullptr, 0, NAME_None);
	Current.Context = RootContext;
}

void FMaterialGraph::ResetToRootScope()
{
	EnterExpression(*this, FExpressionKey{ nullptr, RootContext });
}

void FMaterialGraph::BindOutput(const FExpressionOutput* Output, MIR::FValue* Value)
{
	OutputValues.Add(MakeOutputKey(Output, Current), Value);
}

void FMaterialGraph::BindUnboundOutputs(MIR::FValue* Value)
{
	if (Current.Expression)
	{
		for (const FExpressionOutput& Output : Current.Expression->GetOutputs())
		{
			OutputValues.FindOrAdd(MakeOutputKey(&Output, Current), Value);
		}
	}
}

void FMaterialGraph::BindPreMaskOutputs(MIR::FValue* Value)
{
	if (Current.Expression)
	{
		for (const FExpressionOutput& Output : Current.Expression->GetOutputs())
		{
			PreMaskOutputValues.Add(MakeOutputKey(&Output, Current), Value);
		}
	}
}

// Resolves the value output OutputIndex of Expression produces in Context, resolving through the subgraph scopes the
// expression declares. Pushes the producer and returns an empty TOptional when it is not built yet. Input is the
// connection the value is read through, null when it is read as the output of a nested scope.
static TOptional<MIR::FValue*> RequestOutputValue(FMaterialGraph& Graph, UMaterialExpression* Expression, int32 OutputIndex, FMaterialSubgraphContext* Context, uint64 Variant, const FExpressionInput* Input)
{
	int32 CurrentOutputIndex = OutputIndex;
	FExpressionOutput* Output = Expression->GetOutput(CurrentOutputIndex);

	// Resolve through possible chain of registered subgraph scopes. A single expression may be the entry point of a nested subgraph.
	// Without iteratation here the second level would appear as a built expression with no output value. That would cause the build loop to stop too early.
	FMaterialSubgraphContext* SubgraphCtx;
	while (MIR::Find(Graph.SubgraphContexts, { Expression, Context }, SubgraphCtx))
	{
		if (CurrentOutputIndex >= SubgraphCtx->NumOutputs)
		{
			// Subgraph scope exists but output index is out of range, stale connection.
			// Builder-level resolution: no value slot to flow a deferred error through, so
			// report unconditionally in every profile, like the cycle error below.
			Graph.Frontend->AddError(Graph.Frontend->FindOrAddSource(Expression, Context), FString::Printf(TEXT("Subgraph expression '%s': invalid output index %d."), *Expression->GetName(), CurrentOutputIndex));
			break;
		}
		const FMaterialSubgraphContext::FOutput& OutputMapping = SubgraphCtx->Outputs[CurrentOutputIndex];
		if (!OutputMapping.Expression)
		{
			break;
		}
		Expression         = OutputMapping.Expression;
		Output             = OutputMapping.Expression->GetOutput(OutputMapping.OutputIndex);
		Context            = OutputMapping.Context;
		CurrentOutputIndex = OutputMapping.OutputIndex;
	}

	// Only an on-demand expression chooses which inputs it reads, so only it can build a variant or a single output.
	// Any other expression's default build serves every request.
	uint64 ProducerVariant = 0;
	int32 ProducerRequestedOutput = INDEX_NONE;
	if ((Variant != 0 || !Graph.PerOutputExpressions.IsEmpty()) && Expression->GetBuildParams().bOnDemandInputRequest)
	{
		ProducerVariant = Variant;
		if (Graph.PerOutputExpressions.Contains(Expression))
		{
			ProducerRequestedOutput = CurrentOutputIndex;
		}
	}

	const FMaterialGraph::FExpressionKey Key{ Expression, Context, ProducerVariant, ProducerRequestedOutput };
	switch (PushDependencyOnStack(Graph, Key))
	{
		case EPushResult::Cycle:
			if (TryBreakLoop(Graph, Key))
			{
				return {};
			}
			Graph.Frontend->AddError(Graph.Frontend->FindOrAddSource(Expression, Context), FString::Printf(TEXT("Loop detected in material expression graph involving this expression. Cycle: %s"), *FormatCycle(Graph, Key)));
			return MIR::FInvalid::Get();

		case EPushResult::Built:
		{
			const FMaterialGraph::FOutputKey OutputKey = MakeOutputKey(Output, Key);
			MIR::FValue** ValuePtr = Graph.OutputValues.Find(OutputKey);
			MIR::FValue* Value = ValuePtr ? *ValuePtr : nullptr;

			if (Input && ValuePtr && Graph.Frontend->IsCollectingInsights() && !Graph.PerOutputExpressions.IsEmpty())
			{
				Graph.BuiltInputValues.Add(Input, *ValuePtr);
			}

			if (Input && Graph.Emitter.IsCompatibilityMode())
			{
				Value = ApplyLegacyComponentMask(Graph, Input, OutputKey, Value);
			}

			return Value;
		}

		default:
			return {};
	}
}

TOptional<MIR::FValue*> FMaterialGraph::RequestInputValue(const FExpressionInput* Input, uint64 Variant)
{
	if (bRestartTraversal)
	{
		return {};
	}

	if (!Input->Expression)
	{
		return nullptr;
	}

	UMaterialExpression* Expression = Input->Expression;
	const int32 OutputIndex = Input->GetConnectedOutputIndex();

	// A function call whose function failed to load has no outputs, so the stale link would silently read as unconnected.
	if (!Expression->GetOutput(OutputIndex) && Expression->GetOutputs().IsEmpty())
	{
		FString Message = FString::Printf(TEXT("Input is connected to '%s', which has no outputs (Missing Material Function?)."), *Expression->GetName());
		MaterialTranslation::AppendMissingPackageDependencies(Expression, Message);
		MIR::FValue* Error = Emitter.Error(Message);
		return Error;
	}

	return RequestOutputValue(*this, Expression, OutputIndex, Current.Context, Variant, Input);
}

void FMaterialGraph::DeclareSubgraph(const FMaterialSubgraphDeclaration& Declaration)
{
	// A subgraph is instantiated once per (expression, parent context) whatever builds of the expression request it. Once
	// declared, RequestInputValue resolves through the scope to the inner expressions and never pushes the declaring
	// expression again, but two builds can queue it before either has built. Keep the first scope so that values
	// bound under it stay reachable.
	if (SubgraphContexts.Contains({ Current.Expression, Current.Context }))
	{
		return;
	}

	checkf(Declaration.OutputNestedScopes.IsEmpty() || Declaration.OutputNestedScopes.Num() == Declaration.Outputs.Num(),
		TEXT("A subgraph declaration names the nested scope of %d outputs but has %d outputs."), Declaration.OutputNestedScopes.Num(), Declaration.Outputs.Num());

	FMaterialSubgraphContext* Ctx = CreateSubgraphContext(ContextAllocator, Current.Expression, Current.Context, Declaration);
	SubgraphContexts.Add({ Current.Expression, Current.Context }, Ctx);
	Frontend->OnSubgraphContextCreated(Ctx, Current.Context, Current.Expression, 0, Declaration.Name);

	// The nested scopes share the declaring expression, so their position tells their insights apart.
	TArray<FMaterialSubgraphContext*, TInlineAllocator<16>> NestedContexts;
	NestedContexts.Reserve(Declaration.NestedScopes.Num());
	for (int32 NestedIndex = 0; NestedIndex < Declaration.NestedScopes.Num(); ++NestedIndex)
	{
		const FMaterialSubgraphDeclaration& NestedDeclaration = Declaration.NestedScopes[NestedIndex];
		checkf(NestedDeclaration.NestedScopes.IsEmpty() && NestedDeclaration.OutputNestedScopes.IsEmpty(),
			TEXT("Nested subgraph scope %d ('%s') declares nested scopes of its own."), NestedIndex, *NestedDeclaration.Name.ToString());

		FMaterialSubgraphContext* NestedCtx = CreateSubgraphContext(ContextAllocator, Current.Expression, Ctx, NestedDeclaration);
		Frontend->OnSubgraphContextCreated(NestedCtx, Ctx, Current.Expression, NestedIndex + 1, NestedDeclaration.Name);
		NestedContexts.Add(NestedCtx);
	}

	// Bind what refers to a nested scope, now that all of them exist.
	for (int32 NestedIndex = 0; NestedIndex < NestedContexts.Num(); ++NestedIndex)
	{
		TConstArrayView<FMaterialSubgraphInput> NestedInputs = Declaration.NestedScopes[NestedIndex].Inputs;
		for (int32 InputIndex = 0; InputIndex < NestedInputs.Num(); ++InputIndex)
		{
			const FMaterialSubgraphInput& NestedInput = NestedInputs[InputIndex];
			if (NestedInput.NestedScope != INDEX_NONE)
			{
				checkf(NestedContexts.IsValidIndex(NestedInput.NestedScope),
					TEXT("Input %d of nested subgraph scope %d reads nested scope %d, of %d."), InputIndex, NestedIndex, NestedInput.NestedScope, NestedContexts.Num());
				checkf(NestedInput.NestedScopeOutputIndex >= 0,
					TEXT("Input %d of nested subgraph scope %d reads output %d of nested scope %d."), InputIndex, NestedIndex, NestedInput.NestedScopeOutputIndex, NestedInput.NestedScope);
				FMaterialSubgraphContext::FInput& ContextInput = NestedContexts[NestedIndex]->Inputs[InputIndex];
				ContextInput.Connection = nullptr;
				ContextInput.NestedScope = NestedContexts[NestedInput.NestedScope];
				ContextInput.NestedScopeOutputIndex = NestedInput.NestedScopeOutputIndex;
			}
		}
	}

	for (int32 InputIndex = 0; InputIndex < Declaration.Inputs.Num(); ++InputIndex)
	{
		checkf(Declaration.Inputs[InputIndex].NestedScope == INDEX_NONE,
			TEXT("Input %d of a subgraph scope reads nested scope %d, which only an input of a nested scope can."), InputIndex, Declaration.Inputs[InputIndex].NestedScope);
	}

	for (int32 OutputIndex = 0; OutputIndex < Declaration.OutputNestedScopes.Num(); ++OutputIndex)
	{
		const int32 OutputNestedScope = Declaration.OutputNestedScopes[OutputIndex];
		if (OutputNestedScope != INDEX_NONE)
		{
			checkf(NestedContexts.IsValidIndex(OutputNestedScope),
				TEXT("Output %d of a subgraph scope comes from nested scope %d, of %d."), OutputIndex, OutputNestedScope, NestedContexts.Num());
			Ctx->Outputs[OutputIndex].Context = NestedContexts[OutputNestedScope];
		}
	}
}

void FMaterialGraph::DeclareSubgraph(FName Name, int32 NumInputs, TConstArrayView<FMaterialSubgraphOutputMapping> Outputs, FMaterialParameterInfo const& ParameterOwner, UMaterialFunctionInterface* Function)
{
	// The inputs are the input pins of the expression. Those of a function call feed the function input expression of
	// the same index, as the function call expression declares them itself.
	const UMaterialExpressionMaterialFunctionCall* FunctionCall = Cast<UMaterialExpressionMaterialFunctionCall>(Current.Expression);
	TArray<FMaterialSubgraphInput, TInlineAllocator<16>> Inputs;
	Inputs.SetNum(NumInputs);
	for (int32 InputIndex = 0; InputIndex < NumInputs; ++InputIndex)
	{
		Inputs[InputIndex].Connection = Current.Expression->GetInput(InputIndex);
		if (FunctionCall && FunctionCall->FunctionInputs.IsValidIndex(InputIndex))
		{
			Inputs[InputIndex].Reader = FunctionCall->FunctionInputs[InputIndex].ExpressionInput.Get();
		}
	}

	FMaterialSubgraphDeclaration Declaration;
	Declaration.Name = Name;
	Declaration.Inputs = Inputs;
	Declaration.Outputs = Outputs;
	Declaration.ParameterOwner = ParameterOwner;
	Declaration.Function = Function;
	Declaration.OutputPrecision =
		(Current.Expression->Precision == EMaterialExpressionPrecision::Full) ? MIR::EPrecisionFlags::FullRequested :
		(Current.Expression->Precision == EMaterialExpressionPrecision::Half) ? MIR::EPrecisionFlags::HalfRequested :
		MIR::EPrecisionFlags::None;
	DeclareSubgraph(Declaration);
}

FMaterialParameterInfo FMaterialGraph::GetCurrentParameterOwner() const
{
	for (FMaterialSubgraphContext const* Ctx = Current.Context; Ctx; Ctx = Ctx->Parent)
	{
		if (Ctx->ParameterOwner.Association != EMaterialParameterAssociation::GlobalParameter)
		{
			return Ctx->ParameterOwner;
		}
	}
	return FMaterialParameterInfo{};
}

TOptional<MIR::FValue*> FMaterialGraph::RequestSubgraphInputValue(int32 InputIndex, uint64 Variant)
{
	FMaterialSubgraphContext* SubgraphCtx = Current.Context;
	if (!SubgraphCtx->SubgraphExpression)
	{
		return nullptr; // Not inside a subgraph scope.
	}

	if (InputIndex < 0 || InputIndex >= SubgraphCtx->NumInputs)
	{
		return nullptr; // Invalid index.
	}

	const FMaterialSubgraphContext::FInput& ContextInput = SubgraphCtx->Inputs[InputIndex];
	const FExpressionInput* SubgraphInput = ContextInput.Connection;
	if (!SubgraphInput && !ContextInput.NestedScope)
	{
		return nullptr; // Nothing feeds the input.
	}

	// Request the value in the parent scope, where errors and values the request emits belong too.
	const FMaterialValueSource* InnerSource = Frontend->GetCurrentSource();
	Current.Context = SubgraphCtx->Parent;
	Frontend->SetCurrentSource(Frontend->FindOrAddSource(Current.Expression, SubgraphCtx->Parent));
	TOptional<MIR::FValue*> Result;
	if (FMaterialSubgraphContext* NestedScope = ContextInput.NestedScope)
	{
		if (bRestartTraversal)
		{
			// Nothing is requested while the traversal restarts, see RequestInputValue.
		}
		else if (ContextInput.NestedScopeOutputIndex < NestedScope->NumOutputs && NestedScope->Outputs[ContextInput.NestedScopeOutputIndex].Expression)
		{
			const FMaterialSubgraphContext::FOutput& NestedOutput = NestedScope->Outputs[ContextInput.NestedScopeOutputIndex];
			Result = RequestOutputValue(*this, NestedOutput.Expression, NestedOutput.OutputIndex, NestedOutput.Context, Variant, nullptr);
		}
		else
		{
			MIR::FValue* Error = Emitter.Errorf(TEXT("Input is connected to output %d of '%s', which it does not have."), ContextInput.NestedScopeOutputIndex, *NestedScope->Name.ToString());
			Result = Error;
		}
	}
	else
	{
		Result = RequestInputValue(SubgraphInput, Variant);
	}
	Frontend->SetCurrentSource(InnerSource);
	Current.Context = SubgraphCtx;

	// Push a parent-side connection insight so the edge into the subgraph expression gets colored.
	// Only for top-level subgraphs (parent is root), and only once per input (tracked via bitfield).
	if (SubgraphCtx->Parent == RootContext && SubgraphInput && Result.IsSet() && Result.GetValue() && SubgraphInput->Expression)
	{
		// Test and set the bit for this input to avoid pushing duplicate insights
		// when multiple inner expressions consume the same subgraph input.
		uint64& BitFieldPage = SubgraphCtx->InputInsightsBitField[InputIndex / 64];
		int32 BitFieldPageOffset = InputIndex % 64;
		if ((BitFieldPage & (1ull << BitFieldPageOffset)) == 0)
		{
			BitFieldPage |= (1ull << BitFieldPageOffset);

			// No consumer value: this fires while resolving the subgraph's input, before any inner expression that
			// consumes it has been built.  A producer with no precision of its own stays unresolved here.
			Frontend->OnConnection(SubgraphCtx->SubgraphExpression, InputIndex, SubgraphInput->Expression, SubgraphInput->OutputIndex, Result.GetValue(), /*ConsumerValue*/ nullptr);
		}
	}

	return Result;
}

void FMaterialGraph::ApplySubgraphParameterOverride(FName ParameterName, FMaterialParameterMetadata& InOutMeta) const
{
	// Collect the functions along the active scope chain.
	// Then iterate in reverse so outer scopes win on first hit.
	TArray<UMaterialFunctionInterface const*, TInlineAllocator<8>> Chain;
	for (FMaterialSubgraphContext const* Ctx = Current.Context; Ctx; Ctx = Ctx->Parent)
	{
		if (Ctx->Function)
		{
			Chain.Add(Ctx->Function);
		}
	}
	FMaterialParameterMetadata OverrideMeta;
	for (int32 Index = Chain.Num() - 1; Index >= 0; --Index)
	{
		if (Chain[Index]->GetParameterOverrideValue(InOutMeta.Value.Type, ParameterName, OverrideMeta))
		{
			InOutMeta.Value = OverrideMeta.Value;
			return;
		}
	}
}

UMaterialExpression* FMaterialGraph::BeginTopExpression()
{
	const FExpressionKey Top = ExpressionStack.Last();
	EnterExpression(*this, Top);

	// Built means this is a stale duplicate, pop and bail. Otherwise transition Queued to
	// Building on first visit, marking the expression as a real ancestor for cycle detection.
	// Building means we're resuming after a deferral and continue as-is.
	EExpressionBuildState TopState;
	if (MIR::Find(ExpressionStates, Top, TopState))
	{
		if (TopState == EExpressionBuildState::Built)
		{
			ExpressionStack.Pop(EAllowShrinking::No);
			return nullptr;
		}
		if (TopState == EExpressionBuildState::Queued)
		{
			ExpressionStates.Add(Top, EExpressionBuildState::Building);
		}
	}

	Emitter.ResetState();
	bCurrentRequestsInputsOnDemand = Top.Expression->GetBuildParams().bOnDemandInputRequest;
	BuiltInputValues.Reset();

	// Auto-request all inputs unless the expression opts into on-demand input resolution.
	if (!bCurrentRequestsInputsOnDemand)
	{
		const int32 FirstDependencyIndex = ExpressionStack.Num();
		for (FExpressionInputIterator It { Top.Expression }; It; ++It)
		{
			RequestInputValue(It.Input);
		}

		if (bRestartTraversal)
		{
			RestartTraversal(*this);
			return nullptr;
		}

		// Keep LIFO processing in input-pin order without disturbing existing stack entries.
		Algo::Reverse(MakeArrayView(ExpressionStack).RightChop(FirstDependencyIndex));

		// If top expression on the stack changed, some new dependency was pushed. Defer.
		if (ExpressionStack.Last() != Top)
		{
			return nullptr;
		}
	}

	return Top.Expression;
}

void FMaterialGraph::EndTopExpression()
{
	if (bRestartTraversal)
	{
		RestartTraversal(*this);
		return;
	}

	// If the expression has a pending dependency, defer building it.
	if (Emitter.IsPending())
	{
		return;
	}
	else if (Emitter.IsInvalid())
	{
		// Backfill any output the Build() call didn't bind with FInvalid so downstream expressions
		// propagate the failure rather than treating it as a missing input.
		BindUnboundOutputs(MIR::FInvalid::Get());
	}
	else
	{
		// Populate the insight information about this expression pins.
		PushExpressionConnectionInsights(*this, Current.Expression);
	}

	// Take the top expression out of the stack as ready for analysis. Also mark it as built
	// (overwrites the Building entry created when the expression first entered BeginTopExpression).
	const FExpressionKey Top = Current;
	ExpressionStack.Pop();
	ExpressionStates.Add(Top, EExpressionBuildState::Built);
}

void FMaterialGraph::QueueExpression(UMaterialExpression* Expression)
{
	PushDependencyOnStack(*this, FExpressionKey{ Expression, Current.Context });
}

#endif // WITH_EDITOR
