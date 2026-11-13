// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MIR/MIRModuleGeneration.h"

#if WITH_EDITOR

#include "Algo/Reverse.h"
#include "Containers/ArrayView.h"
#include "Materials/MIR/MIRMetadataBuilder.h"
#include "Materials/MIR/MIRModule.h"
#include "Materials/MIR/MIRValues.h"
#include "Materials/MIR/MIRTypes.h"
#include "Materials/MIR/MIREmitter.h"
#include "Materials/MIR/MIRExtern.h"
#include "Materials/MIR/MIRInternal.h"
#include "Materials/MaterialAggregate.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialExpressionAbsorptionMediumMaterialOutput.h"
#include "Materials/MaterialExpressionMaterialAttributeLayers.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionNamedReroute.h"
#include "Materials/MaterialExpressionSingleLayerWaterMaterialOutput.h"
#include "Materials/MaterialExpressionThinTranslucentMaterialOutput.h"
#include "Materials/MaterialExpressionCustomOutput.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialSharedPrivate.h"
#include "Materials/MaterialToMIR.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "MaterialDomain.h"
#include "MaterialExpressionIO.h"
#include "MaterialShared.h"
#include "ShaderCompiler.h"
#include "Misc/ScopeExit.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialInsights.h"
#include "Math/Color.h"
#include "Engine/Texture.h"
#include "Misc/FileHelper.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RenderUtils.h"
#include "Materials/SubstrateTranslatorCommon.h"
#include "Engine/SubsurfaceProfile.h"

namespace MIR {

// Declare some property names referenced in multiple places below.
constexpr FStringView SubstrateFrontMaterialName = TEXTVIEW("SubstrateFrontMaterial");
constexpr FStringView SubstrateFrontMaterialFullySimplifiedName = TEXTVIEW("SubstrateFrontMaterialFullySimplified");

namespace Internal {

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
		return HashCombineAll(Position.OperatorIndex, static_cast<uint8>(Position.CompilationContext));
	}
};

// Identifies one build of an expression in FModuleBuilder. The same expression builds separately per subgraph
// instantiation, per Substrate operator position, per variant its consumers request (see FEmitter::TryInput) and, when
// breaking a loop, per requested output (see FModuleBuilder::TryBreakLoop).
struct FExpressionKey
{
	UMaterialExpression* Expression{};
	FSubgraphContext* Context{};
	FSubstratePosition Position; // MIR_TODO: the Substrate operator position is also chosen by the consumer (see TrySubstrateInput); consider folding it into Variant.
	uint64 Variant = 0;
	int32 RequestedOutput = INDEX_NONE;

	bool operator==(const FExpressionKey& Other) const = default;

	friend uint32 GetTypeHash(const FExpressionKey& Key)
	{
		return HashCombineAll(Key.Expression, Key.Context, Key.Position, Key.Variant, Key.RequestedOutput);
	}
};

// Identifies one value produced by an expression output in FModuleBuilder, see FExpressionKey.
struct FOutputKey
{
	const FExpressionOutput* Output{};
	FSubgraphContext* Context{};
	FSubstratePosition Position;
	uint64 Variant = 0;
	int32 RequestedOutput = INDEX_NONE;

	bool operator==(const FOutputKey& Other) const = default;

	friend uint32 GetTypeHash(const FOutputKey& Key)
	{
		return HashCombineAll(Key.Output, Key.Context, Key.Position, Key.Variant, Key.RequestedOutput);
	}
};

} // namespace Internal

// Main implementation struct for the MIR graph builder.
struct MIR::Internal::FModuleBuilder
{
	// Public builder interface that owns this implementation.
	MIR::FBuildModuleParams Params;

	// Target module being constructed.
	MIR::FModule* Module;

	explicit FModuleBuilder(const FBuildModuleParams& InParams)
		: Params(InParams)
		, Module(InParams.Emitter->Module)
		, Emitter(*InParams.Emitter)
		, ContextAllocator(InParams.UserData->Allocator)
	{
	}

	~FModuleBuilder()
	{
		Emitter.Expression = nullptr;
		Emitter.ModuleBuilder = nullptr;
		Params.SubstrateTranslatorData->ClearMIREmitter();
	}

	// Caller-owned IR value emitter used by expression Build() methods.
	MIR::FEmitter& Emitter;

	// Default zero-valued material attributes aggregate.
	MIR::FValue* DefaultMaterialAggregate;

	// Preview expression input for the material editor preview.
	FColorMaterialInput PreviewInput;

	// Substrate previews compile the selected tree, but display its preview color through emissive.
	bool bPreviewRootsSubstrateTree = false;

	// Caller-owned allocator for FSubgraphContext instances. It remains alive through analysis,
	// where deferred errors and value-source metadata read the context chains created here.
	FMemStackBase& ContextAllocator;

	// Root context (no subgraph, no parent), used for top-level expressions.
	FSubgraphContext* RootContext{};

	// Context currently being processed.
	FSubgraphContext* CurrentContext{};

	// Substrate position currently being processed, unset outside the Substrate tree.
	FSubstratePosition CurrentPosition;

	// Variant and single requested output currently being processed, see FExpressionKey.
	uint64 CurrentVariant = 0;
	int32 CurrentRequestedOutput = INDEX_NONE;

	// Expressions found on a loop, built once per requested output from then on, see TryBreakLoop.
	TSet<UMaterialExpression*> PerOutputExpressions;

	// Values the expression being built read from its inputs once a loop was broken, see PushInputConnectionInsight.
	TMap<const FExpressionInput*, MIR::FValue*> BuiltInputValues;

	// Set when a loop was broken; in-flight builds must be discarded before the traversal continues.
	bool bRestartTraversal = false;

	// Expression build stack, entries from any context interleave naturally.
	TArray<FExpressionKey> ExpressionStack;

	// Depth-first build state for each (expression, context, position) the builder has encountered.
	// Queued vs Building lets us tell a not-yet-visited stack entry apart from a true ancestor:
	// only Building entries are currently inside Build, so only those flag real cycles.
	enum class EExpressionBuildState : uint8
	{
		Queued,   // On the stack, BuildTopMaterialExpression has not entered Build yet
		Building, // BuildTopMaterialExpression has entered Build; dependencies still resolving
		Built,    // Build() ran to completion, output values bound
	};
	TMap<FExpressionKey, EExpressionBuildState> ExpressionStates;

	// Outcome of trying to enqueue an (expression, context, position) onto the build stack.
	enum class EPushResult : uint8
	{
		Pushed,  // first time we've seen it — now queued at the top of the stack
		Pending, // a sibling input just queued the same dep; wait for it to build
		Cycle,   // we've reached one of our own ancestors — the graph loops back on itself
		Built,   // already done; the value is ready to read from OutputValues
	};

	// Maps expression outputs to their produced IR values, keyed by context and Substrate position.
	TMap<FOutputKey, MIR::FValue*> OutputValues;

	// Maps an expression output to the source value it was pre-masked from, keyed by context and Substrate position.
	// Used in compatibility mode to honor legacy connection-mask form on source/consumer mask mismatches.
	TMap<FOutputKey, MIR::FValue*> PreMaskOutputValues;

	// Maps (SubgraphExpression, ParentContext) to the subgraph context for that instantiation.
	TMap<TPair<UMaterialExpression*, FSubgraphContext*>, FSubgraphContext*> SubgraphContexts;

	// Named reroute declarations whose input-wire connection insight has already been recorded.  A declaration is
	// bypassed during translation (usages read Declaration->Input directly) and its node is only built when its own
	// output pin is connected, so the edge feeding it is emitted from a usage instead and deduped across usages here.
	TSet<const UMaterialExpressionNamedRerouteDeclaration*> RerouteDeclarationInsightsRecorded;

	// Runs the build steps in order. Returns whether the module is still valid.
	bool Run()
	{
		Step_Initialize();

		if (!Step_BuildMaterialExpressionsToIRGraph())
		{
			return false;
		}

		if (!Step_BuildSubstrateFrontMaterialOutput())
		{
			return false;
		}

		if (!Step_RunPostBuildCallback())
		{
			return false;
		}

		return Step_EmitSetMaterialPropertyInstructions();
	}

	// Lets the caller emit root-level values before material property outputs.
	bool Step_RunPostBuildCallback()
	{
		if (!Params.Temporary_PostBuildCallback)
		{
			return true;
		}

		// Emissions in this step are synthesized by the caller; attribute them at root.
		Emitter.Expression = nullptr;
		ResetToRootScope();
		Params.MetadataBuilder->OnEnteredExpression(nullptr, RootContext);
		Params.Temporary_PostBuildCallback(Emitter);
		return Module->IsValid();
	}

	// Set up the module the emitter was constructed on, initialize the builder auxiliary data
	// and the emitter for IR values emission.
	//
	// Sets up everything needed before expression graph traversal can begin.
	void Step_Initialize()
	{
		Substrate::FSubstrateTranslatorData& SubstrateTranslatorData = *Params.SubstrateTranslatorData;

		// Set up the module
		Module->ShaderPlatform = Params.ShaderPlatform;
		Module->TargetPlatform = Params.TargetPlatform;
		Module->FeatureLevel = Params.FeatureLevel;
		Module->QualityLevel = Params.QualityLevel;
		Module->BlendMode = Params.MaterialSettings.BlendMode;
		Module->MaterialDomain = Params.MaterialSettings.MaterialDomain;

		// Declare the material entry points, see MIR::FMaterialEntryPoints.
		const int32 NumProperties = MaterialAttributesAggregate::GetMaterialProperties().Num();
		const MIR::FMaterialEntryPoints* EntryPoints = Module->UserData().SetNew<MIR::FMaterialEntryPoints>(MIR::FMaterialEntryPoints{
			.VertexStage = Module->AddEntryPoint(TEXTVIEW("VertexStage"), MIR::Stage_Vertex, 1),
			.PixelStage = Module->AddEntryPoint(TEXTVIEW("PixelStage"), MIR::Stage_Pixel, NumProperties),
			.ComputeStage = Module->AddEntryPoint(TEXTVIEW("ComputeStage"), MIR::Stage_Compute, NumProperties),
			.WorldPositionOffset = Module->AddEntryPoint(TEXTVIEW("WorldPositionOffset"), MIR::Stage_Vertex, 1),
			.VertexInterpolators = Module->AddEntryPoint(TEXTVIEW("VertexInterpolators"), MIR::Stage_Vertex),
		});

		// Setup the emitter
		Emitter.ModuleBuilder = this;
		Emitter.bIsPreviewMaterial = Params.bIsPreviewMaterial;
		Emitter.bValidationMode = Params.bValidationMode;
		Emitter.bCompatibilityMode = Params.bCompatibilityMode;
		Emitter.VertexInterpolatorsEntryPointIndex = EntryPoints->VertexInterpolators;
		Emitter.MaterialInterface = Params.MaterialInterface;
		Emitter.BaseMaterial = Params.MaterialInterface->GetBaseMaterial();
		Emitter.BuildUserDataPtr = Params.UserData;
		Emitter.StaticParameterSet = Params.StaticParameters;
		Emitter.ShaderMapId = Params.ShaderMapId;
		Emitter.SubstrateTranslatorData = Params.SubstrateTranslatorData;
		Emitter.MetadataBuilder = Params.MetadataBuilder;
		Params.MetadataBuilder->Setup(Params.TargetInsights);

		// Root scope for values emitted at the material level.
		RootContext = FSubgraphContext::Create(ContextAllocator, nullptr, NAME_None, nullptr, 0, {});
		ResetToRootScope();
		Params.MetadataBuilder->OnSubgraphContextCreated(RootContext, nullptr, nullptr);
		Params.MetadataBuilder->OnEnteredExpression(nullptr, RootContext);

		// Create an IR value to hold the material attributes aggregate default
		DefaultMaterialAggregate = MaterialToMIR::EmitDefaultMaterialAttributes(Emitter);

		// Set the preview input expression pin
		if (Params.PreviewExpression)
		{
			PreviewInput.Connect(Params.PreviewOutputIndex, Params.PreviewExpression);
		}


		// SUBSTRATE INITIALIZATION

		// Setup Substrate translator data to process the Substrate tree and simplification.
		FSubstrateCompilationConfig* SubstrateCompilationConfig = nullptr;	// SUBSTRATE_TODO: forward SubstrateCompilationConfig from compilation step to make substrate tab simplification preview work.
		if (SubstrateCompilationConfig)
		{
			SubstrateTranslatorData.SubstrateCompilationConfig = *SubstrateCompilationConfig;
		}
		SubstrateTranslatorData.Initialize(Params.MaterialInterface, Module->CompilationOutput, nullptr, &Emitter, Module);

		FMaterialShadingModelField MaterialShadingModels;

		// If the material is not preview and gets its shading model from material expressions and we have compiled one or more shading model expressions already, 
		// then use that shading model field instead. It's the most optimal set of shading models
		if (Params.PreviewExpression)
		{
			MaterialShadingModels = MSM_Unlit;
		}
		else if (Params.MaterialSettings.bIsShadingModelFromMaterialExpression)
		{
			// This also correctly fetches all shading models form the graphs since material rebuild the "ShadingModels" field.
			// SUBSTRATE_TODO It would be better to use Module->ShadingModelsFromCompilation gathered from the graph using static evaluation/switches but it is evaluated later.
			MaterialShadingModels = Params.MaterialSettings.ShadingModels;
		}
		else
		{
			MaterialShadingModels = Params.MaterialSettings.ShadingModels;
			UMaterialInterface::FilterOutPlatformShadingModels(Module->ShaderPlatform, MaterialShadingModels);
		}

		bool bDoClearFunctionStack = false;
		SubstrateTranslatorData.ProcessSubstrateTreeAndTopology(MaterialShadingModels, Params.PreviewExpression, bDoClearFunctionStack, Params.PreviewOutputIndex);

		bPreviewRootsSubstrateTree = PreviewInput.IsConnected() && SubstrateTranslatorData.FrontMaterialExpr == PreviewInput.Expression;
	}

