// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Materials/MIR/MIRCommon.h"
#include "Math/NumericLimits.h"
#include "Materials/MaterialParameters.h"
#include "MaterialShared.h"

#if WITH_EDITOR

namespace MIR {

// Returns whether given property is a customized UV. Shared by FModuleBuilder and AnalyzeModule().
inline bool IsMaterialPropertyCustomizedUV(EMaterialProperty Property)
{
	return Property >= MP_CustomizedUVs0 && Property <= MP_LastCustomizedUVs;
}

// The entry points of a material module, declared by FModuleBuilder and stored in the module user data.
struct FMaterialEntryPoints
{
	// Evaluate the material attributes in each stage.
	int32 VertexStage = INDEX_NONE;
	int32 PixelStage = INDEX_NONE;
	int32 ComputeStage = INDEX_NONE;

	// Vertex factories call world position offset and the custom vertex interpolators separately from the other vertex
	// attributes, and at different times, so these are evaluated in entry points of their own.
	int32 WorldPositionOffset = INDEX_NONE;
	int32 VertexInterpolators = INDEX_NONE;

	// Returns the entry point evaluating the material attributes in the given stage.
	int32 GetStageEntryPoint(EStage Stage) const
	{
		switch (Stage)
		{
			case Stage_Vertex: return VertexStage;
			case Stage_Pixel: return PixelStage;
			case Stage_Compute: return ComputeStage;
			default: checkNoEntry(); return INDEX_NONE;
		}
	}
};

// Tracks a subgraph scope opened by a UMaterialExpression. Chains form via Parent up to the root
// (which carries a null SubgraphExpression). The (SubgraphExpression, Parent) pair uniquely
// identifies every instantiation, including nested and duplicate subgraphs. The Outputs[] flexible
// array at the tail is populated by Create() in one allocation.
struct FSubgraphContext
{
	// The expression that declared this subgraph scope (null for root).
	UMaterialExpression* SubgraphExpression{};

	// Parent scope from which this subgraph was instantiated (null for root).
	FSubgraphContext* Parent{};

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

	// The expressions and their output indices generating this subgraph's outputs.
	FSubgraphOutputMapping Outputs[];

	// Allocates a context into the given allocator.
	static FSubgraphContext* Create(FMemStackBase& Allocator, UMaterialExpression* InSubgraphExpression, FName InName, FSubgraphContext* InParent, int32 NumInputs, TConstArrayView<FSubgraphOutputMapping> Outputs, FMaterialParameterInfo const& InParameterOwner = FMaterialParameterInfo{});
};

} // namespace MIR

namespace MIR::Internal {

// Resolves the value for a given expression input, following through call scope boundaries.
// Returns an empty TOptional if a dependency was pushed (caller should defer).
// Returns TOptional with the value (possibly nullptr for disconnected inputs) when available.
// Variant selects the build of the producer to read, see FEmitter::TryInput.
// SubstrateChildOperatorIndex names the Substrate operator position the producer is built for when the input carries
// SubstrateData, see FEmitter::TrySubstrateInput. INDEX_NONE lets the producer inherit the requester's position.
TOptional<FValue*> RequestInputValue(FModuleBuilder* Builder, const FExpressionInput* Input, uint64 Variant = 0, int32 SubstrateChildOperatorIndex = INDEX_NONE);

// Flows a value into a given expression output.
void BindValueToExpressionOutput(FModuleBuilder* Builder, const FExpressionOutput* Output, FValue* Value);

// Flows a value into a given expression output only if it has not already been assigned.
void BindValueToExpressionOutputIfUnset(FModuleBuilder* Builder, const FExpressionOutput* Output, FValue* Value);

// Registers the source value that a given expression output was pre-masked from.
void BindPreMaskValueToExpressionOutput(FModuleBuilder* Builder, const FExpressionOutput* Output, FValue* Value);

// Registers the current expression as a subgraph with its own scope.
// Name is the user-friendly label for the scope (e.g. the called function name) printed in error callstacks.
// NumInputs is the number of input expressions in this subgraph.
// Outputs[i] is the inner expression that produces output i.
void DeclareSubgraph(FModuleBuilder* Builder, FName Name, int32 NumInputs, TConstArrayView<FSubgraphOutputMapping> Outputs);

// DeclareSubgraph overload that also sets the layer/blend parameter owner scope for parameter disambiguation.
void DeclareSubgraph(FModuleBuilder* Builder, FName Name, int32 NumInputs, TConstArrayView<FSubgraphOutputMapping> Outputs, FMaterialParameterInfo const& ParameterOwner);

// Returns the parameter owner of the nearest enclosing subgraph with a non-global association,
// or a default GlobalParameter FMaterialParameterInfo if no layer/blend scope is active.
FMaterialParameterInfo GetCurrentParameterOwner(FModuleBuilder* Builder);

// Fetches the value from the subgraph expression's input pin at the given index, resolving in the parent scope.
// Returns an empty TOptional if a dependency was pushed (caller should defer).
// Returns nullptr if not inside a subgraph scope or if the index is invalid.
TOptional<FValue*> RequestSubgraphInputValue(FModuleBuilder* Builder, int32 InputIndex, uint64 Variant = 0);

// Returns the expression that declared the current subgraph scope, or null if at root level.
UMaterialExpression* GetSubgraphExpression(FModuleBuilder* Builder);

// Returns the subgraph scope the builder is currently emitting into.
const FSubgraphContext* GetCurrentSubgraph(const FModuleBuilder* Builder);

// Applies a parameter override from the active subgraph chain to InOutMeta, if any enclosing
// UMaterialExpressionMaterialFunctionCall's MaterialFunction overrides the given parameter.
void ApplySubgraphParameterOverride(FModuleBuilder* Builder, FName ParameterName, FMaterialParameterMetadata& InOutMeta);

// Unified error reporter helper. Pushes the formatted error to the given Module.
void ReportError(FModule* Module, UMaterialExpression* Expression, const FSubgraphContext* Subgraph, FString Message, uint32 ReportIndex = MAX_uint32);

// Appends the packages that Object's package depends on but that do not exist on disk, e.g. a material function that failed to load.
// Appends nothing if there are none. Slow, only call when reporting an error.
void AppendMissingPackageDependencies(const UObject* Object, FString& InOutMessage);

} // namespace MIR::Internal

#endif // #if WITH_EDITOR