	// Main step. It crawls the expression graph and calls the Build() function on each
	// visited expression in order to emit the IR values that implement that expression
	// semantics. At the end of this step the IR values graph has been built, but is still
	// missing the root SetMaterialProperty instructions.
	//
	// Main build loop, converts the material expression graph into IR values.
	bool Step_BuildMaterialExpressionsToIRGraph()
	{
		// Identify the material property output pins and push their value-producing
		// expressions onto the expression stack to start crawling from them.
		PushRootExpressionDependencies();

		do
		{
			while (!ExpressionStack.IsEmpty())
			{
				FMemMark MemMark { FMemStack::Get() };
				BuildTopMaterialExpression();
			}

			// Re-seeds root dependencies after each drain because DeclareSubgraph may have registered
			// new subgraph contexts that change how root inputs resolve (two-pass resolution).
			ResetToRootScope();
			PushRootExpressionDependencies();
		}
		while (Module->IsValid() && !ExpressionStack.IsEmpty());

		return Module->IsValid();
	}
	
	// Seeds the expression stack with the expressions linked to final material outputs.
	void PushRootExpressionDependencies()
	{
		// If we are processing from the Material Attributes output node, push that dependency here.
		if (Params.MaterialInterface->GetMaterial()->bUseMaterialAttributes)
		{
			FMaterialInputDescription Input;
			GetExpressionInputDescription(MP_MaterialAttributes, Input);
			RequestInputValue(Input.Input);

			// The node preview input is separate from the material attributes aggregate, so seed it explicitly.
			if (PreviewInput.IsConnected())
			{
				RequestInputValue(&PreviewInput);
			}
		}
		else
		{
			// Otherwise iterate over each individual material attribute pin and push its connected expression as a dependency.
			for (EMaterialProperty Property : MaterialAttributesAggregate::GetMaterialProperties())
			{
				// Ignore deactivated properties.
				if (!PropertyIsActiveInMaterial(Property))
				{
					continue;
				}

				// Read the material input associated to this property
				FMaterialInputDescription Input;
				GetExpressionInputDescription(Property, Input);

				// Push the connected expression to this material attribute input as a dependency, if any.
				RequestInputValue(Input.Input);
			}
		}

		// Push the custom output expressions to the dependency queue too.
		// Note: unfortunately the vertex interpolator expression derives from custom output (even if it isn't a custom output)
		// 	     as an artifact of the old translator. We're only interested in actual custom outputs, as vertex interpolators are
		//       handled differently. When the old translator is removed, make UMaterialExpressionVertexInterpolator a simple UMaterialExpression.
		for (UMaterialExpressionCustomOutput* Expression : Params.CustomOutputExpressions)
		{
			if (!Cast<UMaterialExpressionVertexInterpolator>(Expression))
			{
				PushDependencyOnStack(Expression, CurrentContext);
			}
		}
	}

	// Now that we have generated the IR for the front material output, we store it on a custom output used explicitly later in materials.
	// We also generate the IR for the fully simplified version of the front material output by building the Substrate tree again at
	// the root position of the SCC_FullySimplified context, which keys every Substrate node separately from its SCC_Default build.
	// Then a material shader can decide to use the normal of fully simplified materials based on SUBSTRATE_USE_FULLYSIMPLIFIED_MATERIAL from this single translated shader file.
	bool Step_BuildSubstrateFrontMaterialOutput()
	{
		Substrate::FSubstrateTranslatorData& SubstrateTranslatorData = *Params.SubstrateTranslatorData;

		// Emissions in this step are synthesized by the translator; attribute them at root.
		Emitter.Expression = nullptr;
		ResetToRootScope();
		Params.MetadataBuilder->OnEnteredExpression(/*OriginExpression*/ nullptr, RootContext);

		// Helper to retrieve the resolved FrontMaterial IR value via RequestInputValue, which can resolve through subgraph expressions.
		// Requested from the root scope, a SubstrateData producer resolves to the root operator of the given compilation context.
		//
		// Use the same two-pass treatment as the main build loop in Step_BuildMaterialExpressionsToIRGraph, because DeclareSubgraph
		// can register subgraph contexts that change how the input resolves. Drain and re-request until it settles.
		auto GetFrontMaterialValue = [this, &SubstrateTranslatorData](Substrate::ESubstrateCompilationContext CompilationContext) -> MIR::FValue*
		{
			FMaterialInputDescription FrontMaterialInputDesc;
			GetExpressionInputDescription(MP_FrontMaterial, FrontMaterialInputDesc);

			SubstrateTranslatorData.CurrentSubstrateCompilationContext = CompilationContext;
			ResetToRootScope();
			TOptional<MIR::FValue*> ValueOpt = RequestInputValue(FrontMaterialInputDesc.Input);

			while (!ValueOpt.IsSet() && Module->IsValid() && !ExpressionStack.IsEmpty())
			{
				// Drain fully.  Exiting early on error can trigger the check(bExpressionRequestsInputsOnDemand) assert in
				// MIR::FEmitter::TryInput, producing a fatal crash instead of reporting encountered errors normally.
				while (!ExpressionStack.IsEmpty())
				{
					FMemMark MemMark{ FMemStack::Get() };
					BuildTopMaterialExpression();
				}

				SubstrateTranslatorData.CurrentSubstrateCompilationContext = CompilationContext;
				ResetToRootScope();
				ValueOpt = RequestInputValue(FrontMaterialInputDesc.Input);
			}

			return ValueOpt.IsSet() ? ValueOpt.GetValue() : nullptr;
		};

		if (SubstrateTranslatorData.FrontMaterialExpr)
		{
			MIR::FValueRef SubstrateFrontMaterial = MIR::FValueRef(GetFrontMaterialValue(Substrate::ESubstrateCompilationContext::SCC_Default));
			Emitter.SetCustomOutputs(SubstrateFrontMaterialName, { &SubstrateFrontMaterial, 1 }, MIR::EMaterialOutputFrequency::PerPixel);

			MIR::FValueRef SubstrateFullySimplified = MIR::FValueRef(GetFrontMaterialValue(Substrate::ESubstrateCompilationContext::SCC_FullySimplified));
			Emitter.SetCustomOutputs(SubstrateFrontMaterialFullySimplifiedName, { &SubstrateFullySimplified, 1 }, MIR::EMaterialOutputFrequency::PerPixel);

			SubstrateTranslatorData.CurrentSubstrateCompilationContext = Substrate::ESubstrateCompilationContext::SCC_Default;
			ResetToRootScope();
		}

		// SubstrateFrontMaterial must always be registered when Substrate is enabled.
		// Because GeneratePixelInputInitializerHLSLCode() unconditionally references it.
		// Fall back to a default slab when no FrontMaterial or hidden conversion provided one.
		// Numeric previews bypass hidden conversion and need the same fallback.
		if (SubstrateTranslatorData.bSubstrateEnabled
			&& !SubstrateTranslatorData.FrontMaterialExpr
			&& (!SubstrateTranslatorData.bMaterialUsesRootNodeToSubstrateHiddenConversion || PreviewInput.IsConnected()))
		{
			MIR::FValueRef DefaultSlab = Emitter.SubstrateDefaultSlab();
			Emitter.SetCustomOutputs(SubstrateFrontMaterialFullySimplifiedName, { &DefaultSlab, 1 }, MIR::EMaterialOutputFrequency::PerPixel);
			Emitter.SetCustomOutputs(SubstrateFrontMaterialName, { &DefaultSlab, 1 }, MIR::EMaterialOutputFrequency::PerPixel);
		}

		return Module->IsValid();
	}

	// Returns the builder to the root material scope: root subgraph context and no Substrate position. Requests made from
	// here resolve SubstrateData producers to the root operator of the active compilation context.
	void ResetToRootScope()
	{
		CurrentContext = RootContext;
		SetCurrentVariant(0, INDEX_NONE);
		SetCurrentPosition(FSubstratePosition{});
	}

	// Makes Position the active Substrate position. The emitter resolves GetSubstrateOperator() against it, and the
	// translator data switches to its compilation context, which every Substrate emit function and lookup reads.
	void SetCurrentPosition(FSubstratePosition Position)
	{
		CurrentPosition = Position;
		Emitter.SubstrateOperatorIndex = Position.OperatorIndex;
		if (Position.IsSet())
		{
			Params.SubstrateTranslatorData->CurrentSubstrateCompilationContext = Position.CompilationContext;
		}
	}

	// Makes Variant and RequestedOutput the active ones, also exposing them to the expression through the emitter.
	void SetCurrentVariant(uint64 Variant, int32 RequestedOutput)
	{
		CurrentVariant = Variant;
		CurrentRequestedOutput = RequestedOutput;
		Emitter.Variant = Variant;
		Emitter.RequestedOutput = RequestedOutput;
	}

	// Root position of the Substrate tree in the given compilation context, unset when the topology pass registered no root.
	FSubstratePosition RootSubstratePosition(Substrate::ESubstrateCompilationContext CompilationContext) const
	{
		FSubstratePosition Position;
		Position.CompilationContext = CompilationContext;
		if (const FSubstrateOperator* RootOperator = Params.SubstrateTranslatorData->SubstrateCompilationContext[CompilationContext].SubstrateMaterialRootOperator)
		{
			Position.OperatorIndex = RootOperator->Index;
		}
		return Position;
	}

	// Position a SubstrateData producer is built at when requested from the current expression. Operator nodes name the
	// child position explicitly (their operator's LeftIndex or RightIndex), pass-through nodes such as reroutes, switches
	// and function calls inherit the requester's position, and a request from outside the Substrate tree (the FrontMaterial
	// pin, a MaterialAttributes node) resolves to the root of the active compilation context.
	FSubstratePosition ResolveChildSubstratePosition(int32 ChildOperatorIndex) const
	{
		if (ChildOperatorIndex != INDEX_NONE)
		{
			FSubstratePosition Position;
			Position.OperatorIndex = ChildOperatorIndex;
			Position.CompilationContext = CurrentPosition.IsSet() ? CurrentPosition.CompilationContext : Params.SubstrateTranslatorData->CurrentSubstrateCompilationContext;
			return Position;
		}
		if (CurrentPosition.IsSet())
		{
			return CurrentPosition;
		}
		return RootSubstratePosition(Params.SubstrateTranslatorData->CurrentSubstrateCompilationContext);
	}

	// Builds one expression from the top of the stack, or defers if its dependencies aren't ready.
	void BuildTopMaterialExpression()
	{
		const FExpressionKey Top = ExpressionStack.Last();
		Emitter.Expression = Top.Expression;
		CurrentContext = Top.Context;
		SetCurrentVariant(Top.Variant, Top.RequestedOutput);
		SetCurrentPosition(Top.Position);
		Params.MetadataBuilder->OnEnteredExpression(Top.Expression, Top.Context);

		// Built means this is a stale duplicate, pop and bail. Otherwise transition Queued to
		// Building on first visit, marking the expression as a real ancestor for cycle detection.
		// Building means we're resuming after a deferral and continue as-is.
		EExpressionBuildState TopState;
		if (MIR::Find(ExpressionStates, Top, TopState))
		{
			if (TopState == EExpressionBuildState::Built)
			{
				ExpressionStack.Pop(EAllowShrinking::No);
				return;
			}
			if (TopState == EExpressionBuildState::Queued)
			{
				ExpressionStates.Add(Top, EExpressionBuildState::Building);
			}
		}

		// Set the current expression to the emitter
		Emitter.State = MIR::FEmitter::EState::None;
		Emitter.bExpressionRequestsInputsOnDemand = Emitter.Expression->GetBuildParams().bOnDemandInputRequest;
		BuiltInputValues.Reset();

		// Auto-request all inputs unless the expression opts into on-demand input resolution.
		if (!Emitter.bExpressionRequestsInputsOnDemand)
		{
			const int32 FirstDependencyIndex = ExpressionStack.Num();
			for (FExpressionInputIterator It { Emitter.Expression }; It; ++It)
			{
				RequestInputValue(It.Input);
			}

			if (bRestartTraversal)
			{
				RestartTraversal();
				return;
			}

			// Keep LIFO processing in input-pin order without disturbing existing stack entries.
			Algo::Reverse(MakeArrayView(ExpressionStack).RightChop(FirstDependencyIndex));

			// If top expression on the stack changed, some new dependency was pushed. Defer.
			if (ExpressionStack.Last() != Top)
			{
				return;
			}
		}

		// Invoke the expression build function. This will perform semantic analysis, error reporting and
		// emit IR values for its outputs (which will flow into connected expressions inputs).
		Emitter.Expression->Build(Emitter);

		if (bRestartTraversal)
		{
			RestartTraversal();
			return;
		}

		// If the expression has a pending dependency, defer building it.
		if (Emitter.State == MIR::FEmitter::EState::Pending)
		{
			return;
		}
		else if (Emitter.State == MIR::FEmitter::EState::Error)
		{
			// Backfill any output the Build() call didn't bind with FInvalid so downstream expressions
			// propagate the failure rather than treating it as a missing input.
			for (FExpressionOutput& Output : Emitter.Expression->GetOutputs())
			{
				OutputValues.FindOrAdd({ &Output, CurrentContext, CurrentPosition, CurrentVariant, CurrentRequestedOutput }, MIR::FInvalid::Get());
			}
		}
		else
		{
			// Populate the insight information about this expression pins.
			PushExpressionConnectionInsights(Emitter.Expression);
		}

		// Take the top expression out of the stack as ready for analysis. Also mark it as built
		// (overwrites the Building entry created when the expression first entered this function).
		ExpressionStack.Pop();
		ExpressionStates.Add(Top, EExpressionBuildState::Built);
	}

	// Resolves the value for a given expression input. If the expression has declared a subgraph
	// scope (via Subgraph), resolves through to the mapped inner expression in the
	// subgraph context. Pushes unbuilt dependencies and returns an empty TOptional (caller should
	// defer). Returns TOptional with the value (possibly nullptr for disconnected inputs) when
	// available.
	// Variant selects the build of the producer to read, see FEmitter::TryInput.
	// A producer whose connected output carries SubstrateData is built at a Substrate operator position, see
	// ResolveChildSubstratePosition. SubstrateChildOperatorIndex names it explicitly, INDEX_NONE inherits.
	TOptional<MIR::FValue*> RequestInputValue(const FExpressionInput* Input, uint64 Variant = 0, int32 SubstrateChildOperatorIndex = INDEX_NONE)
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
		int32 CurrentOutputIndex = Input->GetConnectedOutputIndex();
		FExpressionOutput* Output = Expression->GetOutput(CurrentOutputIndex);
		FSubgraphContext* Context = CurrentContext;

		// A function call whose function failed to load has no outputs, so the stale link would silently read as unconnected.
		if (!Output && Expression->GetOutputs().IsEmpty())
		{
			FString Message = FString::Printf(TEXT("Input is connected to '%s', which has no outputs (Missing Material Function?)."), *Expression->GetName());
			Internal::AppendMissingPackageDependencies(Expression, Message);
			MIR::FValue* Error = Emitter.Error(Message);
			return Error;
		}

		FSubstratePosition Position;
		if (Expression->IsResultSubstrateMaterial(CurrentOutputIndex, {}))
		{
			Position = ResolveChildSubstratePosition(SubstrateChildOperatorIndex);
		}

		// Resolve through possible chain of registered subgraph scopes. A single expression may be the entry point of a nested subgraph.
		// Without iteratation here the second level would appear as a built expression with no output value. That would cause the build loop to stop too early.
		FSubgraphContext* SubgraphCtx;
		while (MIR::Find(SubgraphContexts, { Expression, Context }, SubgraphCtx))
		{
			if (CurrentOutputIndex >= SubgraphCtx->NumOutputs)
			{
				// Subgraph scope exists but output index is out of range, stale connection.
				// Builder-level resolution: no value slot to flow a deferred error through, so
				// report unconditionally in every profile, like the cycle error below.
				Internal::ReportError(Module, Expression, Context, FString::Printf(TEXT("Subgraph expression '%s': invalid output index %d."), *Expression->GetName(), CurrentOutputIndex));
				break;
			}
			const MIR::FSubgraphOutputMapping& OutputMapping = SubgraphCtx->Outputs[CurrentOutputIndex];
			if (!OutputMapping.Expression)
			{
				break;
			}
			Expression         = OutputMapping.Expression;
			Output             = OutputMapping.Expression->GetOutput(OutputMapping.OutputIndex);
			Context            = SubgraphCtx;
			CurrentOutputIndex = OutputMapping.OutputIndex;
		}

		// Only an on-demand expression chooses which inputs it reads, so only it can build a variant or a single output.
		// Any other expression's default build serves every request.
		uint64 ProducerVariant = 0;
		int32 ProducerRequestedOutput = INDEX_NONE;
		if ((Variant != 0 || !PerOutputExpressions.IsEmpty()) && Expression->GetBuildParams().bOnDemandInputRequest)
		{
			ProducerVariant = Variant;
			if (PerOutputExpressions.Contains(Expression))
			{
				ProducerRequestedOutput = CurrentOutputIndex;
			}
		}

		const FExpressionKey Key{ Expression, Context, Position, ProducerVariant, ProducerRequestedOutput };
		switch (PushDependencyOnStack(Key))
		{
			case EPushResult::Cycle:
				if (TryBreakLoop(Key))
				{
					return {};
				}
				Internal::ReportError(Module, Expression, Context, FString::Printf(TEXT("Loop detected in material expression graph involving this expression. Cycle: %s"), *FormatCycle(Key)));
				return MIR::FInvalid::Get();

			case EPushResult::Built:
			{
				const FOutputKey OutputKey{ Output, Context, Position, ProducerVariant, ProducerRequestedOutput };
				MIR::FValue** ValuePtr = OutputValues.Find(OutputKey);
				MIR::FValue* Value = ValuePtr ? *ValuePtr : nullptr;

				if (ValuePtr && Params.TargetInsights && !PerOutputExpressions.IsEmpty())
				{
					BuiltInputValues.Add(Input, *ValuePtr);
				}

				if (Emitter.IsCompatibilityMode())
				{
					Value = ApplyLegacyComponentMask(Input, OutputKey, Value);
				}

				return Value;
			}

			default:
				return {};
		}
	}

	// Compatibility mode only: honor the legacy connection-mask form.
	// When Input->Mask is set with MaskR/G/B/A flags that mismatch the connected output's natural mask
	// flags, the asset was serialized with a stale mask (see VER_UE4_FIX_REFRACTION_INPUT_MASKING).
	// Legacy translation applies the input mask AFTER resolving OutputIndex against the upstream value.
	// MIR pre-masks at producer time, so to mirror legacy we re-fetch the unmasked source and apply
	// Input->Mask as a swizzle. Returns the remapped value when the legacy mask applies, or the
	// original value otherwise.
	MIR::FValue* ApplyLegacyComponentMask(FExpressionInput const* Input, FOutputKey const& OutputKey, MIR::FValue* Value)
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

		MIR::FValue** PreMaskValue = PreMaskOutputValues.Find(OutputKey);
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
			return Emitter.Swizzle(MIR::FValueRef{*PreMaskValue, Input}, SwizzleMask);
		}
		return Value;
	}

	// Registers the current expression as a subgraph with its own scope.
	void DeclareSubgraph(FName Name, int32 NumInputs, TConstArrayView<MIR::FSubgraphOutputMapping> Outputs, FMaterialParameterInfo const& ParameterOwner = FMaterialParameterInfo{})
	{
		// A subgraph is instantiated once per (expression, parent context) whatever Substrate positions request it. Once
		// declared, RequestInputValue resolves through the scope to the inner expressions and never pushes the declaring
		// expression again, but two positions can queue it before either has built. Keep the first scope so that values
		// bound under it stay reachable.
		if (SubgraphContexts.Contains({ Emitter.Expression, CurrentContext }))
		{
			return;
		}

		FSubgraphContext* Ctx = FSubgraphContext::Create(ContextAllocator, Emitter.Expression, Name, CurrentContext, NumInputs, Outputs, ParameterOwner);
		SubgraphContexts.Add({Emitter.Expression, CurrentContext}, Ctx);
		Params.MetadataBuilder->OnSubgraphContextCreated(Ctx, CurrentContext, Emitter.Expression);
	}

	// Returns the parameter owner of the nearest ancestor subgraph context with a non-global association,
	// or a default GlobalParameter FMaterialParameterInfo if no layer/blend scope is active.
	FMaterialParameterInfo GetCurrentParameterOwner() const
	{
		for (FSubgraphContext const* Ctx = CurrentContext; Ctx; Ctx = Ctx->Parent)
		{
			if (Ctx->ParameterOwner.Association != EMaterialParameterAssociation::GlobalParameter)
			{
				return Ctx->ParameterOwner;
			}
		}
		return FMaterialParameterInfo{};
	}

	// Fetches the value from the subgraph expression's input pin at the given index, resolving in the parent scope.
	TOptional<MIR::FValue*> RequestSubgraphInputValue(int32 InputIndex, uint64 Variant = 0)
	{
		FSubgraphContext* SubgraphCtx = CurrentContext;
		if (!SubgraphCtx->SubgraphExpression)
		{
			return nullptr; // Not inside a subgraph scope.
		}

		const FExpressionInput* SubgraphInput = SubgraphCtx->SubgraphExpression->GetInput(InputIndex);
		if (!SubgraphInput)
		{
			return nullptr; // Invalid index.
		}

		// Request the value in the parent scope.
		CurrentContext = SubgraphCtx->Parent;
		TOptional<MIR::FValue*> Result = RequestInputValue(SubgraphInput, Variant);
		CurrentContext = SubgraphCtx;

		// Push a parent-side connection insight so the edge into the subgraph expression gets colored.
		// Only for top-level subgraphs (parent is root), and only once per input (tracked via bitfield).
		if (SubgraphCtx->Parent == RootContext && Result.IsSet() && Result.GetValue() && SubgraphInput->Expression)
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
				Params.MetadataBuilder->OnConnection(SubgraphCtx->SubgraphExpression, InputIndex, SubgraphInput->Expression, SubgraphInput->OutputIndex, Result.GetValue(), /*ConsumerValue*/ nullptr);
			}
		}

		return Result;
	}

	// Formats the cycle as a callstack: error Expression, then its consumers walked outward, closed back on the target.
	FString FormatCycle(const FExpressionKey& CycleTarget)
	{
		auto FormatExpressionLine = [](int32 CycleIndex, const FExpressionKey& Key) -> FString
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

			TArray<const FSubgraphContext*, TInlineAllocator<8>> Chain;
			for (const FSubgraphContext* C = Key.Context; C; C = C->Parent)
			{
				if (C->SubgraphExpression)
				{
					Chain.Add(C);
				}
			}

			if (!Chain.IsEmpty())
			{
				Line.Append(TEXT(" (CalledFrom: "));
				for (int32 i = Chain.Num() - 1; i >= 0; --i)
				{
					if (i != Chain.Num() - 1)
					{
						Line.Append(TEXT(" -> "));
					}
					const FSubgraphContext* C = Chain[i];
					Line.Append(C->Name.IsNone() ? C->SubgraphExpression->GetName() : C->Name.ToString());
				}
				Line.Append(TEXT(")"));
			}
			return Line;
		};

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
			EExpressionBuildState State;
			if (MIR::Find(ExpressionStates, ExpressionStack[Index], State) && State == EExpressionBuildState::Building)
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
	bool TryBreakLoop(const FExpressionKey& CycleTarget)
	{
		if (!Params.bBreakLoopsPerOutput)
		{
			return false;
		}

		bool bAddedAny = false;
		auto AddIfSplittable = [this, &bAddedAny](UMaterialExpression* Expression)
		{
			if (Expression->GetBuildParams().bOnDemandInputRequest && Expression->GetOutputs().Num() > 1)
			{
				bool bAlreadyInSet = false;
				PerOutputExpressions.Add(Expression, &bAlreadyInSet);
				bAddedAny |= !bAlreadyInSet;
			}
		};

		// The cycle is the target plus the expressions still building above its last stack entry, see FormatCycle.
		AddIfSplittable(CycleTarget.Expression);
		const int32 TargetIndex = ExpressionStack.FindLast(CycleTarget);
		for (int32 Index = TargetIndex + 1; TargetIndex != INDEX_NONE && Index < ExpressionStack.Num(); ++Index)
		{
			EExpressionBuildState State;
			if (MIR::Find(ExpressionStates, ExpressionStack[Index], State) && State == EExpressionBuildState::Building)
			{
				AddIfSplittable(ExpressionStack[Index].Expression);
			}
		}

		// In-flight builds may be waiting on keys that now resolve per output, so they get discarded once
		// BuildTopMaterialExpression unwinds, see RestartTraversal.
		bRestartTraversal = bAddedAny;
		return bAddedAny;
	}

	// Discards the in-flight builds, keeping everything already built. The build loops re-request their roots once the
	// stack is empty, which traverses the graph again with the new per-output expressions.
	void RestartTraversal()
	{
		for (const FExpressionKey& Key : ExpressionStack)
		{
			EExpressionBuildState State;
			if (MIR::Find(ExpressionStates, Key, State) && State != EExpressionBuildState::Built)
			{
				ExpressionStates.Remove(Key);
			}
		}
		ExpressionStack.Reset();
		bRestartTraversal = false;
	}

	EPushResult PushDependencyOnStack(UMaterialExpression* Expression, FSubgraphContext* Context)
	{
		return PushDependencyOnStack(FExpressionKey{ Expression, Context, FSubstratePosition{} });
	}

	// Enqueues the (Expression, Context, Position) key for building if it isn't already known, and classifies the
	// result for the caller, distinguishing already-built deps, ancestors (cycles), and fresh
	// pushes. A Queued entry deep in the stack is re-pushed so it surfaces before the caller
	// resumes; only Building entries represent true ancestors.
	EPushResult PushDependencyOnStack(const FExpressionKey& Key)
	{
		EExpressionBuildState State;
		if (MIR::Find(ExpressionStates, Key, State))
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
			if (!ExpressionStack.IsEmpty() && ExpressionStack.Last() == Key)
			{
				// Already at the top, a sibling input request just pushed it.
				return EPushResult::Pending;
			}
			// Lower in the stack (pushed by an earlier sibling of an ancestor). Push a duplicate
			// so it becomes the new top and gets processed before we resume; the older entry is
			// reaped when it next reaches the top, by which point its state will be Built.
			ExpressionStack.Push(Key);
			return EPushResult::Pushed;
		}
		ExpressionStates.Add(Key, EExpressionBuildState::Queued);
		ExpressionStack.Push(Key);
		return EPushResult::Pushed;
	}

	// Materials dont have a final "output expression", so this step grabs the values flowing
	// into the material property output pins (if any) and generates SetMaterialProperty instructions
	// handling details such as default values, preview material expression, etc.
	//
	// Bridges the expression graph to the shader, assigns built values to material output properties.
	//
	// MIR_TODO: move to MaterialTranslator.cpp, material outputs are a frontend concept.
	bool Step_EmitSetMaterialPropertyInstructions()
	{
		Substrate::FSubstrateTranslatorData& SubstrateTranslatorData = *Params.SubstrateTranslatorData;

		// Emissions in this step are synthesized by the translator; attribute them at root.
		Emitter.Expression = nullptr;
		ResetToRootScope();
		Params.MetadataBuilder->OnEnteredExpression(nullptr, RootContext);

		// First, if the material is flagged to use the material attributes aggregate, read its value now
		// so that we can extract its individual attributes later.
		MIR::FValue* MaterialAttributesValue = nullptr;
		if (Emitter.BaseMaterial->bUseMaterialAttributes)
		{
			FMaterialInputDescription InputDesc;
			GetExpressionInputDescription(MP_MaterialAttributes, InputDesc);

			// Fetch the value from the material attributes input.
			MaterialAttributesValue = RequestInputValue(InputDesc.Input).Get(nullptr);
			if (!MaterialAttributesValue)
			{
				MaterialAttributesValue = DefaultMaterialAggregate;
			}

			// Make sure a valid value is present and it is of the correct type. A poison-typed value
			// carries its own deferred error, which reports when the root is analyzed: do not pile a
			// misleading type-mismatch diagnostic on top of it.
			check(!MaterialAttributesValue->IsInvalid());

			if (!MaterialAttributesValue->Type.IsPoison() && !MaterialToMIR::IsMaterialAttributes(Emitter, MaterialAttributesValue->Type))
			{
				Module->AddError(nullptr, FString::Printf(TEXT("Expression connected to the MaterialAttributes material output is not a MaterialAttributes value (it is a '%s' instead)."), *MaterialAttributesValue->Type.GetSpelling()));
			}

			// Push insight for the MaterialAttributes connection itself so the edge colorizes.
			// The consumer is the material output rather than an expression, so there is no consumer value.
			Params.MetadataBuilder->OnConnection(Params.MaterialInterface->GetMaterial(), (int32)MP_MaterialAttributes, InputDesc.Input->Expression, InputDesc.Input->OutputIndex, MaterialAttributesValue, /*ConsumerValue*/ nullptr);
		}

		// The declared models narrowed to what this platform actually compiles.
		FMaterialShadingModelField PlatformShadingModels = Params.MaterialSettings.ShadingModels;
		UMaterialInterface::FilterOutPlatformShadingModels(Module->GetShaderPlatform(), PlatformShadingModels);
		if (PreviewInput.IsConnected())
		{
			PlatformShadingModels = MSM_Unlit;
		}

		for (EMaterialProperty Property : MaterialAttributesAggregate::GetMaterialProperties())
		{
			// Skip CustomizedUV slots that aren't enabled as there is no output to emit for these.
			if (Property >= MP_CustomizedUVs0 + Emitter.BaseMaterial->NumCustomizedUVs && Property <= MP_LastCustomizedUVs)
			{
				continue;
			}

			// Get the input description of this material property (input, type, default value, etc).
			FMaterialInputDescription InputDesc;
			GetExpressionInputDescription(Property, InputDesc);

			// This holds the value being set to this property.
			MIR::FValue* PropertyValue = nullptr;

			MIR::FValue* BakedPropertyValue = BuildBakedPropertyValue(Property, InputDesc, MaterialAttributesValue);

			// Only evaluate expressions for properties that are active for the current blend mode.
			// Inactive properties will skip expression evaluation and leave PropertyValue as nullptr. Then we fall through to the default value path below.
			// SetMaterialOutput is still emitted so the shader variable is always initialized.
			bool bIsPropertyActive = (Property == MP_ShadingModel) || IsPropertyActiveForPlatform(Property);
			if (PreviewInput.IsConnected())
			{
				// The node preview flows through the emissive channel and neutralizes the rest of the material.
				bIsPropertyActive = Property == MP_EmissiveColor;
			}
			if (bIsPropertyActive && !BakedPropertyValue)
			{
				// If the material attributes value is valid, extract this property attribute from the material attributes aggregate value
				// and manually flow it into the this property material expression input pin.
				// The node preview value supersedes the aggregate's emissive slot when a preview is active.
				if (MaterialAttributesValue && !(Property == MP_EmissiveColor && PreviewInput.IsConnected()))
				{
					// For Substrate hidden conversion (legacy materials), the aggregate's FrontMaterial slot is an empty default.
					// Leave PropertyValue null so BuildSubstrateFrontMaterialIRFromRootNodeHiddenConversion fills it in below.
					if (!(Property == MP_FrontMaterial && SubstrateTranslatorData.bMaterialUsesRootNodeToSubstrateHiddenConversion))
					{
						PropertyValue = Emitter.Subscript(MaterialAttributesValue, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property));
					}
				}
				else
				{
					// Otherwise grab the value from the individual attribute pin.
					PropertyValue = RequestInputValue(InputDesc.Input).Get(nullptr);

					// Compatibility mode: the legacy translator compiles a MaterialAttributes value wired into a property pin as that property's attribute.
					if (Emitter.IsCompatibilityMode() && PropertyValue && MaterialToMIR::IsMaterialAttributes(Emitter, PropertyValue->Type))
					{
						PropertyValue = Emitter.Subscript(PropertyValue, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property));
					}
				}
			}
			
			// Determine the value to assign to this material attribute "SetMaterialOutput" instruction
			if (BakedPropertyValue)
			{
				PropertyValue = BakedPropertyValue;
			}
			else if (Property == MP_ShadingModel && (!Params.MaterialSettings.bIsShadingModelFromMaterialExpression || PreviewInput.IsConnected()))
			{
				// Don't use shading model coming from expressions if the material states a shading model explicitly, intead of setting it "FromMaterialExpression".
				// Take the platform filtered set, not the declared one.
				PropertyValue = Emitter.ConstantInt(PlatformShadingModels.GetFirstShadingModel());
			}
			else if (PropertyValue)
			{
				// Case when the value to assigne to the material attribute is given.

				// If this property is the emissive color and we're previewing the material, apply gamma correction to the previewed value.
				if (Property == MP_EmissiveColor && PreviewInput.IsConnected())
				{
					if (PropertyValue->Type.IsSubstrateData())
					{
						PropertyValue = Emitter.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float3, TEXT("$0.PreviewColor") }, MIR::FValueRef(PropertyValue));
					}

					MIR::FValue* Zero = Emitter.ConstantZero(MIR::EScalarKind::Float);

					// Get preview expression back into gamma corrected space, as DrawTile does not do this adjustment.
					if (!Params.bPreviewLinear)
					{
						PropertyValue = Emitter.Pow(Emitter.Max(PropertyValue, Zero), Emitter.ConstantFloat(1.0f / 2.2f));
					}
					else
					{
						// Without the gamma math, nothing demotes a large world coordinate value to the float the output takes.
						PropertyValue = Emitter.CastToFloatKind(PropertyValue);
					}

					// Preview should display scalars as red, so if this is a scalar, create a vector padded with zeroes
					if (PropertyValue->Type.IsScalar())
					{
						PropertyValue = Emitter.Vector3(PropertyValue, Zero, Zero);
					}
					else if (Params.bPreviewLinear && PropertyValue->Type.IsVector(2))
					{
						PropertyValue = Emitter.Vector3(Emitter.Subscript(PropertyValue, 0), Emitter.Subscript(PropertyValue, 1), Zero);
					}
					else if (Params.bPreviewLinear && PropertyValue->Type.IsVector(4))
					{
						PropertyValue = Emitter.Swizzle(PropertyValue, MIR::FSwizzleMask::XYZ());
					}
				}
				else if (Property == MP_FrontMaterial)
				{
					// FrontMaterial must receive a SubstrateData value.
					if (!PropertyValue->Type.IsSubstrateData())
					{
						PropertyValue = Emitter.Error(PropertyValue, TEXT("FrontMaterial must receive a SubstrateData value. Connect a Substrate BSDF node to this input."));
					}
				}
				else
				{
					// If a value is flowing in through the connection, cast it to this material attribute type and assign it.
					MIR::FType OutputArgType = MIR::FType::FromShaderType(InputDesc.Type);
					PropertyValue = Emitter.Cast(PropertyValue, OutputArgType);
				}
			}
			else if (IsMaterialPropertyCustomizedUV(Property))
			{
				// To keep backwards compatibility with the old translator, a CustomUV attribute pin with no given value
				// does not default to (0,0) (as it should) but to the uncustomized texture coordinate. If we find a customized UV
				// attribute with no value, simply don't emit it entirely. This will default to the default texture coordinates.
				continue;
			}
			else if (Property == MP_FrontMaterial && PreviewInput.IsConnected())
			{
				// Node previews display through the Substrate material-preview export, which overrides the
				// output with the emissive channel, so the front material is a null Substrate material like
				// in the legacy translator's preview resource.
				PropertyValue = Emitter.SubstrateDefaultSlab();
			}
			else if (Property == MP_FrontMaterial && PropertyValue == nullptr && SubstrateTranslatorData.bMaterialUsesRootNodeToSubstrateHiddenConversion)
			{
				// Under Substrate hidden conversion, the material is legacy, so the aggregate's FrontMaterial slot is an empty
				// default, and the front material should be constructed from the root material outputs (or material attributes
				// will have been provided if bUseMaterialAttributes is set on the material).
				PropertyValue = BuildSubstrateFrontMaterialIRFromRootNodeHiddenConversion(MaterialAttributesValue);
			}
			else if (bIsPropertyActive && (Property != MP_Normal || Emitter.BaseMaterial->bTangentSpaceNormal) && InputDesc.bUseConstant && UE::MaterialTranslatorUtils::IsValidPropertyForInlineConst(Property))
			{
				// If the input is marked to use a constant, assign this output to the specified constant value.
				// Exception: a world-space Normal (bTangentSpaceNormal == false) ignores the inline constant and
				// falls through to its default value (the vertex normal).

				// TWOSIDEDFOLIAGE_SUBSURFACECOLOR_HACK : mirror FColorMaterialInput::CompileWithDefault, where TwoSidedFoliage swaps the generic SubsurfaceColor default for black
				bool bIsGenericSubsurfaceColorDefault = false;
				if (Property == MP_SubsurfaceColor)
				{
					const FLinearColor ConstantColor = InputDesc.ConstantValue.AsLinearColor();
					bIsGenericSubsurfaceColorDefault = (FLinearColor(ConstantColor.R, ConstantColor.G, ConstantColor.B, 0.f) == FLinearColor(FMaterialAttributeDefinitionMap::GetDefaultValue(MP_SubsurfaceColor)));
				}

				PropertyValue = bIsGenericSubsurfaceColorDefault ? Emitter.SubsurfaceColorDefault() : Emitter.ConstantFromShaderValue(InputDesc.ConstantValue);
			}
			else
			{
				// Otherwise, fallback to assigning this material output to its default value.
				PropertyValue = Emitter.Subscript(DefaultMaterialAggregate, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property));
			}
			
			// Quit if some error occurred in the operations above.
			if (!Module->IsValid())
			{
				return false;
			}

			// The value being set to this material output is now valid.
			check(PropertyValue);

			// Add support for lerp to selection color for PC development builds. Like the legacy proxies, bakes leave it out.
			if (Property == MP_EmissiveColor &&
				!BakedPropertyValue &&
				Module->GetMaterialDomain() != MD_Volume &&
				UE::MaterialTranslatorUtils::IsDevelopmentFeatureEnabled(NAME_SelectionColor, Module->GetShaderPlatform(), Params.MaterialInterface->GetMaterial()))
			{
				MIR::FValue* SelectionColor = Emitter.NamedPrimitiveUniform(NAME_SelectionColor, Emitter.ConstantFloat4(UE::Math::TVector4<float>{ 0.f, 0.f, 0.f, 0.f }));
				PropertyValue = Emitter.Lerp(PropertyValue, Emitter.Swizzle(SelectionColor, MIR::FSwizzleMask::XYZ()), Emitter.Subscript(SelectionColor, 3));
			}
			// Append refraction depth bias to refraction for translucent and single layer water materials
			else if (Property == MP_Refraction && (IsTranslucentBlendMode(Params.MaterialSettings.BlendMode) || PlatformShadingModels.HasShadingModel(MSM_SingleLayerWater)))
			{
				MIR::FValueRef RefractionDepthBias = Emitter.NamedPrimitiveUniform(FName(TEXT("RefractionDepthBias")), Emitter.ConstantFloat(Emitter.BaseMaterial->RefractionDepthBias));
				PropertyValue = Emitter.Vector3(Emitter.CastToFloat(PropertyValue, 2), RefractionDepthBias);
			}
			// Non-distortion blend modes don't consume refraction.
			else if (Property == MP_Refraction)
			{
				PropertyValue = Emitter.ConstantFloat3({ 0.0f, 0.0f, 0.0f });
			}
			// Pack SubsurfaceColor (float3) with SubsurfaceProfile ID (float1) into float4.
			else if (Property == MP_SubsurfaceColor)
			{
				const bool bCompilesSubsurface = Module->GetMaterialDomain() == MD_Volume
					|| (Module->GetMaterialDomain() == MD_Surface && IsSubsurfaceShadingModel(PlatformShadingModels));
				if (bCompilesSubsurface)
				{
					MIR::FValueRef ColorRGB = Emitter.Swizzle(PropertyValue, MIR::FSwizzleMask::XYZ());
					MIR::FValueRef ProfileParam = Emitter.CastToFloat(Emitter.NamedPrimitiveUniform(SubsurfaceProfile::GetSubsurfaceProfileParameterName(), Emitter.ConstantFloat(1.0f)), 1);
					PropertyValue = Emitter.Vector4(ColorRGB, ProfileParam);
				}
				else
				{
					PropertyValue = Emitter.ConstantFloat4(UE::Math::TVector4<float>{ 0.0f, 0.0f, 0.0f, 0.0f });
				}
			}
			
			// Quit if some error occurred in the operations above.
			if (!Module->IsValid())
			{
				return false;
			}

			// Emit the SetMaterialProperty instruction
			MIR::FValue* OutputArg = Emitter.Private_SetMaterialOutput(Property, PropertyValue);

			// Finally, push this connection insight.  Record it against OutputArg (not PropertyValue), which is the
			// output after StageSwitch peeling was applied (pixel or vertex specific output).  This is the value
			// that entry point precision analysis actually occurs on, while the original StageSwitch never gets
			// precision markup set on it.  As above, the consumer is the material output, so no consumer value is
			// available as a precision fallback.
			Params.MetadataBuilder->OnConnection(Params.MaterialInterface->GetMaterial(), (int32)Property, InputDesc.Input->Expression, InputDesc.Input->OutputIndex, OutputArg, /*ConsumerValue*/ nullptr);
		}

		if (MaterialAttributesValue)
		{
			EmitMaterialAttributesCustomOutputs(MaterialAttributesValue);
		}

		return Module->IsValid();
	}

	// Emit SetCustomOutputs for custom attributes set on the root MaterialAttributes value.
	// Groups already registered by dedicated UMaterialExpression*CustomOutput nodes take precedence.
	// Sibling slots in a touched group are guaranteed non-null by UMaterialExpressionSetMaterialAttributes::Build,
	// which backfills registered defaults for any siblings the user did not explicitly assign.
	//
	// MIR_TODO: move to MaterialTranslator.cpp, custom outputs are a frontend concept.
	void EmitMaterialAttributesCustomOutputs(MIR::FValue* MaterialAttributesValue)
	{
		TArray<FMaterialCustomOutputAttributeDefinition> CustomAttribs;
		FMaterialAttributeDefinitionMap::GetCustomAttributeList(CustomAttribs);
		const MIR::FAggregate* MaterialAttributes = MaterialToMIR::GetMaterialAttributesAggregate(Emitter);

		// Custom-output slots are the tail of the aggregate, in CustomAttribs order.
		const int32 FirstCustomSlot = MaterialAttributes->Attributes.Num() - CustomAttribs.Num();

		// Custom-output slots are Optional attributes, left unset unless assigned. If none was assigned anywhere in this
		// build, there is nothing to emit.
		const uint64 NonNullAttributesMask = Emitter.NonNullAttributesMasks.FindRef(MaterialAttributes);
		if (CustomAttribs.IsEmpty() || (NonNullAttributesMask >> FirstCustomSlot) == 0)
		{
			return;
		}

		// On a composite we can inspect components directly, otherwise fall back to the emitter bitmask.
		MIR::FComposite* Composite = MIR::As<MIR::FComposite>(MaterialAttributesValue);
		auto IsSlotConnected = [&](int32 SlotIndex) -> bool
		{
			return Composite
				? Composite->GetComponents()[SlotIndex] != nullptr
				: (NonNullAttributesMask & (1ull << SlotIndex)) != 0;
		};

		// Each unique ExpressionClass is one custom-output group. Visit each class at most once.
		TArray<UClass*, TInlineAllocator<8>> SeenClasses;
		for (int32 First = 0; First < CustomAttribs.Num(); ++First)
		{
			UClass* GroupClass = CustomAttribs[First].CustomOutputExpressionStaticClass;
			if (!GroupClass || SeenClasses.Contains(GroupClass))
			{
				continue;
			}
			SeenClasses.Add(GroupClass);

			// Pull out the attribs belonging to this group, the max OutputIndex, and whether any slot is connected.
			TArray<int32, TInlineAllocator<4>> GroupIndices;
			int32 MaxOutputIndex = -1;
			bool bAnyConnected = false;
			for (int32 i = First; i < CustomAttribs.Num(); ++i)
			{
				if (CustomAttribs[i].CustomOutputExpressionStaticClass != GroupClass)
				{
					continue;
				}
				GroupIndices.Add(i);
				MaxOutputIndex = FMath::Max(MaxOutputIndex, CustomAttribs[i].OutputIndex);
				bAnyConnected |= IsSlotConnected(FirstCustomSlot + i);
			}
			if (!bAnyConnected)
			{
				continue;
			}

			// Custom-output FunctionNames are "Get"-prefixed (e.g. "GetBentNormal", "GetClearCoatBottomNormal");
			// strip that prefix to recover the bare group name the UMaterialExpression*CustomOutput nodes register
			// (e.g. "BentNormal"), so the bAlreadyEmitted dedup below matches.  The HLSL backend re-adds "Get".
			FStringView GroupName(CustomAttribs[First].FunctionName);
			if (GroupName.StartsWith(TEXT("Get"), ESearchCase::CaseSensitive))
			{
				GroupName.RightChopInline(3);
			}

			// Defer to dedicated UMaterialExpression*CustomOutput nodes if they already emitted this group.
			bool bAlreadyEmitted = false;
			for (MIR::FModule::FCustomOutputGroup const& Existing : Module->GetCustomOutputGroups())
			{
				if (Existing.Name == GroupName)
				{
					bAlreadyEmitted = true;
					break;
				}
			}
			if (bAlreadyEmitted)
			{
				continue;
			}

			// TTemporaryArray hands back uninitialized memory.
			MIR::TTemporaryArray<MIR::FValueRef> Args{ MaxOutputIndex + 1 };
			Args.Zero();
			EShaderFrequency Frequency = SF_Pixel;
			for (int32 i : GroupIndices)
			{
				FMaterialCustomOutputAttributeDefinition const& Attr = CustomAttribs[i];
				Args[Attr.OutputIndex] = Emitter.Cast(
					Emitter.Subscript(MaterialAttributesValue, FirstCustomSlot + i),
					MaterialToMIR::TypeFromMaterialValue(Emitter, Attr.ValueType)); // MIR_TODO dependency on MaterialToMIR temporary, soon to be removed.
				Frequency = Attr.ShaderFrequency;
			}

			Emitter.SetCustomOutputs(GroupName, Args,
				Frequency == SF_Vertex
					? MIR::EMaterialOutputFrequency::PerVertex
					: MIR::EMaterialOutputFrequency::PerPixel);
		}
	}

	// Synthesizes a Substrate slab for non-Substrate materials by converting legacy root properties.
	// MaterialAttributesValue is the built MP_MaterialAttributes aggregate when the material has
	// bUseMaterialAttributes set, taking precedence over the root property pins in that case.
	MIR::FValue* BuildSubstrateFrontMaterialIRFromRootNodeHiddenConversion(MIR::FValue* MaterialAttributesValue)
	{
		Substrate::FSubstrateTranslatorData& SubstrateTranslatorData = *Params.SubstrateTranslatorData;

		MIR::FValue* FrontMaterialPropertyValue = Emitter.SubstrateDefaultSlab();

		{
			UMaterialInterface* MaterialInterface = SubstrateTranslatorData.GetMaterialInterface();
			UMaterial* BaseMaterial = MaterialInterface ? MaterialInterface->GetMaterial() : nullptr;
			UMaterialEditorOnlyData* EditorOnlyData = BaseMaterial ? BaseMaterial->GetEditorOnlyData() : nullptr;
			const EMaterialDomain Domain = Module->GetMaterialDomain();

			// Queue connected root-node inputs and drive the build loop to completion before the BuildCommon calls below read them.
			// PushRootExpressionDependencies() treats a hidden converted material as Substrate (FrontMaterial is the only "active" property).
			// Breaking a loop (see TryBreakLoop) restarts the traversal and drops the queued inputs, so queue them again.
			auto BuildInputDependencies = [this](TConstArrayView<FExpressionInput*> Inputs)
			{
				int32 NumPerOutputExpressions;
				do
				{
					NumPerOutputExpressions = PerOutputExpressions.Num();
					for (FExpressionInput* Input : Inputs)
					{
						if (Input && Input->GetTracedInput().Expression)
						{
							RequestInputValue(Input);
						}
					}

					// Drain fully.  Exiting early on error can trigger the check(bExpressionRequestsInputsOnDemand) assert in
					// MIR::FEmitter::TryInput, producing a fatal crash instead of reporting encountered errors normally.
					while (!ExpressionStack.IsEmpty())
					{
						FMemMark MemMark{ FMemStack::Get() };
						BuildTopMaterialExpression();
					}

					// BuildTopMaterialExpression sets CurrentContext (and Emitter.Expression) to each expression it processes, so after
					// the drain they are left pointing at the last-built expression, which can be part of a subgraph context.  The BuildCommon
					// calls below read these values, and assume root material scope, so restore the root context before those run.
					// They also resolve their operator through the emitter, so the synthesised root operator becomes the active position.
					ResetToRootScope();
					SetCurrentPosition(RootSubstratePosition(Substrate::ESubstrateCompilationContext::SCC_Default));
					Emitter.Expression = nullptr;
				}
				while (NumPerOutputExpressions != PerOutputExpressions.Num());
			};

			SetCurrentPosition(RootSubstratePosition(Substrate::ESubstrateCompilationContext::SCC_Default));

			if (BaseMaterial && BaseMaterial->bUseMaterialAttributes)
			{
				// Legacy material authored via a MaterialAttributes graph (Make/Set Material Attributes).  Convert the
				// aggregate's legacy attributes into a Substrate slab.
				USubsurfaceProfile* SSSProfile = MaterialInterface ? MaterialInterface->GetSubsurfaceProfileRoot_Internal() : nullptr;
				const bool bHasSSS = SSSProfile != nullptr;

				// Water inputs are Substrate-only pins (unconnected on a legacy material); pre-build them in case they
				// are wired, mirroring the MD_Surface path below.  The MaterialAttributes aggregate itself was already
				// built in Step_BuildMaterialExpressionsToIRGraph.
				BuildInputDependencies({
					SubstrateTranslatorData.GetWaterScatteringCoefficients(),
					SubstrateTranslatorData.GetWaterAbsorptionCoefficients(),
					SubstrateTranslatorData.GetWaterPhaseG(),
					SubstrateTranslatorData.GetColorScaleBehindWater(),
				});

				if (MaterialAttributesValue)
				{
					FrontMaterialPropertyValue = UMaterialExpressionSubstrateConvertMaterialAttributes::BuildCommon(
						Emitter, BaseMaterial, MIR::FValueRef(MaterialAttributesValue),
						MaterialInterface->GetShadingModels().GetFirstShadingModel(),
						*SubstrateTranslatorData.GetWaterScatteringCoefficients(),
						*SubstrateTranslatorData.GetWaterAbsorptionCoefficients(),
						*SubstrateTranslatorData.GetWaterPhaseG(),
						*SubstrateTranslatorData.GetColorScaleBehindWater(),
						bHasSSS, SSSProfile);
				}
			}
			else if (BaseMaterial && (Domain == MD_Surface || Domain == MD_RuntimeVirtualTexture || Domain == MD_DeferredDecal) && EditorOnlyData)
			{
				USubsurfaceProfile* SSSProfile = MaterialInterface ? MaterialInterface->GetSubsurfaceProfileRoot_Internal() : nullptr;
				const bool bHasSSS = SSSProfile != nullptr;
				const bool bHasAnisotropy = EditorOnlyData->Anisotropy.IsConnected();

				BuildInputDependencies({
					&EditorOnlyData->BaseColor, &EditorOnlyData->Specular, &EditorOnlyData->Metallic, &EditorOnlyData->Roughness,
					&EditorOnlyData->EmissiveColor, &EditorOnlyData->Opacity, &EditorOnlyData->SubsurfaceColor,
					&EditorOnlyData->ClearCoat, &EditorOnlyData->ClearCoatRoughness,
					&EditorOnlyData->ShadingModelFromMaterialExpression,
					&EditorOnlyData->Anisotropy, &EditorOnlyData->Normal, &EditorOnlyData->Tangent,
					SubstrateTranslatorData.GetThinTranslucentTransmittanceColor(),
					SubstrateTranslatorData.GetThinTranslucentSurfaceCoverage(),
					SubstrateTranslatorData.GetWaterScatteringCoefficients(),
					SubstrateTranslatorData.GetWaterAbsorptionCoefficients(),
					SubstrateTranslatorData.GetWaterPhaseG(),
					SubstrateTranslatorData.GetColorScaleBehindWater(),
					SubstrateTranslatorData.GetClearCoatNormal(),
					SubstrateTranslatorData.GetCustomTangent(),
				});

				FrontMaterialPropertyValue = UMaterialExpressionSubstrateShadingModels::BuildCommon(Emitter, Emitter.BaseMaterial,
					EditorOnlyData->BaseColor, EditorOnlyData->Specular, EditorOnlyData->Metallic, EditorOnlyData->Roughness, EditorOnlyData->EmissiveColor,
					EditorOnlyData->Opacity, EditorOnlyData->SubsurfaceColor, EditorOnlyData->ClearCoat, EditorOnlyData->ClearCoatRoughness,
					EditorOnlyData->ShadingModelFromMaterialExpression, MaterialInterface->GetShadingModels().GetFirstShadingModel(),
					*SubstrateTranslatorData.GetThinTranslucentTransmittanceColor(), *SubstrateTranslatorData.GetThinTranslucentSurfaceCoverage(),
					*SubstrateTranslatorData.GetWaterScatteringCoefficients(), *SubstrateTranslatorData.GetWaterAbsorptionCoefficients(), *SubstrateTranslatorData.GetWaterPhaseG(), *SubstrateTranslatorData.GetColorScaleBehindWater(),
					bHasAnisotropy, EditorOnlyData->Anisotropy,
					EditorOnlyData->Normal, EditorOnlyData->Tangent,
					*SubstrateTranslatorData.GetClearCoatNormal(), *SubstrateTranslatorData.GetCustomTangent(),
					bHasSSS, SSSProfile,
					EditorOnlyData);
			}
			else if (BaseMaterial && Domain == MD_Volume && EditorOnlyData)
			{
				BuildInputDependencies({ &EditorOnlyData->BaseColor, &EditorOnlyData->SubsurfaceColor, &EditorOnlyData->EmissiveColor, &EditorOnlyData->AmbientOcclusion });
				FrontMaterialPropertyValue = UMaterialExpressionSubstrateVolumetricFogCloudBSDF::BuildCommon(Emitter,
					EditorOnlyData->BaseColor,
					EditorOnlyData->SubsurfaceColor,
					EditorOnlyData->EmissiveColor,
					EditorOnlyData->AmbientOcclusion,
					MaterialInterface->GetShadingModels().HasOnlyShadingModel(MSM_Unlit),
					EditorOnlyData);
			}
			else if (BaseMaterial && Domain == MD_LightFunction && EditorOnlyData)
			{
				BuildInputDependencies({ &EditorOnlyData->EmissiveColor });
				FrontMaterialPropertyValue = UMaterialExpressionSubstrateLightFunction::BuildCommon(Emitter, EditorOnlyData->EmissiveColor, EditorOnlyData);
			}
			else if (BaseMaterial && Domain == MD_PostProcess && EditorOnlyData)
			{
				BuildInputDependencies({ &EditorOnlyData->EmissiveColor, &EditorOnlyData->Opacity });
				FrontMaterialPropertyValue = UMaterialExpressionSubstratePostProcess::BuildCommon(Emitter, EditorOnlyData->EmissiveColor, EditorOnlyData->Opacity, EditorOnlyData);
			}
			else if (BaseMaterial && Domain == MD_UI && EditorOnlyData)
			{
				BuildInputDependencies({ &EditorOnlyData->EmissiveColor, &EditorOnlyData->Opacity });
				FrontMaterialPropertyValue = UMaterialExpressionSubstrateUI::BuildCommon(Emitter, EditorOnlyData->EmissiveColor, EditorOnlyData->Opacity, EditorOnlyData);
			}
			else if (BaseMaterial)
			{
				return Emitter.Error(TEXT("Substrate could not compile the material."));
			}
			// else: MaterialInterface is null (e.g. a material function preview). Fall through to the default slab below.


			// When we are running hidden conversion (bMaterialUsesRootNodeToSubstrateHiddenConversion),
			// We know that we will only ever have a single BSDF and shared local bases. So simply use the same non-fully-simplified as the fully-simplified version of the material too.
			MIR::FValueRef PropertyValueRef = MIR::FValueRef(FrontMaterialPropertyValue);
			Emitter.SetCustomOutputs(SubstrateFrontMaterialFullySimplifiedName, { &PropertyValueRef, 1 }, MIR::EMaterialOutputFrequency::PerPixel);
			Emitter.SetCustomOutputs(SubstrateFrontMaterialName, { &PropertyValueRef, 1 }, MIR::EMaterialOutputFrequency::PerPixel);
			// We also copy the copy the shared local bases structure from within GeneratePixelInputInitializerHLSLCode.
		}

		return FrontMaterialPropertyValue;
	}

	// Maps a material property to its source expression input, honoring preview expression overrides.
	bool GetExpressionInputDescription(EMaterialProperty Property, FMaterialInputDescription& Input)
	{
		if (Property == MP_EmissiveColor && PreviewInput.IsConnected())
		{
			Input.Type = UE::Shader::EValueType::Float3;
			Input.Input = &PreviewInput;
			return true;
		}
		else if (Property == MP_FrontMaterial && bPreviewRootsSubstrateTree)
		{
			// The previewed SubstrateData-typed node is the root of the Substrate tree.
			Input.Type = UE::Shader::EValueType::Struct;
			Input.Input = &PreviewInput;
			Input.bUseConstant = false;
			return true;
		}
		else
		{
			bool bResult = Params.MaterialInterface->GetMaterial()->GetExpressionInputDescription(Property, Input);
			/**
			* MP_SubsurfaceColor is currently hacked in the old translator to float4, 
			* but we rely on default types (i.e.float3) for default values in the material editor output.
			* 
			* This hack resolves the default value to use float4 rather than float3 until we can 
			* implement a permanent float4 alternative method in the new translator 
			* (i.e. work towards deprecating the MP_SubsurfaceColor hacks scattered throughout UE).
			*/
			if (Property == MP_SubsurfaceColor)
			{
				Input.Type = UE::Shader::EValueType::Float4;
				Input.ConstantValue = UE::Shader::FValue(Input.ConstantValue.AsLinearColor());
			}

			return bResult;
		}
	}
	
	/* Auxiliary functions */

	// This function returns whether a given property is active in the translating material.
	// Some properties may be deactivated in the material, such as CustomizedUVx properties, or properties that are inactive for the material's blend mode.
	bool PropertyIsActiveInMaterial(const EMaterialProperty Property)
	{
		// The node preview flows through the emissive channel and the rest of the material.
		if (PreviewInput.IsConnected())
		{
			return Property == MP_EmissiveColor;
		}
		if (!IsPropertyActiveForPlatform(Property))
		{
			return false;
		}
		if (IsMaterialPropertyCustomizedUV(Property) && Property >= MP_CustomizedUVs0 + Emitter.BaseMaterial->NumCustomizedUVs)
		{
			return false;
		}
		return true;
	}

	// Adds per shader platform details to IsPropertyActive() which is platform agnostic. 
	bool IsPropertyActiveForPlatform(const EMaterialProperty Property) const
	{
		if (Property == MP_Displacement && !DoesPlatformSupportNanite(Module->GetShaderPlatform()))
		{
			return false;
		}
		return Emitter.MaterialInterface->IsPropertyActive(Property);
	}

	/* Material baking */

	// Material bakes and Lightmass exports render a single material property through the emissive output, which the
	// baking renderer reads back, and neutralize the rest of the material. This mirrors what FExportMaterialProxy and
	// FLightmassMaterialProxy do with the legacy translator. The shader map usage tells which property is baked.

	EMaterialShaderMapUsage::Type GetShaderMapUsage() const
	{
		return Params.ShaderMapId ? Params.ShaderMapId->Usage : EMaterialShaderMapUsage::Default;
	}

	// Returns the material property the bake renders, or MP_MAX when not baking.
	EMaterialProperty GetBakedProperty() const
	{
		switch (GetShaderMapUsage())
		{
			case EMaterialShaderMapUsage::LightmassExportEmissive:			return MP_EmissiveColor;
			case EMaterialShaderMapUsage::LightmassExportDiffuse:			return MP_BaseColor;
			case EMaterialShaderMapUsage::LightmassExportOpacity:			return MP_Opacity;
			case EMaterialShaderMapUsage::LightmassExportNormal:			return MP_Normal;
			case EMaterialShaderMapUsage::MaterialExportBaseColor:			return MP_BaseColor;
			case EMaterialShaderMapUsage::MaterialExportSpecular:			return MP_Specular;
			case EMaterialShaderMapUsage::MaterialExportNormal:				return MP_Normal;
			case EMaterialShaderMapUsage::MaterialExportTangent:			return MP_Tangent;
			case EMaterialShaderMapUsage::MaterialExportMetallic:			return MP_Metallic;
			case EMaterialShaderMapUsage::MaterialExportRoughness:			return MP_Roughness;
			case EMaterialShaderMapUsage::MaterialExportAnisotropy:			return MP_Anisotropy;
			case EMaterialShaderMapUsage::MaterialExportAO:					return MP_AmbientOcclusion;
			case EMaterialShaderMapUsage::MaterialExportEmissive:			return MP_EmissiveColor;
			case EMaterialShaderMapUsage::MaterialExportOpacity:			return MP_Opacity;
			case EMaterialShaderMapUsage::MaterialExportOpacityMask:		return MP_OpacityMask;
			case EMaterialShaderMapUsage::MaterialExportSubSurfaceColor:	return MP_SubsurfaceColor;
			case EMaterialShaderMapUsage::MaterialExportClearCoat:			return MP_CustomData0;
			case EMaterialShaderMapUsage::MaterialExportClearCoatRoughness:	return MP_CustomData1;
			case EMaterialShaderMapUsage::MaterialExportCustomOutput:		return MP_CustomOutput;
			case EMaterialShaderMapUsage::MaterialExportShadingModel:		return MP_ShadingModel;
			case EMaterialShaderMapUsage::MaterialExportRefraction:			return MP_Refraction;
			default:														return MP_MAX;
		}
	}

	// Returns the value of a property the bake reads, defaulted when not connected.
	MIR::FValueRef GetBakeSourcePropertyValue(EMaterialProperty Property, MIR::FValue* MaterialAttributesValue)
	{
		FMaterialInputDescription InputDesc;
		GetExpressionInputDescription(Property, InputDesc);

		// Like legacy (UMaterialInterface::CompileProperty), a property inactive for the material reads as its default,
		// even when connected. For example, an opaque material bakes an opacity of 1 whatever its opacity pin holds.
		if (!IsPropertyActiveForPlatform(Property))
		{
			MIR::FValueRef Default = Emitter.Subscript(DefaultMaterialAggregate, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property));
			return Property == MP_ShadingModel ? Default : Emitter.Cast(Default, MIR::FType::FromShaderType(InputDesc.Type));
		}

		MIR::FValueRef Value = MaterialAttributesValue
			? Emitter.Subscript(MaterialAttributesValue, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property))
			: MIR::FValueRef(RequestInputValue(InputDesc.Input).Get(nullptr));

		// Same as the material outputs: the compatibility mode reads a MaterialAttributes value wired into a property pin as that property's attribute.
		if (!MaterialAttributesValue && Emitter.IsCompatibilityMode() && Value && MaterialToMIR::IsMaterialAttributes(Emitter, Value->Type))
		{
			Value = Emitter.Subscript(Value, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property));
		}

		if (Property == MP_ShadingModel)
		{
			return Value ? Value : Emitter.ConstantInt(Params.MaterialSettings.ShadingModels.GetFirstShadingModel());
		}

		if (!Value)
		{
			// Same as the material outputs: a world space normal ignores the inline constant for its default, the vertex normal.
			Value = (Property != MP_Normal || Emitter.BaseMaterial->bTangentSpaceNormal) && InputDesc.bUseConstant && UE::MaterialTranslatorUtils::IsValidPropertyForInlineConst(Property)
				? Emitter.ConstantFromShaderValue(InputDesc.ConstantValue)
				: Emitter.Subscript(DefaultMaterialAggregate, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property));
		}
		return Emitter.Cast(Value, MIR::FType::FromShaderType(InputDesc.Type));
	}

	// Remaps a normal or tangent from [-1, 1] to [0, 1], first converting it to tangent space if the bake asks for it.
	MIR::FValueRef EncodeBakedNormal(MIR::FValueRef Normal)
	{
		if (Params.MaterialSettings.bBakeNormalsToTangentSpace && !Emitter.BaseMaterial->bTangentSpaceNormal)
		{
			Normal = Emitter.MatrixMultiply(MaterialToMIR::EmitTangentToWorld(Emitter), Emitter.CastToFloat(Normal, 3));
		}
		MIR::FValueRef Half = Emitter.ConstantFloat(0.5f);
		return Emitter.Add(Emitter.Multiply(Normal, Half), Half);
	}

	// Returns the value of the custom output a material bake renders, named by the shader map id.
	MIR::FValueRef GetBakedCustomOutputValue()
	{
		const FMaterialCustomOutputAttributeDefinition* CustomAttribute = FMaterialAttributeDefinitionMap::GetCustomAttribute(Params.ShaderMapId->UsageCustomOutput);
		if (!CustomAttribute)
		{
			return Emitter.ConstantFloat(0.0f);
		}

		// All registered custom output attributes are read from the first input of their expression.
		MIR::FValueRef Value;
		for (UMaterialExpressionCustomOutput* Expression : Params.CustomOutputExpressions)
		{
			if (Expression->GetFunctionName() == CustomAttribute->FunctionName)
			{
				if (const FExpressionInput* Input = Expression->GetInput(0))
				{
					Value = RequestInputValue(Input).Get(nullptr);
				}
				break;
			}
		}

		const MIR::FType Type = MaterialToMIR::TypeFromMaterialValue(Emitter, CustomAttribute->ValueType);
		if (!Value)
		{
			Value = Emitter.ConstantFloat4(FVector4f(CustomAttribute->DefaultValue));
		}
		Value = Emitter.Cast(Value, Type);

		if (Params.ShaderMapId->UsageCustomOutput == TEXT("ClearCoatBottomNormal"))
		{
			Value = Emitter.Cast(EncodeBakedNormal(Value), Type);
		}
		return Value;
	}

	// Builds the value the bake renders through the emissive output.
	MIR::FValueRef BuildBakedEmissive(MIR::FValue* MaterialAttributesValue)
	{
		const EMaterialProperty BakedProperty = GetBakedProperty();
		MIR::FValueRef Zero = Emitter.ConstantZero(MIR::EScalarKind::Float);

		if (EMaterialShaderMapUsage::IsLightmassExport(GetShaderMapUsage()))
		{
			// Lightmass only reads diffuse, normal and opacity for blend modes it handles, see FLightmassMaterialProxy::WillFillData.
			const UMaterialInterface& MaterialInterface = *Params.MaterialInterface;
			const bool bIsOpaqueOrMasked = IsOpaqueBlendMode(MaterialInterface) || IsMaskedBlendMode(MaterialInterface);
			switch (BakedProperty)
			{
				case MP_EmissiveColor:
					return Emitter.Max(GetBakeSourcePropertyValue(MP_EmissiveColor, MaterialAttributesValue), Zero);

				case MP_BaseColor:
					return bIsOpaqueOrMasked ? Emitter.Saturate(GetBakeSourcePropertyValue(MP_BaseColor, MaterialAttributesValue)) : Zero;

				case MP_Normal:
					return bIsOpaqueOrMasked ? GetBakeSourcePropertyValue(MP_Normal, MaterialAttributesValue) : Zero;

				case MP_Opacity:
				{
					if (IsMaskedBlendMode(MaterialInterface))
					{
						return GetBakeSourcePropertyValue(MP_OpacityMask, MaterialAttributesValue);
					}
					if (IsTranslucentBlendMode(MaterialInterface) && Emitter.BaseMaterial->GetCastShadowAsMasked())
					{
						return GetBakeSourcePropertyValue(MP_Opacity, MaterialAttributesValue);
					}

					const bool bIsModulate = IsModulateBlendMode(MaterialInterface);
					if (!bIsModulate && !IsTranslucentOnlyBlendMode(MaterialInterface) && !IsAdditiveBlendMode(MaterialInterface) && !IsAlphaCompositeBlendMode(MaterialInterface) && !IsAlphaHoldoutBlendMode(MaterialInterface))
					{
						return Zero;
					}

					// Transmission color, from the emissive of unlit materials and the diffuse of lit ones.
					MIR::FValueRef ColoredOpacity = MaterialInterface.GetShadingModels().IsUnlit()
						? GetBakeSourcePropertyValue(MP_EmissiveColor, MaterialAttributesValue)
						: Emitter.Saturate(GetBakeSourcePropertyValue(MP_BaseColor, MaterialAttributesValue));
					if (bIsModulate)
					{
						return ColoredOpacity;
					}
					MIR::FValueRef Opacity = Emitter.Saturate(GetBakeSourcePropertyValue(MP_Opacity, MaterialAttributesValue));
					return Emitter.Lerp(Emitter.ConstantFloat3({ 1.0f, 1.0f, 1.0f }), ColoredOpacity, Opacity);
				}

				default:
					UE_MIR_UNREACHABLE();
			}
		}

		switch (BakedProperty)
		{
			case MP_Normal:
			case MP_Tangent:
				return EncodeBakedNormal(GetBakeSourcePropertyValue(BakedProperty, MaterialAttributesValue));

			case MP_Refraction:
			{
				// Only the index of refraction has a range an 8 bit texture can hold, once remapped from [1, inf) to [1, 0].
				if (Emitter.BaseMaterial->RefractionMethod != RM_IndexOfRefraction)
				{
					return Zero;
				}
				MIR::FValueRef One = Emitter.ConstantFloat(1.0f);
				return Emitter.Divide(One, Emitter.Max(One, GetBakeSourcePropertyValue(MP_Refraction, MaterialAttributesValue)));
			}

			case MP_ShadingModel:
				// Remapped from [0, MSM_NUM] to [0, 1].
				return Emitter.Divide(Emitter.CastToFloat(GetBakeSourcePropertyValue(MP_ShadingModel, MaterialAttributesValue), 1), Emitter.ConstantFloat(static_cast<float>(MSM_NUM)));

			case MP_CustomOutput:
				return GetBakedCustomOutputValue();

			default:
				return GetBakeSourcePropertyValue(BakedProperty, MaterialAttributesValue);
		}
	}

	// Returns the value a bake sets to the given material output, or null when the output is built as usual.
	MIR::FValue* BuildBakedPropertyValue(EMaterialProperty Property, const FMaterialInputDescription& InputDesc, MIR::FValue* MaterialAttributesValue)
	{
		if (GetBakedProperty() == MP_MAX)
		{
			return nullptr;
		}

		switch (Property)
		{
			case MP_EmissiveColor:
				return Emitter.Cast(BuildBakedEmissive(MaterialAttributesValue), MIR::FType::MakeFloatVector(3));

			// Must stay zero, otherwise the texels rendered for the bake would be offset.
			case MP_WorldPositionOffset:
			case MP_Displacement:
			case MP_PixelDepthOffset:
				return Emitter.ConstantZero(MIR::FType::FromShaderType(InputDesc.Type));

			// Built as usual. With Substrate, the bake reads its property back from the front material through the
			// Substrate export type instead of the emissive output, see GetSubstrateMaterialExport.
			case MP_FrontMaterial:
			case MP_OpacityMask:
			case MP_ShadingModel:
			case MP_SurfaceThickness:
				return nullptr;

			default:
				// Default values keep the rest of the material from enabling features such as anisotropy.
				return IsMaterialPropertyCustomizedUV(Property)
					? nullptr
					: Emitter.Subscript(DefaultMaterialAggregate, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property));
		}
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
	MIR::FValue* FindExpressionConsumerValue(UMaterialExpression* Expression)
	{
		for (FExpressionOutput& Output : Expression->GetOutputs())
		{
			MIR::FValue** ValuePtr = OutputValues.Find({ &Output, CurrentContext, CurrentPosition, CurrentVariant, CurrentRequestedOutput });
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
	void PushInputConnectionInsight(const UObject* InputObject, const FExpressionInput* Input, int32 InputIndex, const MIR::FValue* ConsumerValue)
	{
		const int32 OutputIndex = Input->GetConnectedOutputIndex();
		if (OutputIndex == INDEX_NONE || !Input->Expression)
		{
			return;
		}

		// Once a loop was broken, producers can be built per variant or per output under keys only their consumer knows (see
		// RequestInputValue), so use the value the expression read from this input while being built.
		if (!PerOutputExpressions.IsEmpty())
		{
			if (MIR::FValue** ValuePtr = BuiltInputValues.Find(Input))
			{
				Params.MetadataBuilder->OnConnection(InputObject, InputIndex, Input->Expression, OutputIndex, *ValuePtr, ConsumerValue);
			}
			return;
		}

		UMaterialExpression* Expression = Input->Expression;
		int32 CurrentOutputIndex = OutputIndex;
		FExpressionOutput* Output = Expression->GetOutput(CurrentOutputIndex);

		// Resolve through subgraph output mappings if the connected expression declares a subgraph.
		FSubgraphContext* Context = CurrentContext;
		FSubgraphContext* SubgraphCtx;
		while (MIR::Find(SubgraphContexts, { Expression, Context }, SubgraphCtx)
			&& CurrentOutputIndex < SubgraphCtx->NumOutputs
			&& SubgraphCtx->Outputs[CurrentOutputIndex].Expression)
		{
			const MIR::FSubgraphOutputMapping& Mapping = SubgraphCtx->Outputs[CurrentOutputIndex];
			Expression = Mapping.Expression;
			CurrentOutputIndex = Mapping.OutputIndex;
			Output = Expression->GetOutput(CurrentOutputIndex);
			Context = SubgraphCtx;
		}

		// A SubstrateData producer was built at an operator position. A pass-through consumer shares the producer's position,
		// while an operator node's children sit at its own operator's child positions. Any position's value serves the insight.
		TArray<FSubstratePosition, TInlineAllocator<3>> CandidatePositions;
		CandidatePositions.Add(FSubstratePosition{});
		if (Input->Expression->IsResultSubstrateMaterial(OutputIndex, {}))
		{
			CandidatePositions[0] = ResolveChildSubstratePosition(INDEX_NONE);
			if (CurrentPosition.IsSet())
			{
				if (const FSubstrateOperator* Operator = Params.SubstrateTranslatorData->SubstrateCompilationGetOperatorFromIndex(CurrentPosition.OperatorIndex))
				{
					CandidatePositions.Add(ResolveChildSubstratePosition(Operator->LeftIndex));
					CandidatePositions.Add(ResolveChildSubstratePosition(Operator->RightIndex));
				}
			}
		}

		for (const FSubstratePosition& Position : CandidatePositions)
		{
			if (MIR::FValue** ValuePtr = OutputValues.Find({ Output, Context, Position }))
			{
				Params.MetadataBuilder->OnConnection(InputObject, InputIndex, Input->Expression, OutputIndex, *ValuePtr, ConsumerValue);
				return;
			}
		}
	}

	// Adds an expression connection insight to the MaterialInsights instance, if any.
	void PushExpressionConnectionInsights(UMaterialExpression* Expression)
	{
		if (!Params.TargetInsights || CurrentContext != RootContext)
		{
			return;
		}

		// Subgraph expressions (e.g. function calls) get their input pin insights from
		// RequestSubgraphInputValue, ignore them here as they haven't been built yet.
		bool bIsExpressionSubgraph = SubgraphContexts.Contains({ Expression, CurrentContext });
		if (bIsExpressionSubgraph)
		{
			return;
		}

		// This runs after Build(), so the expression's outputs are bound and can serve as the precision fallback for
		// any input whose own value was folded away or is a constant.
		MIR::FValue* ConsumerValue = FindExpressionConsumerValue(Expression);

		// Go over all expression inputs and emit the connection insights for those that have a value coming in.
		for (FExpressionInputIterator It{ Expression }; It; ++It)
		{
			PushInputConnectionInsight(Expression, It.Input, It.Index, ConsumerValue);
		}

		// Named Reroute Usages can reference a Declaration node without a direct input wire, so we need to treat those as
		// virtual inputs, and record insights for the parent Declaration.  Without this, pins/wires feeding into a
		// Declaration don't have any color.  Deduped so a declaration referenced by several usages records the edge once.
		if (UMaterialExpressionNamedRerouteUsage* Usage = Cast<UMaterialExpressionNamedRerouteUsage>(Expression))
		{
			UMaterialExpressionNamedRerouteDeclaration* Declaration = Usage->Declaration;
			if (Declaration && !RerouteDeclarationInsightsRecorded.Contains(Declaration))
			{
				RerouteDeclarationInsightsRecorded.Add(Declaration);

				// The usage's output is a verbatim passthrough of the declaration's input, so the usage's value is
				// also the consumer of that edge.
				PushInputConnectionInsight(Declaration, &Declaration->Input, /*InputIndex*/ 0, ConsumerValue);
			}
		}
	}

};

namespace Internal {

	TOptional<FValue*> RequestInputValue(FModuleBuilder* Builder, const FExpressionInput* Input, uint64 Variant, int32 SubstrateChildOperatorIndex)
	{
		return Builder->RequestInputValue(Input, Variant, SubstrateChildOperatorIndex);
	}

	void BindValueToExpressionOutput(FModuleBuilder* Builder, const FExpressionOutput* Output, FValue* Value)
	{
		Builder->OutputValues.Add({ Output, Builder->CurrentContext, Builder->CurrentPosition, Builder->CurrentVariant, Builder->CurrentRequestedOutput }, Value);
	}

	void BindValueToExpressionOutputIfUnset(FModuleBuilder* Builder, const FExpressionOutput* Output, FValue* Value)
	{
		Builder->OutputValues.FindOrAdd({ Output, Builder->CurrentContext, Builder->CurrentPosition, Builder->CurrentVariant, Builder->CurrentRequestedOutput }, Value);
	}

	void BindPreMaskValueToExpressionOutput(FModuleBuilder* Builder, const FExpressionOutput* Output, FValue* Value)
	{
		Builder->PreMaskOutputValues.Add({ Output, Builder->CurrentContext, Builder->CurrentPosition, Builder->CurrentVariant, Builder->CurrentRequestedOutput }, Value);
	}

	void DeclareSubgraph(FModuleBuilder* Builder, FName Name, int32 NumInputs, TConstArrayView<FSubgraphOutputMapping> Outputs)
	{
		Builder->DeclareSubgraph(Name, NumInputs, Outputs);
	}

	void DeclareSubgraph(FModuleBuilder* Builder, FName Name, int32 NumInputs, TConstArrayView<FSubgraphOutputMapping> Outputs, FMaterialParameterInfo const& ParameterOwner)
	{
		Builder->DeclareSubgraph(Name, NumInputs, Outputs, ParameterOwner);
	}

	FMaterialParameterInfo GetCurrentParameterOwner(FModuleBuilder* Builder)
	{
		return Builder->GetCurrentParameterOwner();
	}

	TOptional<FValue*> RequestSubgraphInputValue(FModuleBuilder* Builder, int32 InputIndex, uint64 Variant)
	{
		return Builder->RequestSubgraphInputValue(InputIndex, Variant);
	}

	UMaterialExpression* GetSubgraphExpression(FModuleBuilder* Builder)
	{
		return Builder->CurrentContext->SubgraphExpression;
	}

	const FSubgraphContext* GetCurrentSubgraph(const FModuleBuilder* Builder)
	{
		return Builder ? Builder->CurrentContext : nullptr;
	}

	void ApplySubgraphParameterOverride(FModuleBuilder* Builder, FName ParameterName, FMaterialParameterMetadata& InOutMeta)
	{
		// Collect the subgraph expressions along the active chain.
		// Then iterate in reverse so outer scopes win on first hit.
		TArray<UMaterialExpression*, TInlineAllocator<8>> Chain;
		for (FSubgraphContext const* Ctx = Builder->CurrentContext; Ctx; Ctx = Ctx->Parent)
		{
			if (Ctx->SubgraphExpression)
			{
				Chain.Add(Ctx->SubgraphExpression);
			}
		}
		FMaterialParameterMetadata OverrideMeta;
		for (int32 Index = Chain.Num() - 1; Index >= 0; --Index)
		{
			if (UMaterialExpressionMaterialFunctionCall* Call = Cast<UMaterialExpressionMaterialFunctionCall>(Chain[Index]))
			{
				if (Call->MaterialFunction && Call->MaterialFunction->GetParameterOverrideValue(InOutMeta.Value.Type, ParameterName, OverrideMeta))
				{
					InOutMeta.Value = OverrideMeta.Value;
					return;
				}
			}
		}
	}

} // namespace Internal

bool BuildModuleGraph(const FBuildModuleParams& Params)
{
	FMemMark MemMark { FMemStack::Get() };
	return Internal::FModuleBuilder{ Params }.Run();
}

} // namespace MIR

#endif // #if WITH_EDITOR
