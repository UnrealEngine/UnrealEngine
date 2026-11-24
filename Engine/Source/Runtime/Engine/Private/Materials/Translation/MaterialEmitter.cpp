// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Materials/Translation/MaterialEmitter.h"
#include "Containers/StaticArray.h"
#include "Materials/Translation/MaterialGraph.h"
#include "Materials/Translation/MaterialFrontend.h"
#include "Materials/Translation/MaterialModuleData.h"
#include "Materials/Translation/MaterialUniforms.h"
#include "Algo/AnyOf.h"
#include "Algo/Count.h"
#include "Algo/Find.h"
#include "Materials/MaterialAggregate.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/Translation/SubstrateTranslation.h"
#include "MaterialExpressionIO.h"
#include "Materials/MaterialToMIRVirtualTexture.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRValues.h"
#include "MIR/MIRExtern.h"
#include "Materials/Translation/Utility.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialExpressionReroute.h"
#include "Materials/MaterialExpressionNamedReroute.h"
#include "Materials/MaterialExpressionStaticBoolParameter.h"
#include "Materials/MaterialSharedPrivate.h"
#include "Materials/MaterialExternalCodeRegistry.h"
#include "Materials/MaterialStaticSwitchBranchOverrideRegistry.h"
#include "Materials/MaterialExpressionUtils.h"
#include "UObject/Package.h"
#include "Engine/Texture.h"
#include "Engine/TextureCollection.h"
#include "MaterialShared.h"
#include "ParameterCollection.h"
#include "SceneTypes.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "StaticParameterSet.h"

/*------------------------------------------------------------------------------------------------------------------*/
/*                                                  FMaterialEmitter                                                */
/*------------------------------------------------------------------------------------------------------------------*/

FMaterialEmitter::FMaterialEmitter(MIR::FModule& InModule)
	: MIR::FEmitter(InModule)
{
}

FMaterialEmitter::~FMaterialEmitter() = default;

/*---------------------------------- Material outputs ------------------------------*/

// Module user data tracking which material output each root output implements, and the custom outputs.
struct FMaterialOutputsData
{
	TMap<const MIR::FInstruction*, FMaterialEmitter::FOutputInfo> Infos;
	TArray<FMaterialEmitter::FCustomOutputGroup> CustomOutputGroups;
	TArray<FMaterialEmitter::FCustomOutput> CustomOutputs;
};

// Material properties whose output is evaluated ahead of all the others.
// The material template performs side effects between the two evaluation slots (the Parameters.WorldNormal write and
// the Substrate tree reset) that later attributes read back through externs such as PixelNormalWS.
static bool IsMaterialPropertyEvaluatedFirst(EMaterialProperty Property)
{
	return Property == MP_Normal;
}

static bool IsVertexStageMaterialProperty(EMaterialProperty Property)
{
	return Property == MP_WorldPositionOffset
		|| (Property >= MP_CustomizedUVs0 && Property <= MP_LastCustomizedUVs);
}

// Emits a root output implementing a material output for the given stage, added to the given entry point, which
// defaults to the one evaluating the stage material attributes.
static MIR::FRootOutput* EmitMaterialRootOutput(FMaterialEmitter& Em, FStringView Name, EMaterialProperty Property, EMaterialOutputFrequency Frequency, MIR::FValueRef Arg, MIR::EStage Stage, int32 EntryPointIndex = INDEX_NONE)
{
	if (Arg.IsValid())
	{
		Arg = Arg.To(Arg->GetStageValue(Stage));
	}

	RequestMaterialPropertyPrecision(Arg, Property);

	const int32 Priority = IsMaterialPropertyEvaluatedFirst(Property) ? 0 	// Normal goes first
		: Property == MP_CustomOutput ? 2 								// Custom outputs go last
		: 1; 															// All other attributes (BaseColor, Emissive, etc)

	const int32 OutputEntryPointIndex = EntryPointIndex != INDEX_NONE ? EntryPointIndex : FMaterialModuleData::Get(Em.GetModule()).EntryPoints.GetStageEntryPoint(Stage);
	// A CustomizedUV is only needed when a later stage reads the texture coordinate, which marks it live, see the TexCoord extern.
	const bool bIsCustomizedUV = Property >= MP_CustomizedUVs0 && Property <= MP_LastCustomizedUVs;
	MIR::FRootOutput* Output = Em.RootOutput(OutputEntryPointIndex, Name, Arg, Priority, bIsCustomizedUV ? MIR::ERootOutputLiveness::StartsDead : MIR::ERootOutputLiveness::StartsLive);
	if (bIsCustomizedUV)
	{
		FMaterialModuleData::Get(Em.GetModule()).CustomizedUVOutputs[Property - MP_CustomizedUVs0] = Output;
	}
	Em.ModuleUserData().GetOrSetNew<FMaterialOutputsData>().Infos.Add(Output, { Property, Frequency });
	return Output;
}

// Vertex-frequency outputs emit one root output for the vertex stage. Pixel-frequency outputs emit one root output for
// the pixel stage and one for the compute stage, each with its own stage-pure value. Unused slots in the returned array
// are left as nullptr.
static TStaticArray<MIR::FRootOutput*, 2> EmitMaterialRootOutputs(FMaterialEmitter& Em, FStringView Name, EMaterialProperty Property, EMaterialOutputFrequency Frequency, MIR::FValueRef Arg)
{
	// Material attributes is not a real material attribute, the translator should never create an output for this property.
	check(Property != MP_MaterialAttributes);
	TStaticArray<MIR::FRootOutput*, 2> Outputs{ InPlace, nullptr };
	if (Frequency == EMaterialOutputFrequency::PerVertex)
	{
		const int32 EntryPointIndex = Property == MP_WorldPositionOffset ? FMaterialModuleData::Get(Em.GetModule()).EntryPoints.WorldPositionOffset : INDEX_NONE;
		Outputs[0] = EmitMaterialRootOutput(Em, Name, Property, Frequency, Arg, MIR::Stage_Vertex, EntryPointIndex);
		return Outputs;
	}
	Outputs[0] = EmitMaterialRootOutput(Em, Name, Property, Frequency, Arg, MIR::Stage_Pixel);
	Outputs[1] = EmitMaterialRootOutput(Em, Name, Property, Frequency, Arg, MIR::Stage_Compute);
	return Outputs;
}

MIR::FValue* FMaterialEmitter::SetMaterialOutput(EMaterialProperty Property, MIR::FValueRef Arg)
{
	checkf(Property != MP_CustomOutput, TEXT("This API does not support CustomOutputs, use SetCustomOutputs() instead."));

	const FString Name = MaterialAttributesAggregate::GetAttribute(Property)->Name.ToString();
	const EMaterialOutputFrequency Frequency = IsVertexStageMaterialProperty(Property) ? EMaterialOutputFrequency::PerVertex : EMaterialOutputFrequency::PerPixel;

	TStaticArray<MIR::FRootOutput*, 2> Outputs = EmitMaterialRootOutputs(*this, Name, Property, Frequency, Arg);

	// Return a representative stage specific output.
	return Outputs[0]->Arg;
}

void FMaterialEmitter::SetCustomOutputs(FStringView Name, TConstArrayView<MIR::FValueRef> Args, EMaterialOutputFrequency Frequency)
{
	SetCustomOutputs(Name, Args, Frequency, TConstArrayView<bool>{});
}

void FMaterialEmitter::SetCustomOutputs(FStringView Name, TConstArrayView<MIR::FValueRef> Args, EMaterialOutputFrequency Frequency, TConstArrayView<bool> DedicatedEntryPointFlags)
{
	EmitCustomOutputs(Name, Args, Frequency, DedicatedEntryPointFlags, EMaterialCustomOutputEvaluation::Shared);
}

void FMaterialEmitter::SetCustomOutputs(FStringView Name, TConstArrayView<MIR::FValueRef> Args, EMaterialOutputFrequency Frequency, EMaterialCustomOutputEvaluation Evaluation)
{
	EmitCustomOutputs(Name, Args, Frequency, TConstArrayView<bool>{}, Evaluation);
}

void FMaterialEmitter::EmitCustomOutputs(FStringView Name, TConstArrayView<MIR::FValueRef> Args, EMaterialOutputFrequency Frequency, TConstArrayView<bool> DedicatedEntryPointFlags, EMaterialCustomOutputEvaluation Evaluation)
{
	FMaterialOutputsData& OutputsData = ModuleUserData().GetOrSetNew<FMaterialOutputsData>();

	// Structural errors: nothing gets registered, so there is no value to carry a deferred
	// analysis error. Report immediately in every profile (the legacy translator always
	// compiled custom outputs, so this matches its behavior).
	auto ReportStructuralError = [this](FString&& Message)
	{
		Module->AddError(GetCurrentSource(), MoveTemp(Message));
		State = EState::Error;
	};

	// If this is a custom output, check that its name is unique.
	for (const FCustomOutputGroup& Group : OutputsData.CustomOutputGroups)
	{
		if (Group.Name == Name)
		{
			ReportStructuralError(FString::Printf(TEXT("A custom output with name '%.*s' already exists."), Name.Len(), Name.GetData()));
			return;
		}
	}

	// Vertex attribute evaluation also produces the previous-frame values, which a dedicated entry point would lose.
	const bool bDedicatedEntryPoint = Evaluation == EMaterialCustomOutputEvaluation::DedicatedEntryPoint;
	if ((bDedicatedEntryPoint || Algo::Find(DedicatedEntryPointFlags, true)) && Frequency != EMaterialOutputFrequency::PerPixel)
	{
		ReportStructuralError(FString::Printf(TEXT("Custom output '%.*s' can only use a dedicated entry point when evaluated per-pixel."), Name.Len(), Name.GetData()));
		return;
	}

	// FInvalid cannot be retained as a meaningful custom-output slot.
	if (IsInvalid() || Algo::AnyOf(Args, &MIR::FValueRef::IsInvalid))
	{
		return;
	}

	// Custom outputs are declared with the type of their value, and tuples have no type in the generated code.
	for (int32 i = 0; i < Args.Num(); ++i)
	{
		if (Args[i] && Args[i]->Type.AsTuple())
		{
			ReportStructuralError(FString::Printf(TEXT("Custom output '%.*s%d' cannot be a tuple."), Name.Len(), Name.GetData(), i));
			return;
		}
	}

	const int32 NumEmitted = static_cast<int32>(Algo::CountIf(Args, &MIR::FValueRef::IsValid));
	if (NumEmitted == 0)
	{
		return;
	}

	// Declare a new custom output group to include all generated individual outputs.
	const FStringView GroupName = Module->InternString(Name);
	const int32 EntryPointIndex = bDedicatedEntryPoint ? Module->AddEntryPoint(GroupName, MIR::Stage_Pixel, NumEmitted) : INDEX_NONE;
	OutputsData.CustomOutputGroups.Push(FCustomOutputGroup{ GroupName, Args.Num(), NumEmitted, OutputsData.CustomOutputs.Num(), EntryPointIndex });

	// Allocate a small buffer to make room for the custom output name plus index
	MIR::TTemporaryArray<TCHAR> TempNameBuffer{ Name.Len() + 8 };

	// Copy the custom output base name to the temp buffer.
	FCString::Snprintf(TempNameBuffer.GetData(), TempNameBuffer.Num(), TEXT("%.*s"), Name.Len(), Name.GetData());

	// Iterate over all the arguments and create the root outputs for each
	for (int32 i = 0; i < Args.Num(); ++i)
	{
		// Null arg means the caller wants slot i skipped.
		if (!Args[i])
		{
			continue;
		}

		// Append the index to the base name to make this custom output name, e.g. "TangentOutput0"
		int32 NameLen = Name.Len() + FCString::Snprintf(TempNameBuffer.GetData() + Name.Len(), TempNameBuffer.Num() - Name.Len(), TEXT("%d"), i);
		FStringView OutputName{ TempNameBuffer.GetData(), NameLen };

		// A dedicated entry point only needs the pixel stage output, since the getters run the pixel code.
		if (bDedicatedEntryPoint)
		{
			MIR::FRootOutput* Output = EmitMaterialRootOutput(*this, OutputName, MP_CustomOutput, Frequency, Args[i], MIR::Stage_Pixel, EntryPointIndex);
			OutputsData.CustomOutputs.Push({ Output->Name, Args[i]->Type, Frequency });
			continue;
		}

		// An output with its own entry point is evaluated only there, by its getter.
		if (DedicatedEntryPointFlags.IsValidIndex(i) && DedicatedEntryPointFlags[i])
		{
			const int32 OutputEntryPointIndex = Module->AddEntryPoint(OutputName, MIR::Stage_Pixel, 1);
			MIR::FRootOutput* Output = EmitMaterialRootOutput(*this, OutputName, MP_CustomOutput, Frequency, Args[i], MIR::Stage_Pixel, OutputEntryPointIndex);
			OutputsData.CustomOutputs.Push({ Output->Name, Args[i]->Type, Frequency, OutputEntryPointIndex });
			continue;
		}

		TStaticArray<MIR::FRootOutput*, 2> Outputs = EmitMaterialRootOutputs(*this, OutputName, MP_CustomOutput, Frequency, Args[i]);

		// Declare the custom output descriptor.
		OutputsData.CustomOutputs.Push({ Outputs[0]->Name, Args[i]->Type, Frequency });
	}
}

const FMaterialEmitter::FOutputInfo* FMaterialEmitter::FindOutputInfo(const MIR::FModule& InModule, const MIR::FInstruction* Output)
{
	const FMaterialOutputsData* OutputsData = InModule.UserData().Get<FMaterialOutputsData>();
	return OutputsData ? OutputsData->Infos.Find(Output) : nullptr;
}

TConstArrayView<FMaterialEmitter::FCustomOutputGroup> FMaterialEmitter::GetCustomOutputGroups(const MIR::FModule& InModule)
{
	const FMaterialOutputsData* OutputsData = InModule.UserData().Get<FMaterialOutputsData>();
	return OutputsData ? TConstArrayView<FCustomOutputGroup>(OutputsData->CustomOutputGroups) : TConstArrayView<FCustomOutputGroup>();
}

TConstArrayView<FMaterialEmitter::FCustomOutput> FMaterialEmitter::GetCustomOutputs(const MIR::FModule& InModule)
{
	const FMaterialOutputsData* OutputsData = InModule.UserData().Get<FMaterialOutputsData>();
	return OutputsData ? TConstArrayView<FCustomOutput>(OutputsData->CustomOutputs) : TConstArrayView<FCustomOutput>();
}

void FMaterialEmitter::Initialize(const FMaterialModuleParams& Params, MIR::FUserData& UserData)
{
	check(Params.MaterialInterface);
	ModuleParams = &Params;

	// The settings the externs and the HLSL generation read through the module.
	FMaterialModuleData& ModuleData = FMaterialModuleData::Get(GetModule());
	ModuleData.MaterialInterface = Params.MaterialInterface;
	ModuleData.ShaderPlatform = Params.ShaderPlatform;
	ModuleData.FeatureLevel = Params.FeatureLevel;
	ModuleData.BlendMode = Params.BlendMode;
	ModuleData.MaterialDomain = Params.MaterialDomain;

	DeclareMaterialAttributesAggregate();

	// Declare the material entry points, see FMaterialEntryPoints.
	const int32 NumProperties = MaterialAttributesAggregate::GetMaterialProperties().Num();
	ModuleData.EntryPoints = {
		.VertexStage = GetModule().AddEntryPoint(TEXTVIEW("VertexStage"), MIR::Stage_Vertex, 1),
		.PixelStage = GetModule().AddEntryPoint(TEXTVIEW("PixelStage"), MIR::Stage_Pixel, NumProperties),
		.ComputeStage = GetModule().AddEntryPoint(TEXTVIEW("ComputeStage"), MIR::Stage_Compute, NumProperties),
		.WorldPositionOffset = GetModule().AddEntryPoint(TEXTVIEW("WorldPositionOffset"), MIR::Stage_Vertex, 1),
		.VertexInterpolators = GetModule().AddEntryPoint(TEXTVIEW("VertexInterpolators"), MIR::Stage_Vertex),
	};

	bCompatibilityMode = Params.bCompatibilityMode;
	VertexInterpolatorsEntryPointIndex = ModuleData.EntryPoints.VertexInterpolators;
	MaterialInterface = Params.MaterialInterface;
	BaseMaterial = Params.MaterialInterface->GetBaseMaterial();
	BuildUserDataPtr = &UserData;
}

void FMaterialEmitter::SetGraph(FMaterialGraph* InGraph)
{
	Graph = InGraph;
}

/*-------------------------------- Input management --------------------------------*/

const UMaterialExpression* FMaterialEmitter::GetCurrentExpression() const
{
	return Graph->Current.Expression;
}

uint64 FMaterialEmitter::GetVariant() const
{
	return Graph->Current.Variant;
}

int32 FMaterialEmitter::GetRequestedOutput() const
{
	return Graph->Current.RequestedOutput;
}

MIR::FValueRef FMaterialEmitter::TryInput(const FExpressionInput* InInput)
{
	return TryInput(InInput, GetVariant());
}

MIR::FValueRef FMaterialEmitter::TryInput(const FExpressionInput* InInput, uint64 InVariant)
{
	return ResolveRequestedInput(InInput, Graph->RequestInputValue(InInput, InVariant), true);
}

MIR::FValueRef FMaterialEmitter::ResolveRequestedInput(const FExpressionInput* InInput, TOptional<MIR::FValue*> Result, bool bPassthrough)
{
	if (!Result.IsSet())
	{
		check(Graph->bCurrentRequestsInputsOnDemand);
		State = EState::Pending;
		return { MIR::FInvalid::Get(), InInput };
	}
	MIR::FValueRef Ref { Result.GetValue(), InInput };
	if (Ref.IsInvalid())
	{
		// We read FInvalid, meaning some upstream dependency errored. Turning on the error state
		// will give the option to the caller to early out, as well as signal the builder to propagate the
		// error state to current expression's outputs.
		State = EState::Error;
	}
	else
	{
		Ref.bPassthrough = bPassthrough;
	}
	return Ref;
}

// Compatibility mode: like legacy, only a disconnected input takes the default.
static bool UseInputDefault(const FMaterialEmitter& Em, const FExpressionInput* Input, MIR::FValueRef Value)
{
	return !Value && !(Em.IsCompatibilityMode() && Em.IsInputConnected(Input));
}

MIR::FValueRef FMaterialEmitter::Input(const FExpressionInput* InInput)
{
	return Input(InInput, GetVariant());
}

MIR::FValueRef FMaterialEmitter::Input(const FExpressionInput* InInput, uint64 InVariant)
{
	MIR::FValueRef Value = TryInput(InInput, InVariant);
	if (UseInputDefault(*this, InInput, Value))
	{
		return Value.To(Errorf(TEXT("Missing '%s' input value."), *SlowFindInputName(Graph->Current.Expression, InInput).ToString()));
	}
	return Value;
}

bool FMaterialEmitter::IsInputConnected(const FExpressionInput* InInput) const
{
	return InInput && InInput->GetTracedInput().Expression;
}

MIR::FValueRef FMaterialEmitter::InputDefaultBool(const FExpressionInput* InInput, bool Default)
{
	MIR::FValueRef Value = TryInput(InInput);
	return UseInputDefault(*this, InInput, Value) ? Value.To(ConstantBool(Default)) : Value;
}

MIR::FValueRef FMaterialEmitter::InputDefaultInt(const FExpressionInput* InInput, MIR::TInteger Default)
{
	MIR::FValueRef Value = TryInput(InInput);
	return UseInputDefault(*this, InInput, Value) ? Value.To(ConstantInt(Default)) : Value;
}

MIR::FValueRef FMaterialEmitter::InputDefaultInt2(const FExpressionInput* InInput, UE::Math::TIntVector2<MIR::TInteger> Default)
{
	MIR::FValueRef Value = TryInput(InInput);
	return UseInputDefault(*this, InInput, Value) ? Value.To(ConstantInt2(Default)) : Value;
}

MIR::FValueRef FMaterialEmitter::InputDefaultInt3(const FExpressionInput* InInput, UE::Math::TIntVector3<MIR::TInteger> Default)
{
	MIR::FValueRef Value = TryInput(InInput);
	return UseInputDefault(*this, InInput, Value) ? Value.To(ConstantInt3(Default)) : Value;
}

MIR::FValueRef FMaterialEmitter::InputDefaultInt4(const FExpressionInput* InInput, UE::Math::TIntVector4<MIR::TInteger> Default)
{
	MIR::FValueRef Value = TryInput(InInput);
	return UseInputDefault(*this, InInput, Value) ? Value.To(ConstantInt4(Default)) : Value;
}

MIR::FValueRef FMaterialEmitter::InputDefaultFloat(const FExpressionInput* InInput, MIR::TFloat Default)
{
	MIR::FValueRef Value = TryInput(InInput);
	return UseInputDefault(*this, InInput, Value) ? Value.To(ConstantFloat(Default)) : Value;
}

MIR::FValueRef FMaterialEmitter::InputDefaultFloat2(const FExpressionInput* InInput, UE::Math::TVector2<MIR::TFloat> Default)
{
	MIR::FValueRef Value = TryInput(InInput);
	return UseInputDefault(*this, InInput, Value) ? Value.To(ConstantFloat2(Default)) : Value;
}

MIR::FValueRef FMaterialEmitter::InputDefaultFloat3(const FExpressionInput* InInput, UE::Math::TVector<MIR::TFloat> Default)
{
	MIR::FValueRef Value = TryInput(InInput);
	return UseInputDefault(*this, InInput, Value) ? Value.To(ConstantFloat3(Default)) : Value;
}

MIR::FValueRef FMaterialEmitter::InputDefaultFloat4(const FExpressionInput* InInput, UE::Math::TVector4<MIR::TFloat> Default)
{
	MIR::FValueRef Value = TryInput(InInput);
	return UseInputDefault(*this, InInput, Value) ? Value.To(ConstantFloat4(Default)) : Value;
}

MIR::FValueRef FMaterialEmitter::InputDefault(const FExpressionInput* InInput, MIR::FValueRef Default)
{
	MIR::FValueRef Value = TryInput(InInput);
	return UseInputDefault(*this, InInput, Value) ? Default : Value;
}

/*-------------------------------- Output management -------------------------------*/

FMaterialEmitter& FMaterialEmitter::Output(int32 OutputIndex, MIR::FValueRef Value)
{
	// Translator-synthesized emissions (e.g. the hidden legacy-to-Substrate root conversion)
	// call Output() with no current source expression.
	// There is no precision setting to read and no FExpressionOutput to bind against in that case.
	UMaterialExpression* Expression = Graph->Current.Expression;
	if (Value.IsValid() && Expression != nullptr)
	{
		// The precision setting of the expression applies to every output it defines.
		const MIR::EPrecisionFlags PrecisionMarkup =
			(Expression->Precision == EMaterialExpressionPrecision::Full) ? MIR::EPrecisionFlags::FullRequested :
			(Expression->Precision == EMaterialExpressionPrecision::Half) ? MIR::EPrecisionFlags::HalfRequested :
			MIR::EPrecisionFlags::None;
		Value = ApplyPrecisionMarkup(Value, PrecisionMarkup);

		Output(Expression->GetOutput(OutputIndex), Value);
	}
	return *this;
}

static MIR::FSwizzleMask GetSwizzleMaskFromExpressionOutputMask(const FExpressionOutput& ExpressionOutput)
{
	MIR::FSwizzleMask SwizzleMask;
	if (ExpressionOutput.MaskR)
	{
		SwizzleMask.Append(MIR::EVectorComponent::X);
	}
	if (ExpressionOutput.MaskG)
	{
		SwizzleMask.Append(MIR::EVectorComponent::Y);
	}
	if (ExpressionOutput.MaskB)
	{
		SwizzleMask.Append(MIR::EVectorComponent::Z);
	}
	if (ExpressionOutput.MaskA)
	{
		SwizzleMask.Append(MIR::EVectorComponent::W);
	}
	return SwizzleMask;
}

FMaterialEmitter& FMaterialEmitter::Output(const FExpressionOutput* ExpressionOutput, MIR::FValueRef Value)
{
	if (Value.IsValid())
	{
		Graph->BindOutput(ExpressionOutput, Value);
	}
	return *this;
}

FMaterialEmitter& FMaterialEmitter::OutputUnset(MIR::FValueRef Value)
{
	if (Value && State != EState::Pending)
	{
		Graph->BindUnboundOutputs(Value);
	}
	return *this;
}

FMaterialEmitter& FMaterialEmitter::OutputsWithComponentMask(MIR::FValueRef Value)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	SetPreMaskOutputValue(Value);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	for (const FExpressionOutput& ExpressionOutput : Graph->Current.Expression->GetOutputs())
	{
		// Get the swizzle mask from this expression output component mask
		MIR::FSwizzleMask SwizzleMask = GetSwizzleMaskFromExpressionOutputMask(ExpressionOutput);

		// Apply the output's swizzle mask to the value
		MIR::FValueRef OutputValue = SwizzleMask.NumComponents > 0 ? Swizzle(Value, SwizzleMask) : Value;

		// Bind the resulting value to the output
		Output(&ExpressionOutput, OutputValue);
	}
	return *this;
}

FMaterialEmitter& FMaterialEmitter::SetPreMaskOutputValue(MIR::FValueRef Value)
{
	if (Value.IsValid())
	{
		Graph->BindPreMaskOutputs(Value);
	}
	return *this;
}

/*------------------------------- Subgraph management ------------------------------*/

void FMaterialEmitter::Subgraph(FName Name, int32 NumInputs, TArrayView<FMaterialSubgraphOutputMapping> Outputs)
{
	Graph->DeclareSubgraph(Name, NumInputs, Outputs);
}

void FMaterialEmitter::Subgraph(FName Name, int32 NumInputs, TArrayView<FMaterialSubgraphOutputMapping> Outputs, FMaterialParameterInfo const& ParameterOwner)
{
	Graph->DeclareSubgraph(Name, NumInputs, Outputs, ParameterOwner);
}

void FMaterialEmitter::Subgraph(FName Name, int32 NumInputs, TArrayView<FMaterialSubgraphOutputMapping> Outputs, FMaterialParameterInfo const& ParameterOwner, UMaterialFunctionInterface* Function)
{
	Graph->DeclareSubgraph(Name, NumInputs, Outputs, ParameterOwner, Function);
}

MIR::FValueRef FMaterialEmitter::TrySubgraphInput(int32 InputIndex)
{
	return TrySubgraphInput(InputIndex, GetVariant());
}

MIR::FValueRef FMaterialEmitter::TrySubgraphInput(int32 InputIndex, uint64 InVariant)
{
	return ResolveRequestedInput(nullptr, Graph->RequestSubgraphInputValue(InputIndex, InVariant), false);
}

MIR::FValueRef FMaterialEmitter::SubgraphInput(int32 InputIndex)
{
	MIR::FValueRef Value = TrySubgraphInput(InputIndex);
	if (!Value)
	{
		return Value.To(Errorf(TEXT("Missing subgraph input %d."), InputIndex));
	}
	return Value;
}

UMaterialExpression* FMaterialEmitter::GetSubgraphExpression() const
{
	return Graph->Current.Context->SubgraphExpression;
}

const FMaterialSubgraphContext* FMaterialEmitter::GetSubgraphContext() const
{
	return Graph->Current.Context;
}

void FMaterialEmitter::ApplySubgraphParameterOverride(FName ParameterName, FMaterialParameterMetadata& InOutMeta) const
{
	Graph->ApplySubgraphParameterOverride(ParameterName, InOutMeta);
}

FMaterialParameterInfo FMaterialEmitter::MakeParameterInfo(FName ParameterName) const
{
	FMaterialParameterInfo Info = Graph->GetCurrentParameterOwner();
	Info.Name = ParameterName;
	return Info;
}

/*---------------------------------- Material checks -------------------------------*/

MIR::FValueRef FMaterialEmitter::CheckMaterialDomainIsAnyOf(TConstArrayView<EMaterialDomain> Domains)
{
	if (Domains.Contains(BaseMaterial->MaterialDomain))
	{
		return {};
	}

	// Report the error message.
	FString ErrorMessage = TEXT("Expression does not support material domain '");
	ErrorMessage += StaticEnum<EMaterialDomain>()->GetValueAsString(BaseMaterial->MaterialDomain);
	ErrorMessage += TEXTVIEW("' (supported are ");

	for (int32 i = 0; i < Domains.Num(); ++i)
	{
		if (i > 0)
		{
			ErrorMessage += TEXTVIEW(", ");
		}
		ErrorMessage += StaticEnum<EMaterialDomain>()->GetValueAsString(Domains[i]);
	}
	ErrorMessage += TEXTVIEW(")");

	return Error(ErrorMessage);
}

MIR::FValueRef FMaterialEmitter::CheckMaterialHasUsageFlag(EMaterialUsage UsageFlag)
{
	if (!MaterialInterface->GetUsageByFlag(UsageFlag))
	{
		return Errorf(TEXT("This expression requires the material to enable usage flags %s."), *StaticEnum<EMaterialUsage>()->GetValueAsString(UsageFlag));
	}
	return {};
}

/*-------------------------------- Material accessors ------------------------------*/

EShaderPlatform FMaterialEmitter::GetShaderPlatform() const
{
	return FMaterialModuleData::Get(GetModule()).ShaderPlatform;
}

const ITargetPlatform* FMaterialEmitter::GetTargetPlatform() const
{
	return ModuleParams->TargetPlatform;
}

ERHIFeatureLevel::Type FMaterialEmitter::GetFeatureLevel() const
{
	return FMaterialModuleData::Get(GetModule()).FeatureLevel;
}

EMaterialQualityLevel::Type FMaterialEmitter::GetQualityLevel() const
{
	return ModuleParams->QualityLevel;
}

bool FMaterialEmitter::IsPreviewMaterial() const
{
	return ModuleParams->bIsPreviewMaterial;
}

bool FMaterialEmitter::IsValidating() const
{
	return ModuleParams->bValidationMode;
}

const FStaticParameterSet* FMaterialEmitter::GetStaticParameterSet() const
{
	return ModuleParams->StaticParameters;
}

const FMaterialShaderMapId* FMaterialEmitter::GetShaderMapId() const
{
	return ModuleParams->ShaderMapId;
}

EMaterialDomain FMaterialEmitter::GetMaterialDomain() const
{
	return FMaterialModuleData::Get(GetModule()).MaterialDomain;
}

MIR::FValueRef FMaterialEmitter::CheckFeatureLevelIsAtLeast(ERHIFeatureLevel::Type MinFeatureLevel)
{
	if (GetFeatureLevel() < MinFeatureLevel)
	{
		FString FeatureLevelName, MinFeatureLevelName;
		GetFeatureLevelName(GetFeatureLevel(), FeatureLevelName);
		GetFeatureLevelName(MinFeatureLevel, MinFeatureLevelName);
		return Errorf(TEXT("Expression not supported with feature level %s. %s or higher required."), *FeatureLevelName, *MinFeatureLevelName);
	}
	return {};
}

MIR::FValueRef FMaterialEmitter::SubsurfaceColorDefault()
{
	// TWOSIDEDFOLIAGE_SUBSURFACECOLOR_HACK
	// TwoSidedFoliage defaults SubsurfaceColor to black (0,0,0) instead of the usual white (1,1,1).
	// The legacy translator keys this off the *compiled* shading models (what survives static switches).
	// We do the same when the declared models decide it up front. Otherwise a static switch might compile
	// TwoSidedFoliage out, which MIR only knows post-analysis, so we defer to a value kind resolved at lower time.

	enum class EDefault { White, Black, Deferred } Default;

	if (!MaterialInterface || !MaterialInterface->IsShadingModelFromMaterialExpression())
	{
		// No expression-driven shading model (or no material at all): the declared field is authoritative, so
		// there is no static-switch ambiguity. Mirror legacy's fallback of the declared models filtered by platform.
		FMaterialShadingModelField ShadingModels = MaterialInterface ? MaterialInterface->GetShadingModels() : FMaterialShadingModelField();
		UMaterialInterface::FilterOutPlatformShadingModels(GetShaderPlatform(), ShadingModels);
		Default = ShadingModels.HasShadingModel(MSM_TwoSidedFoliage) ? EDefault::Black : EDefault::White;
	}
	else
	{
		// Expression-driven: absent TwoSidedFoliage the hack can never apply; if it is the only declared model it
		// always applies. Otherwise a static switch might compile it out, which is only known once the graph is
		// analyzed, so defer the choice to HLSL-lower time when the compiled shading-model set is final.
		const FMaterialShadingModelField DeclaredModels = MaterialInterface->GetShadingModels();
		if (!DeclaredModels.HasShadingModel(MSM_TwoSidedFoliage))
		{
			Default = EDefault::White;
		}
		else
		{
			Default = DeclaredModels.CountShadingModels() == 1 ? EDefault::Black : EDefault::Deferred;
		}
	}

	switch (Default)
	{
		case EDefault::Black:
			return ConstantFloat3({ 0.0f, 0.0f, 0.0f });

		case EDefault::Deferred:
		{
			// Resolved when lowering to HLSL, once the compiled shading models are known.
			struct FDeferredSubsurfaceColorDefault
			{
				MIR::FExternInfo GetInfo() const
				{
					return
					{
						.Name  = TEXTVIEW("DeferredSubsurfaceColorDefault"),
						.Type  = MIR::FType::MakeFloatVector(3),
						.Flags = MIR::EExternFlags::ForceInline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure,
					};
				}

				void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
				{
					const bool bTwoSidedFoliage = FMaterialModuleData::Get(*Printer.Module).ShadingModelsFromCompilation.HasShadingModel(MSM_TwoSidedFoliage);
					Printer << (bTwoSidedFoliage ? TEXTVIEW("float3(0.0, 0.0, 0.0)") : TEXTVIEW("float3(1.0, 1.0, 1.0)"));
				}
			};
			return Extern<FDeferredSubsurfaceColorDefault>({});
		}

		default: // White
			return ConstantFloat3({ 1.0f, 1.0f, 1.0f });
	}
}

//------------------------------------------------------------------------
//                   FMaterialEmitter::FExternFromInlineDecl
//------------------------------------------------------------------------

MIR::FExternInfo FMaterialEmitter::FExternFromInlineDecl::GetInfo() const
{
	check((Decl->CodeHLSLDDX && Decl->CodeHLSLDDY) || (!Decl->CodeHLSLDDX && !Decl->CodeHLSLDDY)); // Either both derivative snippets should be provided or neither
	
	// If no derivative was provided and this extern does not explicitly disallow derivatives, add the ZeroDerivatives flag
	MIR::EExternFlags Flags = Decl->Flags;
	if (!Decl->CodeHLSLDDX && (Flags & MIR::EExternFlags::NoDifferentials) == MIR::EExternFlags::None)
	{
		Flags |= MIR::EExternFlags::ZeroDifferentials;
	}

	return
		{
			.Name 			  = TEXT("ExternFromInlineDecl"),
			.Type 			  = Decl->Type,
			.DifferentialType = Decl->DifferentialType,
			.Flags 			  = Flags,
			.EstimatedTextureSamples = Decl->EstimatedTextureSamples,
		};
}

void FMaterialEmitter::FExternFromInlineDecl::Analyze(MIR::FExternAnalysisContext& Context)
{
	FMaterialModuleData& ModuleData = FMaterialModuleData::Get(*Context.Module);
	// Validate this external code can be used for the current material domain. Empty list implies no  restriction on material domains.
	const EMaterialDomain Domain = ModuleData.MaterialDomain;
	if ((Decl->MaterialDomainMask & (1 << (uint32)Domain)) == 0)
	{
		Context.Errorf(TEXT("Inline HLSL instruction does not support material domain '%s'."), *MaterialDomainString(Domain));
	}

	// Cast from material feature level enum to RHI feature level enum
	if (ModuleData.FeatureLevel < (ERHIFeatureLevel::Type)Decl->MinimumFeatureLevel)
	{
		FString FeatureLevelName;
		FString MinimumFeatureLevelName;
		GetFeatureLevelName(ModuleData.FeatureLevel, FeatureLevelName);
		GetFeatureLevelName((ERHIFeatureLevel::Type)Decl->MinimumFeatureLevel, MinimumFeatureLevelName);

		Context.Errorf(TEXT("Inline HLSL instruction requires feature level %s. Current feature level is %s."), *MinimumFeatureLevelName, *FeatureLevelName);
	}

	// Merge declared graph properties into every entry point: they are intrinsic to this inline HLSL instruction.
	Context.AddGraphProperties(Decl->GraphProperties);

	// Precision overrides
	if (Context.Extern_Internal)
	{
		Context.Extern_Internal->PrecisionFlags |= Decl->PrecisionFlags;
	}
}

void FMaterialEmitter::FExternFromInlineDecl::AnalyzeInStage(MIR::FExternAnalysisContext& Context, MIR::EStage Stage)
{
	if (!MIR::IsStageInMask(Stage, Decl->AllowedStages))
	{
		Context.Errorf(TEXT("Inline HLSL instruction not valid in the %s stage."), MIR::LexToString(Stage));
	}
}

void FMaterialEmitter::FExternFromInlineDecl::ToHLSL(MIR::FExternPrinterHLSL& Printer) const
{
	switch (Printer.Differential)
	{
		case MIR::EExternDifferential::None:        Printer << Decl->CodeHLSL; break;
		case MIR::EExternDifferential::ScreenSpaceX: check(Decl->CodeHLSLDDX); Printer << Decl->CodeHLSLDDX; break;
		case MIR::EExternDifferential::ScreenSpaceY: check(Decl->CodeHLSLDDY); Printer << Decl->CodeHLSLDDY; break;
	}
}

/*-------------------------------- Material parameters -----------------------------*/

FMaterialParameterInfo FMaterialEmitter::GetUniformParameterInfo(FName Name) const
{
	FMaterialParameterInfo ParameterInfo = Graph->GetCurrentParameterOwner();
	ParameterInfo.Name = Name;
	return ParameterInfo;
}

// Returns the uniform that reads Source, declaring it with Declare on first use.
template <typename DeclareType>
static MIR::FValueRef FindOrDeclareUniform(FMaterialEmitter& Em, const FMaterialUniformSource& Source, DeclareType&& Declare, EMaterialSamplerType SamplerType = SAMPLERTYPE_MAX)
{
	FMaterialUniformSources& UniformSources = FMaterialModuleData::Get(Em.GetModule()).UniformSources;
	if (MIR::FValue* Uniform = UniformSources.FindUniform(Source))
	{
		// The reuse is an emission of the uniform from the current source.
		if (Em.Frontend)
		{
			Em.Frontend->OnValueEmitted(Uniform, Em.GetCurrentSource());
		}
		return Uniform;
	}

	MIR::FValueRef Uniform = Declare();
	if (!Uniform.IsNullOrPoison())
	{
		UniformSources.Add(Source, Uniform, SamplerType);
	}
	return Uniform;
}

MIR::FValueRef FMaterialEmitter::NamedPrimitiveUniform(FName Name, MIR::FValueRef DefaultConstant, EMaterialParameterType ParameterType)
{
	if (DefaultConstant.IsNullOrPoison())
	{
		return DefaultConstant;
	}

	if (!DefaultConstant->Type.AsPrimitive())
	{
		return Error(TEXT("Default value must have primitive type."));
	}

	if (!DefaultConstant->IsConstant())
	{
		return Error(TEXT("Default value is expected to be constant."));
	}

	return FindOrDeclareUniform(*this, { .Type = DefaultConstant->Type, .ParameterInfo = GetUniformParameterInfo(Name), .DefaultValue = DefaultConstant.Value, .ParameterType = ParameterType }, [this, &DefaultConstant]()
	{
		return PrimitiveUniform(DefaultConstant->Type);
	});
}

MIR::FValueRef FMaterialEmitter::TextureUniform(FName Name, UTexture* Texture, MIR::FType Type, EMaterialSamplerType SamplerType)
{
	check(Texture);

	// The legacy translator skips VerifySamplerType for some texture expressions (e.g. UMaterialExpressionTextureObject,
	// UMaterialExpressionTextureObjectParameter -- see UE-68862) because enforcing it breaks existing materials whose
	// authored SamplerType doesn't match the texture. Match that tolerance in the Compatibility mode.
	if (!IsCompatibilityMode())
	{
		FString SamplerTypeError;
		if (!MaterialExpressionUtils::VerifySamplerType(GetShaderPlatform(), GetTargetPlatform(), Texture, SamplerType, SamplerTypeError))
		{
			return Errorf(TEXT("%s"), *SamplerTypeError);
		}
	}

	return EmitTextureUniform(Name, Texture, Type, SamplerType);
}

MIR::FValueRef FMaterialEmitter::TextureUniform(FName Name, USparseVolumeTexture* SparseVolumeTexture, EMaterialSamplerType SamplerType)
{
	check(SparseVolumeTexture);
	return EmitTextureUniform(Name, SparseVolumeTexture, MIR::FType::MakeSparseVolumeTexture(), SamplerType);
}

MIR::FValueRef FMaterialEmitter::UserTypeTextureUniform(FName Name, UObject* TextureObject, MIR::FType Type, EMaterialSamplerType SamplerType)
{
	check(Type.IsUserType());
	return EmitTextureUniform(Name, TextureObject, Type, SamplerType);
}

MIR::FValueRef FMaterialEmitter::UserTypeTextureCollection(FName Name, UTextureCollection* Texture, MIR::FType Type)
{
	check(Type.IsUserType());
	return EmitTextureCollectionUniform(Name, Texture, Type);
}

MIR::FValueRef FMaterialEmitter::EmitTextureUniform(FName Name, UObject* TextureObject, MIR::FType Type, EMaterialSamplerType SamplerType)
{
	// A texture is one uniform whatever sampler type declares it. The first sampler type is kept.
	return FindOrDeclareUniform(*this, { .Type = Type, .ParameterInfo = GetUniformParameterInfo(Name), .DefaultObject = TextureObject }, [this, Type, TextureObject]()
	{
		return MIR::FEmitter::TextureUniform(Type, TextureObject);
	}, SamplerType);
}

EMaterialSamplerType FMaterialEmitter::GetTextureSamplerType(MIR::FValueRef Texture) const
{
	// The texture value can be wrapped in side effects.
	const MIR::FValueRef Uniform = GetTextureUniformValue(Texture);
	const MIR::FTextureUniform* TextureUniform = Uniform ? Uniform->GetTextureUniform() : nullptr;
	return TextureUniform ? FMaterialModuleData::Get(GetModule()).UniformSources.GetSamplerType(TextureUniform) : SAMPLERTYPE_MAX;
}

MIR::FValueRef FMaterialEmitter::EmitTextureCollectionUniform(FName Name, UTextureCollection* TextureCollection, MIR::FType Type)
{
	return FindOrDeclareUniform(*this, { .Type = Type, .ParameterInfo = GetUniformParameterInfo(Name), .DefaultObject = TextureCollection }, [this, Type, TextureCollection]()
	{
		return TextureCollectionUniform(Type, TextureCollection);
	});
}

MIR::FValueRef FMaterialEmitter::TextureValueUniform(MIR::FType Type, EPreshader2Opcode TextureOp, MIR::FValueRef TextureUniform, int32 TextureOpData)
{
	if (TextureUniform.IsNullOrPoison())
	{
		return TextureUniform;
	}

	// The side effects the texture value carries stay live through the value read from it.
	if (const MIR::FSideEffect* TextureSideEffect = TextureUniform->As<MIR::FSideEffect>())
	{
		return SideEffect(TextureValueUniform(Type, TextureOp, TextureUniform.To(TextureSideEffect->PassthroughValue), TextureOpData), TextureSideEffect->SideEffectValue);
	}

	const MIR::FTextureUniform* Uniform = TextureUniform->GetTextureUniform();
	if (!Uniform || !Uniform->Texture)
	{
		return Error(TEXT("Missing default texture from source parameter"));
	}

	MIR::FValueRef Value = FindOrDeclareUniform(*this, { .Type = Type, .TextureOp = TextureOp, .TextureUniform = Uniform, .TextureOpData = TextureOpData }, [this, Type]()
	{
		return PrimitiveUniform(Type);
	});

	// A value read from a texture (its size, a virtual texture transform) is kept at full precision.
	if (Value.IsNotPoison())
	{
		Value->PrecisionFlags |= MIR::EPrecisionFlags::FullRequested;
	}
	return Value;
}

// Reads the vector of a material parameter collection at the index given by its argument.
struct FParameterCollectionVectorExtern
{
	UMaterialParameterCollection* Collection;

	// Index of the collection among the ones the material reads. Set during analysis.
	int32 AnalysisCollectionIndex;

	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXTVIEW("ParameterCollectionVector"),
			.Type = MIR::FType::MakeFloatVector(4),
			.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure,
		};
	}

	void Analyze(MIR::FExternAnalysisContext& Context)
	{
		TArray<UMaterialParameterCollection*>& Collections = FMaterialModuleData::Get(*Context.Module).ParameterCollections;
		AnalysisCollectionIndex = Collections.Find(Collection);
		if (AnalysisCollectionIndex == INDEX_NONE && Collections.Num() < (int32)MaxNumParameterCollectionsPerMaterial)
		{
			AnalysisCollectionIndex = Collections.Add(Collection);
		}

		if (AnalysisCollectionIndex == INDEX_NONE)
		{
			Context.Error(TEXT("Material references too many MaterialParameterCollections!  A material may only reference 2 different collections."));
		}
	}

	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
		Printer << TEXTVIEW("MaterialCollection") << AnalysisCollectionIndex << TEXTVIEW(".Vectors[") << Printer.Arg(0) << TEXTVIEW("]");
	}

	void CopyTo(FParameterCollectionVectorExtern& Other) const
	{
		Other.Collection = Collection;
		Other.AnalysisCollectionIndex = AnalysisCollectionIndex;
	}
};

MIR::FValueRef FMaterialEmitter::ParameterCollectionVector(UMaterialParameterCollection* Collection, int32 VectorIndex)
{
	return Extern<FParameterCollectionVectorExtern>({ .Collection = Collection, .AnalysisCollectionIndex = INDEX_NONE }, ConstantInt(VectorIndex));
}


static bool TryGetRerouteInput(UMaterialExpressionRerouteBase* Reroute, FExpressionInput& OutInput)
{
	if (UMaterialExpressionReroute* SimpleReroute = ::Cast<UMaterialExpressionReroute>(Reroute))
	{
		OutInput = SimpleReroute->Input;
		return true;
	}
	if (UMaterialExpressionNamedRerouteDeclaration* Declaration = ::Cast<UMaterialExpressionNamedRerouteDeclaration>(Reroute))
	{
		OutInput = Declaration->Input;
		return true;
	}
	if (UMaterialExpressionNamedRerouteUsage* Usage = ::Cast<UMaterialExpressionNamedRerouteUsage>(Reroute))
	{
		if (Usage->IsDeclarationValid())
		{
			OutInput = Usage->Declaration->Input;
			return true;
		}
	}
	return false;
}

MIR::FValueRef FMaterialEmitter::CheckInputIsConnected(FExpressionInput& Input, const TCHAR* InputName)
{
	// Iteratively trace through reroute nodes to find the real connected expression.
	FExpressionInput TracedInput = Input;
	TArray<const UMaterialExpression*, TInlineAllocator<4>> Visited;
	while (UMaterialExpressionRerouteBase* Reroute = ::Cast<UMaterialExpressionRerouteBase>(TracedInput.Expression))
	{
		if (Visited.Contains(Reroute))
		{
			TracedInput.Expression = nullptr;
			break;
		}
		
		Visited.Add(Reroute);

		if (!TryGetRerouteInput(Reroute, TracedInput))
		{
			TracedInput.Expression = nullptr;
			break;
		}
	}

	if (!TracedInput.Expression)
	{
		return Errorf(TEXT("Input '%s' must be connected."), InputName);
	}
	return {};
}

MIR::FValueRef FMaterialEmitter::CompileWithDefaultFloat(const FExpressionInput* Input, float Default)
{
	MIR::FValueRef Value = TryInput(Input);
	return Value ? Value : Value.To(ConstantFloat(Default));
}

MIR::FValueRef FMaterialEmitter::CompileWithDefaultBool(const FExpressionInput* Input, bool Default)
{
	MIR::FValueRef Value = TryInput(Input);
	return Value ? Value : Value.To(ConstantBool(Default));
}

MIR::FValueRef FMaterialEmitter::ViewportUV()
{
	static const FName Name(TEXT("ViewportUV"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::CameraVector()
{
	static const FName Name(TEXT("CameraVector"));
	if (MIR::FValueRef Value = TryEmitBakeReplacement(Name))
	{
		return Value;
	}
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::ReflectionVector()
{
	static const FName Name(TEXT("ReflectionVector"));
	if (MIR::FValueRef Value = TryEmitBakeReplacement(Name))
	{
		return Value;
	}
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::PixelDepth()
{
	static const FName Name(TEXT("PixelDepth"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::ObjectLocalBoundsMin()
{
	static const FName Name(TEXT("ObjectLocalBoundsMin"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::ObjectLocalBoundsMax()
{
	static const FName Name(TEXT("ObjectLocalBoundsMax"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::PreSkinnedLocalBoundsHalf()
{
	static const FName Name(TEXT("PreSkinnedLocalBoundsHalf"));
	if (MIR::FValueRef Value = TryEmitBakeReplacement(Name))
	{
		return Value;
	}
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::PreSkinnedLocalBoundsFull()
{
	static const FName Name(TEXT("PreSkinnedLocalBoundsFull"));
	if (MIR::FValueRef Value = TryEmitBakeReplacement(Name))
	{
		return Value;
	}
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::PreSkinnedLocalBoundsMin()
{
	static const FName Name(TEXT("PreSkinnedLocalBoundsMin"));
	if (MIR::FValueRef Value = TryEmitBakeReplacement(Name))
	{
		return Value;
	}
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::PreSkinnedLocalBoundsMax()
{
	static const FName Name(TEXT("PreSkinnedLocalBoundsMax"));
	if (MIR::FValueRef Value = TryEmitBakeReplacement(Name))
	{
		return Value;
	}
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::ParticleSubUVCoords0()
{
	static const FName Name(TEXT("ParticleSubUVCoords0"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::ParticleSubUVCoords0(MIR::FValueRef Dependency)
{
	static const FName Name(TEXT("ParticleSubUVCoords0"));
	return ExternFromMaterialDecl(Name, { Dependency });
}

MIR::FValueRef FMaterialEmitter::ParticleSubUVCoords1()
{
	static const FName Name(TEXT("ParticleSubUVCoords1"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::ParticleSubUVLerp()
{
	static const FName Name(TEXT("ParticleSubUVLerp"));
	return ExternFromMaterialDecl(Name);
}

static bool IsConstFloatOfPow2Expression(MIR::FValueRef TileScaleIndexValue)
{
	using namespace UE::MaterialTranslatorUtils;
	if (MIR::FConstant* ConstIndex = TileScaleIndexValue->As<MIR::FConstant>())
	{
		return IsFloatPowerOfTwo(ConstIndex->Float);
	}
	else if (MIR::FComposite* Composite = TileScaleIndexValue->As<MIR::FComposite>())
	{
		for (MIR::FValue* Component : Composite->GetComponents())
		{
			MIR::FConstant* ConstComponent = Component->As<MIR::FConstant>();
			if (!ConstComponent || !IsFloatPowerOfTwo(ConstComponent->Float))
			{
				return false;
			}
		}
		return true;
	}
	return false;
}

static MIR::FValueRef EmitPeriodicWorldPositionOrigin(FMaterialEmitter& Em, MIR::FValueRef TileScaleIndexValue)
{
	return Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float3, IsConstFloatOfPow2Expression(TileScaleIndexValue) ? TEXT("GetPeriodicWorldOrigin_Pow2($0)") : TEXT("GetPeriodicWorldOrigin($0)") }, TileScaleIndexValue);
}

static MIR::FValueRef EmitMatrixCastTo3x3(FMaterialEmitter& Em, MIR::FValueRef MatrixValue)
{
	return Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float3x3, MatrixValue->Type.IsDouble() ? TEXT("DFToFloat3x3($0)") : TEXT("(float3x3)$0") }, MatrixValue);
}

static MIR::FValueRef EmitMatrixMultiply(FMaterialEmitter& Em, MIR::FValueRef VectorValue, MIR::FValueRef MatrixValue, bool bHasWComponent)
{
	if (bHasWComponent)
	{
		// mul(Float4(V, 1.0), M).xyz
		MIR::FValueRef const Vector4Value = Em.Vector4(VectorValue, Em.ConstantOne(MIR::EScalarKind::Float));
		return Em.Swizzle(Em.MatrixMultiply(Vector4Value, MatrixValue), MIR::FSwizzleMask::XYZ());
	}
	return Em.MatrixMultiply(VectorValue, EmitMatrixCastTo3x3(Em, MatrixValue)); // mul(V, (Float3x3)M)
}

static MIR::FValueRef EmitMultiplyTransposeMatrix(FMaterialEmitter& Em, MIR::FValueRef MatrixValue, MIR::FValueRef VectorValue, bool bHasWComponent)
{
	// TODO: this should be removed when the Transpose operator is added to the translator.
	if (bHasWComponent)
	{
		// mul(M, Float4(V, 1.0)).xyz
		MIR::FValueRef const Vector4Value = Em.Vector4(VectorValue, Em.ConstantOne(MIR::EScalarKind::Float));
		return Em.Swizzle(Em.MatrixMultiply(MatrixValue, Vector4Value), MIR::FSwizzleMask::XYZ());
	}
	return Em.MatrixMultiply(EmitMatrixCastTo3x3(Em, MatrixValue), VectorValue); // mul((Float3x3)M, V)
}

static MIR::FValueRef EmitMultiplyTranslatedMatrix(FMaterialEmitter& Em, MIR::FValueRef VectorValue, MIR::FValueRef MatrixPreTranslation, bool bHasWComponent)
{
	if (bHasWComponent)
	{
		// mul(Float4(V, 1.0), DFFastToTranslatedWorld(M, ResolvedView.PreViewTranslation)).xyz
		MatrixPreTranslation = Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float4x4, TEXT("DFFastToTranslatedWorld($0, ResolvedView.<PREV>PreViewTranslation)") }, MatrixPreTranslation);
		MIR::FValueRef const Vector4Value = Em.Vector4(VectorValue, Em.ConstantOne(MIR::EScalarKind::Float));
		return Em.Swizzle(Em.MatrixMultiply(Vector4Value, MatrixPreTranslation), MIR::FSwizzleMask::XYZ());
	}
	else
	{
		// mul(V, DFToFloat3x3(M))
		return Em.MatrixMultiply(VectorValue, EmitMatrixCastTo3x3(Em, MatrixPreTranslation));
	}
}

static MIR::FValueRef EmitMultiplyLWCMatrix(FMaterialEmitter& Em, MIR::FValueRef VectorValue, MIR::FValueRef MatrixValue, bool bHasWComponent, bool bDemote)
{
	static const FMaterialEmitter::FExternInlineDeclaration DeclA{ .Type = MIR::FType::MakeFloatVector(3), .Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure, .CodeHLSL = TEXT("WSMultiplyDemote($0, $1)") };
	static const FMaterialEmitter::FExternInlineDeclaration DeclB{ .Type = MIR::FType::MakeDoubleVector(3), .Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure, .CodeHLSL = TEXT("WSMultiply($0, $1)") };
	static const FMaterialEmitter::FExternInlineDeclaration DeclC{ .Type = MIR::FType::MakeFloatVector(3), .Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure, .CodeHLSL = TEXT("WSMultiplyVector($0, $1)") };

	const FMaterialEmitter::FExternInlineDeclaration& Decl = bHasWComponent ? ( bDemote ? DeclA : DeclB ) : DeclC;
	const bool bRequiresVectorDouble = (bHasWComponent && bDemote);

	if (VectorValue->Type.IsDouble() != bRequiresVectorDouble)
	{
		VectorValue = Em.CastToScalarKind(VectorValue, bRequiresVectorDouble ? MIR::EScalarKind::Double : MIR::EScalarKind::Float);
	}

	return Em.Extern<FMaterialEmitter::FExternFromInlineDecl>(&Decl, VectorValue, MatrixValue);
}

MIR::FValueRef FMaterialEmitter::TransformVector(MIR::FValueRef InputValue, EMaterialCommonBasis TransformSourceBasis, EMaterialCommonBasis TransformDestBasis,
	bool bIsPositionTransform, MIR::FValueRef PeriodicWorldTileSizeValue, MIR::FValueRef FirstPersonInterpolationAlphaValue)
{
	FMaterialEmitter& Em = *this;

	// Lightmass has no transforms and passes the input through untouched, like the legacy translator.
	if (Em.IsLightmassExport())
	{
		return InputValue;
	}

	// Construct float3(0,0,x) out of the input if it is a scalar
	// This way artists can plug in a scalar and it will be treated as height, or a vector displacement
	if (TransformSourceBasis == MCB_Tangent && InputValue->Type.IsScalar())
	{
		MIR::FValueRef Zero = Em.ConstantZero(MIR::EScalarKind::Float);
		InputValue = Em.Vector3(Zero, Zero, InputValue);
	}
	
	// Cast the input value to a 3 component vector then make sure it's valid.
	InputValue = Em.CastToVector(InputValue, 3);
	if (!InputValue.IsValid())
	{
		return InputValue.ToInvalid();
	}

	// Only world space position transforms keep LWC precision. 
	// Every other basis is single-precision, so demote LWC inputs to float before the transform.
	const bool bKeepLWC = (TransformSourceBasis == MCB_World && bIsPositionTransform);
	InputValue = Em.CastToScalarKind(InputValue, bKeepLWC ? MIR::EScalarKind::Double : MIR::EScalarKind::Float);
	if (!InputValue.IsValid())
	{
		return InputValue.ToInvalid();
	}

	MIR::FType ResultType = (TransformDestBasis == MCB_World && bIsPositionTransform) ? MIR::FType::MakeDoubleVector(3) : MIR::FType::MakeFloatVector(3);

	EMaterialCommonBasis IntermediaryBasis = MCB_World;

	switch (TransformSourceBasis)
	{
		case MCB_Tangent:
			check(!bIsPositionTransform);
			if (TransformDestBasis == MCB_World)
			{
				return Em.MatrixMultiply(InputValue, Em.TangentToWorld());
			}
			// else use MCB_World as intermediary basis
			break;

		case MCB_Local:
			switch (TransformDestBasis)
			{
				case MCB_World:
				{
					return Em.Extern<MIR::FExternSimpleHLSL>(
						{
							bIsPositionTransform ? MIR::EExternSimpleType::Double3 : MIR::EExternSimpleType::Float3,
							bIsPositionTransform ? TEXT("TransformLocalPositionTo<PREV>World(Parameters, $0)") : TEXT("TransformLocalVectorTo<PREV>World(Parameters, $0)")
						}, InputValue);
				}

				case MCB_TranslatedWorld:
					if (bIsPositionTransform)
					{
						return EmitMultiplyTranslatedMatrix(Em, InputValue, Em.GetLocalToWorldDF(), bIsPositionTransform);
					}
					break;

				case MCB_PeriodicWorld:
				case MCB_FirstPerson:
					IntermediaryBasis = MCB_TranslatedWorld;
					break;

				default:
					// else use MCB_World as intermediary basis
					break;
			}
			break;

		case MCB_TranslatedWorld:
			switch (TransformDestBasis)
			{
				case MCB_World:
					// Use Negate then Add to avoid Subtract behavior which assumes we want a relative offset demotes to float.
					return bIsPositionTransform
						? Em.Add(Em.Negate(Em.GetPreViewTranslation()), InputValue)
						: InputValue;

				case MCB_Camera:
					return EmitMatrixMultiply(Em, InputValue, Em.TranslatedWorldToCameraView(), bIsPositionTransform);

				case MCB_View:
					return EmitMatrixMultiply(Em, InputValue, Em.TranslatedWorldToView(), bIsPositionTransform);

				case MCB_Tangent:
					return EmitMultiplyTransposeMatrix(Em, Em.TangentToWorld(), InputValue, bIsPositionTransform);

				case MCB_Local:
					return EmitMultiplyTranslatedMatrix(Em, InputValue, Em.GetWorldToLocalDF(), bIsPositionTransform);

				case MCB_MeshParticle:
					return EmitMultiplyTranslatedMatrix(Em, InputValue, Em.WorldToParticle(), bIsPositionTransform);

				case MCB_Instance:
					return EmitMultiplyTranslatedMatrix(Em, InputValue, Em.GetWorldToInstanceDF(), bIsPositionTransform);

				case MCB_PeriodicWorld:
					if (!PeriodicWorldTileSizeValue.IsValid())
					{
						return Em.Error(TEXT("Missing periodic world tile size"));
					}
					return Em.Subtract(InputValue, EmitPeriodicWorldPositionOrigin(Em, PeriodicWorldTileSizeValue));

				case MCB_FirstPerson:
				{
					if (!FirstPersonInterpolationAlphaValue.IsValid())
					{
						return Em.Error(TEXT("Missing first person interpolation alpha"));
					}
					// The first person transform is actually a 3x3 matrix and can therefore be used for derivatives as well.
					MIR::FValueRef LerpAlphaClampedIndexValue = Em.Saturate(Em.CastToFloat(FirstPersonInterpolationAlphaValue, 1));
					return Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float3, TEXT("TransformTo<PREVIOUS>FirstPerson($0, $1)") }, InputValue, LerpAlphaClampedIndexValue);
				}

				default:
					break; // else use MCB_World as intermediary basis
			}
			break;

		case MCB_World:
			switch (TransformDestBasis)
			{
				case MCB_Tangent:
					return EmitMultiplyTransposeMatrix(Em, Em.TangentToWorld(), InputValue, bIsPositionTransform);

				case MCB_Local:
					return EmitMultiplyLWCMatrix(Em, InputValue, Em.GetWorldToLocal(), bIsPositionTransform, true);

				case MCB_TranslatedWorld:
					return bIsPositionTransform
						? Em.Add(InputValue, Em.GetPreViewTranslation())
						: InputValue;

				case MCB_MeshParticle:
					return EmitMultiplyLWCMatrix(Em, InputValue, Em.GetWorldToParticle(), bIsPositionTransform, true);

				case MCB_Instance:
					return EmitMultiplyLWCMatrix(Em, InputValue, Em.GetWorldToInstance(), bIsPositionTransform, true);

				default:
					// else use MCB_TranslatedWorld as intermediary basis
					IntermediaryBasis = MCB_TranslatedWorld;
					break;
			}
			break;

		case MCB_Camera:
			if (TransformDestBasis == MCB_TranslatedWorld)
			{
				return EmitMatrixMultiply(Em, InputValue, Em.CameraViewToTranslatedWorld(), bIsPositionTransform);
			}
			
			// else use MCB_TranslatedWorld as intermediary basis
			IntermediaryBasis = MCB_TranslatedWorld;
			break;

		case MCB_View:
			if (TransformDestBasis == MCB_TranslatedWorld)
			{
				return EmitMatrixMultiply(Em, InputValue, Em.ViewToTranslatedWorld(), bIsPositionTransform);
			}

			// else use MCB_TranslatedWorld as intermediary basis
			IntermediaryBasis = MCB_TranslatedWorld;
			break;

		case MCB_MeshParticle:
			switch (TransformDestBasis)
			{
				case MCB_World:
					return EmitMultiplyLWCMatrix(Em, InputValue, Em.GetParticleToWorld(), bIsPositionTransform, false);

				case MCB_TranslatedWorld:
					return EmitMultiplyTranslatedMatrix(Em, InputValue, Em.ParticleToWorld(), bIsPositionTransform);

				case MCB_PeriodicWorld:
				case MCB_FirstPerson:
					IntermediaryBasis = MCB_TranslatedWorld;
					break;

				default:
					break; // use World as an intermediary base
			}
			break;

		case MCB_Instance:
			switch(TransformDestBasis)
			{
				case MCB_World:
					return EmitMultiplyLWCMatrix(Em, InputValue, Em.GetInstanceToWorld(), bIsPositionTransform, false);

				case MCB_TranslatedWorld:
					return EmitMultiplyTranslatedMatrix(Em, InputValue, Em.GetInstanceToWorldDF(), bIsPositionTransform);

				case MCB_PeriodicWorld:
				case MCB_FirstPerson:
					IntermediaryBasis = MCB_TranslatedWorld;
					break;

				default:
					break; // use World as an intermediary base
			}
			break;

		case MCB_PeriodicWorld:
			switch (TransformDestBasis)
			{
				case MCB_TranslatedWorld:
					if (!PeriodicWorldTileSizeValue.IsValid())
					{
						return Em.Error(TEXT("Missing periodic world tile size"));
					}
					return Em.Add(InputValue, EmitPeriodicWorldPositionOrigin(Em, PeriodicWorldTileSizeValue));

				default:
					// else use MCB_TranslatedWorld as intermediary basis
					IntermediaryBasis = MCB_TranslatedWorld;
					break;
			}
			break;

		case MCB_FirstPerson:
			UE_MIR_UNREACHABLE(); // MCB_FirstPerson is not supported as a source basis. This should've been caught earlier in validation.

		default:
			UE_MIR_UNREACHABLE();
	}

	// Check intermediary basis so we don't have infinite recursion
	check(IntermediaryBasis != TransformSourceBasis);
	check(IntermediaryBasis != TransformDestBasis);

	// Use intermediary basis
	MIR::FValueRef IntermediaryBasisA = TransformVector(InputValue, TransformSourceBasis, IntermediaryBasis, bIsPositionTransform, PeriodicWorldTileSizeValue, FirstPersonInterpolationAlphaValue);
	MIR::FValueRef IntermediaryBasisB = TransformVector(IntermediaryBasisA, IntermediaryBasis, TransformDestBasis, bIsPositionTransform, PeriodicWorldTileSizeValue, FirstPersonInterpolationAlphaValue);

	return IntermediaryBasisB;
}

MIR::FValueRef FMaterialEmitter::TangentToWorld()
{
	static const FName Name(TEXT("TangentToWorld"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::GetPreViewTranslation()
{
	static const FName Name(TEXT("GetPreViewTranslation"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::GetLocalToWorldDF()
{
	static const FName Name(TEXT("GetLocalToWorldDF"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::GetWorldToLocalDF()
{
	static const FName Name(TEXT("GetWorldToLocalDF"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::GetWorldToLocal()
{
	static const FName Name(TEXT("GetWorldToLocal"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::TranslatedWorldToCameraView()
{
	static const FName Name(TEXT("TranslatedWorldToCameraView"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::TranslatedWorldToView()
{
	static const FName Name(TEXT("TranslatedWorldToView"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::CameraViewToTranslatedWorld()
{
	static const FName Name(TEXT("CameraViewToTranslatedWorld"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::ViewToTranslatedWorld()
{
	static const FName Name(TEXT("ViewToTranslatedWorld"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::WorldToParticle()
{
	static const FName Name(TEXT("WorldToParticle"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::GetWorldToParticle()
{
	static const FName Name(TEXT("GetWorldToParticle"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::ParticleToWorld()
{
	static const FName Name(TEXT("ParticleToWorld"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::GetParticleToWorld()
{
	static const FName Name(TEXT("GetParticleToWorld"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::GetWorldToInstance()
{
	static const FName Name(TEXT("GetWorldToInstance"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::GetWorldToInstanceDF()
{
	static const FName Name(TEXT("GetWorldToInstanceDF"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::GetInstanceToWorldDF()
{
	static const FName Name(TEXT("GetInstanceToWorldDF"));
	return ExternFromMaterialDecl(Name);
}

MIR::FValueRef FMaterialEmitter::GetInstanceToWorld()
{
	static const FName Name(TEXT("GetInstanceToWorld"));
	return ExternFromMaterialDecl(Name);
}

MIR::FType FMaterialEmitter::TypeFromMaterialValue(EMaterialValueType Type)
{
	switch (Type)
	{
		case MCT_TextureVirtual: return MaterialToMIR::VirtualTexture::GetType();
		case MCT_TextureMeshPaint: return MaterialToMIR::VirtualTexture::GetMeshPaintType();
		case MCT_MaterialCacheField: return MaterialToMIR::VirtualTexture::GetMaterialCacheFieldType();
		case MCT_MaterialAttributes: return GetMaterialAttributesType();
		case MCT_VoidStatement: return MIR::FType::MakeVoid();
		case MCT_Float: return MIR::FType::MakeFloatScalar(); // MCT_Float represents any scalar or vector, but GetMaterialTypeFromInputType() maps FunctionInput_Scalar to MCT_Float instead of MCT_Float1, so interpret it as a scalar here
		case MCT_Float1: return MIR::FType::MakeFloatScalar();
		case MCT_Float2: return MIR::FType::MakeFloatVector(2);
		case MCT_Float3: return MIR::FType::MakeFloatVector(3);
		case MCT_Float4: return MIR::FType::MakeFloatVector(4);
		case MCT_Texture2D: return MIR::FType::MakeTexture2D();
		case MCT_TextureCube: return MIR::FType::MakeTextureCube();
		case MCT_Texture2DArray: return MIR::FType::MakeTexture2DArray();
		case MCT_TextureCubeArray: return MIR::FType::MakeTextureCubeArray();
		case MCT_VolumeTexture: return MIR::FType::MakeTexture3D();
		case MCT_TextureExternal: return MIR::FType::MakeTextureExternal();
		case MCT_SparseVolumeTexture: return MIR::FType::MakeSparseVolumeTexture();
		case MCT_TextureCollection: return MIR::FType::MakeTextureCollection();
		// A toon profile id is a float. Only the parameter it is read from knows it is one.
		case MCT_ToonProfileId: return MIR::FType::MakeFloatScalar();
		case MCT_ShadingModel: return MIR::FType::MakeIntScalar();
		case MCT_StaticBool: return MIR::FType::MakeBoolScalar();
		case MCT_UInt1: return MIR::FType::MakeIntScalar();
		case MCT_UInt2: return MIR::FType::MakeIntVector(2);
		case MCT_UInt3: return MIR::FType::MakeIntVector(3);
		case MCT_UInt4: return MIR::FType::MakeIntVector(4);
		case MCT_Bool: return MIR::FType::MakeBoolScalar();
		case MCT_LWCScalar: return MIR::FType::MakeDoubleScalar();
		case MCT_LWCVector2: return MIR::FType::MakeDoubleVector(2);
		case MCT_LWCVector3: return MIR::FType::MakeDoubleVector(3);
		case MCT_LWCVector4: return MIR::FType::MakeDoubleVector(4);
		case MCT_Float3x3: return MIR::FType::MakeFloat(3, 3);
		case MCT_Float4x4: return MIR::FType::MakeFloat(4, 4);
		case MCT_LWCMatrix: return MIR::FType::MakeDouble(4, 4);
		case MCT_Substrate: return GetSubstrateDataType();
		default: UE_MIR_UNREACHABLE();
	}
}

// Module user data mapping each material aggregate to the MIR aggregate declared for it.
struct FMaterialAggregateDeclarations
{
	TMap<const UMaterialAggregate*, const MIR::FAggregate*> Aggregates;

	// Aggregates whose declaration is in progress, used to detect cycles through nested aggregates.
	TSet<const UMaterialAggregate*> InProgress;

	// The MaterialAttributes aggregate, also in Aggregates, kept apart for fast access.
	const MIR::FAggregate* MaterialAttributes = nullptr;
};

static MIR::EAggregateAttributeFlags GetAggregateAttributePrecisionFlags(EMaterialAttributePrecision Precision)
{
	switch (Precision)
	{
		case EMaterialAttributePrecision::Half: return MIR::EAggregateAttributeFlags::HalfPrecision;
		case EMaterialAttributePrecision::Full: return MIR::EAggregateAttributeFlags::FullPrecision;
		default: return MIR::EAggregateAttributeFlags::None;
	}
}

// Returns the MIR flags of the attribute at AttributeIndex of the given material aggregate.
static MIR::EAggregateAttributeFlags GetAggregateAttributeFlags(const UMaterialAggregate* Aggregate, int32 AttributeIndex)
{
	MIR::EAggregateAttributeFlags Flags = GetAggregateAttributePrecisionFlags(Aggregate->Attributes[AttributeIndex].Precision);
	if (Aggregate == MaterialAttributesAggregate::Get())
	{
		switch (MaterialAttributesAggregate::AttributeIndexToMaterialProperty(AttributeIndex))
		{
			// The material template performs side effects between evaluating Normal and the other outputs (the
			// Parameters.WorldNormal write and the Substrate tree reset) that later attributes read back through externs
			// such as PixelNormalWS. Branching Normal on its own lets it be evaluated first.
			case MP_Normal:
				Flags |= MIR::EAggregateAttributeFlags::BranchSeparately;
				break;

			// Custom outputs are only emitted when assigned, so they have no default.
			case MP_CustomOutput:
				Flags |= MIR::EAggregateAttributeFlags::Optional;
				break;

			default:
				break;
		}
	}
	return Flags;
}

// Returns the MIR type of an attribute of the given material aggregate. Returns poison and sets OutError if the
// attribute references a missing or cyclic nested aggregate.
static MIR::FType GetAggregateAttributeType(FMaterialEmitter& Em, const UMaterialAggregate* Aggregate, const FMaterialAggregateAttribute& Attribute, MIR::FValueRef& OutError)
{
	switch (Attribute.Type)
	{
		case EMaterialAggregateAttributeType::Bool1: return MIR::FType::MakeBoolScalar();
		case EMaterialAggregateAttributeType::Bool2: return MIR::FType::MakeBoolVector(2);
		case EMaterialAggregateAttributeType::Bool3: return MIR::FType::MakeBoolVector(3);
		case EMaterialAggregateAttributeType::Bool4: return MIR::FType::MakeBoolVector(4);
		case EMaterialAggregateAttributeType::UInt1: return MIR::FType::MakeIntScalar();
		case EMaterialAggregateAttributeType::UInt2: return MIR::FType::MakeIntVector(2);
		case EMaterialAggregateAttributeType::UInt3: return MIR::FType::MakeIntVector(3);
		case EMaterialAggregateAttributeType::UInt4: return MIR::FType::MakeIntVector(4);
		case EMaterialAggregateAttributeType::Float1: return MIR::FType::MakeFloatScalar();
		case EMaterialAggregateAttributeType::Float2: return MIR::FType::MakeFloatVector(2);
		case EMaterialAggregateAttributeType::Float3: return MIR::FType::MakeFloatVector(3);
		case EMaterialAggregateAttributeType::Float4: return MIR::FType::MakeFloatVector(4);
		case EMaterialAggregateAttributeType::MaterialAttributes: return Em.GetMaterialAttributesType();
		case EMaterialAggregateAttributeType::SubstrateData: return GetSubstrateDataType();
		case EMaterialAggregateAttributeType::Aggregate:
		{
			if (!Attribute.Aggregate)
			{
				OutError = Em.Errorf(TEXT("Material aggregate '%s' attribute '%s' references a missing aggregate."), *Aggregate->GetName(), *Attribute.Name.ToString());
				return MIR::FType::MakePoison();
			}

			const MIR::FAggregate* Nested = Em.DeclareMaterialAggregate(Attribute.Aggregate, OutError);
			return Nested ? MIR::FType::MakeAggregate(Nested) : MIR::FType::MakePoison();
		}
		default: UE_MIR_UNREACHABLE();
	}
}

// Creates the MIR aggregate of a material aggregate and its attributes in the module user data, declaring the nested
// aggregates its attributes reference. Returns null and sets OutError if an attribute references a missing or cyclic
// nested aggregate.
static const MIR::FAggregate* CreateMaterialAggregateDeclaration(FMaterialEmitter& Em, const UMaterialAggregate* Aggregate, MIR::FAggregateConstructor Constructor, MIR::FValueRef& OutError)
{
	TArrayView<MIR::FAggregateAttribute> Attributes = Em.ModuleUserData().NewArray<MIR::FAggregateAttribute>(Aggregate->Attributes.Num());
	for (int32 i = 0; i < Attributes.Num(); ++i)
	{
		const FMaterialAggregateAttribute& Attribute = Aggregate->Attributes[i];
		const MIR::FType Type = GetAggregateAttributeType(Em, Aggregate, Attribute, OutError);
		if (Type.IsPoison())
		{
			return nullptr;
		}

		Attributes[i] = {
			.Name = Attribute.Name,
			.Type = Type,
			.DefaultValue = Attribute.DefaultValue,
			.Flags = GetAggregateAttributeFlags(Aggregate, i),
		};
	}

	return Em.ModuleUserData().New<MIR::FAggregate>(MIR::FAggregate::Declare(Aggregate->GetFName(), Attributes, Constructor));
}

// Records Declared as the MIR equivalent of the given material aggregate in the module user data.
static const MIR::FAggregate* RecordMaterialAggregate(FMaterialEmitter& Em, const UMaterialAggregate* Aggregate, const MIR::FAggregate& Declared)
{
	Declared.Validate();
	Em.ModuleUserData().GetOrSetNew<FMaterialAggregateDeclarations>().Aggregates.Add(Aggregate, &Declared);
	return &Declared;
}

// Returns the MIR aggregate previously declared for the given material aggregate, or null.
static const MIR::FAggregate* FindDeclaredMaterialAggregate(FMaterialEmitter& Em, const UMaterialAggregate* Aggregate)
{
	return Em.ModuleUserData().GetOrSetNew<FMaterialAggregateDeclarations>().Aggregates.FindRef(Aggregate);
}

const MIR::FAggregate* FMaterialEmitter::DeclareMaterialAggregate(const UMaterialAggregate* Aggregate, MIR::FValueRef& OutError, MIR::FAggregateConstructor Constructor)
{
	check(Aggregate);
	if (const MIR::FAggregate* Declared = FindDeclaredMaterialAggregate(*this, Aggregate))
	{
		return Declared;
	}

	checkf(Aggregate != MaterialAttributesAggregate::Get(), TEXT("The MaterialAttributes aggregate must be declared with DeclareMaterialAttributesAggregate() before it is used."));

	// Loaded aggregates have their cycles cleared, but aggregates edited without PostEditChangeProperty (e.g. from
	// scripts) may still be cyclic. Fail rather than recurse forever.
	bool bAlreadyInProgress = false;
	ModuleUserData().GetOrSetNew<FMaterialAggregateDeclarations>().InProgress.Add(Aggregate, &bAlreadyInProgress);
	if (bAlreadyInProgress)
	{
		OutError = Errorf(TEXT("Material aggregate '%s' references itself through its nested aggregates."), *Aggregate->GetName());
		return nullptr;
	}

	const MIR::FAggregate* Declared = CreateMaterialAggregateDeclaration(*this, Aggregate, Constructor ? Constructor : &ConstructSubstrateAggregateAttribute, OutError);
	ModuleUserData().GetOrSetNew<FMaterialAggregateDeclarations>().InProgress.Remove(Aggregate);
	return Declared ? RecordMaterialAggregate(*this, Aggregate, *Declared) : nullptr;
}

// Emits the value of a MaterialAttributes attribute left unassigned. A few properties have legacy defaults that don't
// follow from the attribute type.
static MIR::FValueRef ConstructMaterialAttribute(MIR::FEmitter& InEm, const MIR::FAggregate& Aggregate, int32 AttributeIndex)
{
	// The MaterialAttributes aggregate is only declared on material emitters.
	FMaterialEmitter& Em = static_cast<FMaterialEmitter&>(InEm);
	const UMaterial* Material = Em.GetBaseMaterial();
	const bool bIsTangentSpaceNormal = Em.GetMaterialDomain() == MD_DeferredDecal || Material->bTangentSpaceNormal;

	static const FName NAME_VertexNormal = TEXT("VertexNormal");
	static const FName NAME_VertexTangent = TEXT("VertexTangent");
	const EMaterialProperty Property = MaterialAttributesAggregate::AttributeIndexToMaterialProperty(AttributeIndex);

	// Texture coordinates default to a pass-through of the vertex texture coordinates, not to a zero value (see FMaterialAttributeDefinition::CompileDefaultValue)
	if ((Property >= MP_CustomizedUVs0) && (Property <= MP_LastCustomizedUVs))
	{
		return Em.TexCoord(Property - MP_CustomizedUVs0);
	}

	switch (Property)
	{
		case MP_Normal:
			return bIsTangentSpaceNormal
				? Em.ConstantFloat3({ 0.0f, 0.f, 1.f })
				: Em.ExternFromMaterialDecl(NAME_VertexNormal);

		case MP_Tangent:
			return bIsTangentSpaceNormal
				? Em.ConstantFloat3({ 1.0f, 0.f, 0.f })
				: Em.ExternFromMaterialDecl(NAME_VertexTangent);

		case MP_ShadingModel:
			return Em.ConstantInt((MIR::TInteger)Em.GetMaterialInterface()->GetShadingModels().GetFirstShadingModel());

		case MP_Displacement:
			// Initialize with an out-of-range sentinel (-1) rather than the registered pin default (0.5), so an unconnected
			// pin is distinguishable from a legitimately authored value in [0,1] during usage detection.
			return Em.ConstantFloat(-1.0f);

		case MP_SubsurfaceColor:
			return Em.SubsurfaceColorDefault();

		default:
			return ConstructSubstrateAggregateAttribute(Em, Aggregate, AttributeIndex);
	}
}

const MIR::FAggregate* FMaterialEmitter::DeclareMaterialAttributesAggregate()
{
	const UMaterialAggregate* MaterialAttributes = MaterialAttributesAggregate::Get();
	checkf(!FindDeclaredMaterialAggregate(*this, MaterialAttributes), TEXT("The MaterialAttributes aggregate is already declared."));

	MIR::FValueRef Error;
	const MIR::FAggregate* Created = CreateMaterialAggregateDeclaration(*this, MaterialAttributes, &ConstructMaterialAttribute, Error);
	check(Created);

	const MIR::FAggregate* Declared = RecordMaterialAggregate(*this, MaterialAttributes, *Created);
	ModuleUserData().GetOrSetNew<FMaterialAggregateDeclarations>().MaterialAttributes = Declared;
	return Declared;
}

static const MIR::FAggregate* FindMaterialAttributesAggregate(const MIR::FUserData& ModuleUserData)
{
	const FMaterialAggregateDeclarations* Declarations = ModuleUserData.Get<FMaterialAggregateDeclarations>();
	checkf(Declarations && Declarations->MaterialAttributes, TEXT("The MaterialAttributes aggregate must be declared with DeclareMaterialAttributesAggregate() before it is used."));
	return Declarations->MaterialAttributes;
}

const MIR::FAggregate* FMaterialEmitter::GetMaterialAttributesAggregate()
{
	return FindMaterialAttributesAggregate(ModuleUserData());
}

const MIR::FAggregate* FMaterialEmitter::GetMaterialAttributesAggregate(const MIR::FModule& Module)
{
	return FindMaterialAttributesAggregate(Module.UserData());
}

MIR::FType FMaterialEmitter::GetMaterialAttributesType()
{
	return MIR::FType::MakeAggregate(GetMaterialAttributesAggregate());
}

bool FMaterialEmitter::IsMaterialAttributes(MIR::FType Type)
{
	return Type.AsAggregate() == GetMaterialAttributesAggregate();
}

MIR::FValueRef FMaterialEmitter::DefaultMaterialAttributes()
{
	return Aggregate(GetMaterialAttributesAggregate());
}

static EMaterialShaderFrequency MapToMaterialShaderFrequencyOrAny(MIR::EStage Stage)
{
	switch (Stage)
	{
		case MIR::Stage_Vertex: 	return EMaterialShaderFrequency::Vertex;
		case MIR::Stage_Pixel: 		return EMaterialShaderFrequency::Pixel;
		case MIR::Stage_Compute: 	return EMaterialShaderFrequency::Compute;
	}
	return EMaterialShaderFrequency::Any;
}

// Emits a zero-argument material declaration implemented by a feature module, or returns null when unhandled.
static MIR::FValueRef TryEmitFeatureOwnedExternFromMaterialDecl(FMaterialEmitter& Em, FName Name)
{
	if (MIR::FValueRef Value = Em.TryEmitBakeReplacement(Name))
	{
		return Value;
	}

	const FMaterialExternalCodeDeclaration* Declaration = MaterialExternalCodeRegistry::Get().FindExternalCode(Name);
	if (Declaration && Declaration->GetReturnTypeValue() == MCT_TextureMeshPaint)
	{
		return MaterialToMIR::VirtualTexture::EmitMeshPaintTexture(Em);
	}
	return {};
}

MIR::FValueRef FMaterialEmitter::ExternFromMaterialDecl(FName ExternName, TConstArrayView<MIR::FValueRef> Arguments)
{
	if (Arguments.IsEmpty())
	{
		if (MIR::FValueRef Value = TryEmitFeatureOwnedExternFromMaterialDecl(*this, ExternName))
		{
			return Value;
		}
	}

	// Extern definition that uses an FMaterialExternalCodeDeclaration declaration as defined in the file
	// BaseMaterialExpressions.ini.
	struct FExternFromMaterialDecl
	{
		// Name of the referenced external code declaration.
		FName Name;

		// Pointer to the resolved declaration with the given name, if any.
		// Note: If the given name does not map to any existing declaration, this will be null.
		const FMaterialExternalCodeDeclaration* Declaration;

		// The MIR type of the declaration return value.
		MIR::FType ReturnType{};

		// Resolves the declaration with the given name. A name that does not map to any declaration is reported as an
		// error when the extern is analyzed.
		FExternFromMaterialDecl(FMaterialEmitter& InEm, FName InName)
			: Name{ InName }
			, Declaration{ MaterialExternalCodeRegistry::Get().FindExternalCode(InName) }
		{
			if (Declaration)
			{
				ReturnType = InEm.TypeFromMaterialValue(Declaration->GetReturnTypeValue());
			}
		}

		// Implementation of the MIR::CExternDefinition concept.
		MIR::FExternInfo GetInfo() const
		{
			MIR::FExternInfo Info = { .Name = TEXTVIEW("ExternFromMaterialDecl") };
			if (Declaration)
			{
				Info.Type             = ReturnType;
				Info.DifferentialType = Info.Type;
				// Use ForceInline because the ReturnType does not describe these declarations precisely enough to assume that we can declare a local of the type.
				Info.Flags            = Declaration->bIsInlined ? MIR::EExternFlags::ForceInline : MIR::EExternFlags::None;
				Info.Flags           |= Declaration->bIsPure ? MIR::EExternFlags::Pure : MIR::EExternFlags::None;
				Info.EstimatedTextureSamples = Declaration->EstimatedTextureSamples;

				switch (Declaration->Derivative)
				{
					case EDerivativeStatus::NotAware:
					case EDerivativeStatus::NotValid:
						Info.Flags |= MIR::EExternFlags::NoDifferentials;
						break;
					case EDerivativeStatus::Zero:
						Info.Flags |= MIR::EExternFlags::ZeroDifferentials;
						break;
					case EDerivativeStatus::Valid:
						break;
				}
			}
			return Info;
		}

		void Analyze(MIR::FExternAnalysisContext& Context)
		{
			FMaterialModuleData& ModuleData = FMaterialModuleData::Get(*Context.Module);
			if (!Declaration)
			{
				Context.Errorf(TEXT("Internal error: Could not find external code declaration '%s'."), *Name.ToString());
				return;
			}

			if (Context.Extern_Internal)
			{
				switch (Declaration->Precision)
				{
					case EMaterialAttributePrecision::Half:
						Context.Extern_Internal->PrecisionFlags |= MIR::EPrecisionFlags::HalfRequested;
						break;
					case EMaterialAttributePrecision::Full:
						Context.Extern_Internal->PrecisionFlags |= MIR::EPrecisionFlags::FullRequested;
						break;
					default:
						break;
				}
			}

			// Validate this external code can be used for the current material domain. Empty list implies no  restriction on material domains.
			if (!Declaration->Domains.IsEmpty() && Declaration->Domains.Find(ModuleData.MaterialDomain) == INDEX_NONE)
			{
				FString ErrorMessage;
				ErrorMessage.Appendf(TEXT("External code '%s' (asset: %s) is only available in the following material domains: "), *Declaration->Name.ToString(), *ModuleData.MaterialInterface->GetOutermost()->GetFName().ToString());
				for (int32 i = 0; i < Declaration->Domains.Num(); ++i)
				{
					if (i > 0)
					{
						ErrorMessage.Append(TEXT(", "));
					}
					ErrorMessage.Append(MaterialDomainString(Declaration->Domains[i]));
				}
				Context.Error(ErrorMessage);
			}

			// Cast from material feature level enum to RHI feature level enum
			ERHIFeatureLevel::Type MinimumFeatureLevel = (ERHIFeatureLevel::Type)Declaration->MinimumFeatureLevel;
			if (ModuleData.FeatureLevel < MinimumFeatureLevel)
			{
				FString FeatureLevelName;
				FString MinimumFeatureLevelName;
				GetFeatureLevelName(ModuleData.FeatureLevel, FeatureLevelName);
				GetFeatureLevelName(MinimumFeatureLevel, MinimumFeatureLevelName);

				Context.Errorf(TEXT("Node %s requires feature level %s.  Current feature level is %s."), *Name.ToString(), *MinimumFeatureLevelName, *FeatureLevelName);
			}
		}

		void AnalyzeInStage(MIR::FExternAnalysisContext& Context, MIR::EStage Stage)
		{
			if (!Declaration)
			{
				return;
			}

			const EMaterialShaderFrequency ShaderFrequency = MapToMaterialShaderFrequencyOrAny(Stage);
			if ((Declaration->ShaderFrequency & ShaderFrequency) == EMaterialShaderFrequency::None)
			{
				Context.Errorf(TEXT("External code declaration '%s' is not valid in the %s stage."), *Name.ToString(), MIR::LexToString(Stage));
				return;
			}

			for (const FMaterialExternalCodeEnvironmentDefine& EnvironmentDefine : Declaration->EnvironmentDefines)
			{
				if ((int32)(EnvironmentDefine.ShaderFrequency & ShaderFrequency) != 0 && EnvironmentDefine.Name.IsValid())
				{
					FMaterialModuleData::Get(*Context.Module).EnvironmentDefines.Add(EnvironmentDefine.Name);
				}
			}
		}

		void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
		{
			check(Declaration); // This should have been catched by Analyze()
			switch (Printer.Differential)
			{
				case MIR::EExternDifferential::None:        Printer << *Declaration->Definition; break;
				case MIR::EExternDifferential::ScreenSpaceX: Printer << *Declaration->DefinitionDDX; break;
				case MIR::EExternDifferential::ScreenSpaceY: Printer << *Declaration->DefinitionDDY; break;
			}
		}

		void EmitDebugInfo(FString& Out) const
		{
			Out.Appendf(TEXT("Name=\"%s\""), *Name.ToString());
		}

		void CopyTo(FExternFromMaterialDecl& Other) const
		{
			Other.Name = Name;
			Other.Declaration = Declaration;
			Other.ReturnType = ReturnType;
		}
	};

	// Extern() takes its arguments as a parameter pack.
	static_assert(MaxExternFromMaterialDeclArguments == 4);
	const FExternFromMaterialDecl Definition(*this, ExternName);
	switch (Arguments.Num())
	{
		case 0: return Extern(Definition);
		case 1: return Extern(Definition, Arguments[0]);
		case 2: return Extern(Definition, Arguments[0], Arguments[1]);
		case 3: return Extern(Definition, Arguments[0], Arguments[1], Arguments[2]);
		case 4: return Extern(Definition, Arguments[0], Arguments[1], Arguments[2], Arguments[3]);
		default:
			checkf(false, TEXT("Extern '%s' passed %d arguments, at most %d are supported."), *ExternName.ToString(), Arguments.Num(), MaxExternFromMaterialDeclArguments);
			return {};
	}
}

bool FMaterialEmitter::IsLightmassExport() const
{
	return ModuleParams->ShaderMapId && EMaterialShaderMapUsage::IsLightmassExport(ModuleParams->ShaderMapId->Usage);
}

bool FMaterialEmitter::IsMaterialExport() const
{
	return ModuleParams->ShaderMapId && EMaterialShaderMapUsage::IsMaterialExport(ModuleParams->ShaderMapId->Usage);
}

MIR::FValueRef FMaterialEmitter::TryEmitBakeReplacement(FName Name)
{
	struct FBakeConstant
	{
		int32 NumComponents;
		FVector4f Value;
	};

	// Particle data does not exist when rendering a material for a bake or for Lightmass.
	static const TMap<FName, FBakeConstant> ParticleConstants =
	{
		{ FName("ParticleRelativeTime"),	{ 1, FVector4f(0.0f, 0.0f, 0.0f, 0.0f) } },
		{ FName("ParticleMotionBlurFade"),	{ 1, FVector4f(1.0f, 0.0f, 0.0f, 0.0f) } },
		{ FName("ParticleRandom"),			{ 1, FVector4f(0.0f, 0.0f, 0.0f, 0.0f) } },
		{ FName("ParticleDirection"),		{ 3, FVector4f(0.0f, 0.0f, 0.0f, 0.0f) } },
		{ FName("ParticleSpeed"),			{ 1, FVector4f(0.0f, 0.0f, 0.0f, 0.0f) } },
		{ FName("ParticleSize"),			{ 2, FVector4f(0.0f, 0.0f, 0.0f, 0.0f) } },
		{ FName("ParticleSpriteRotation"),	{ 2, FVector4f(0.0f, 0.0f, 0.0f, 0.0f) } },
	};

	// Nor do view, light, object or vertex data for Lightmass.
	static const TMap<FName, FBakeConstant> LightmassConstants =
	{
		{ FName("CameraVector"),				{ 3, FVector4f(0.0f, 0.0f, 1.0f, 0.0f) } },
		{ FName("ReflectionVector"),			{ 3, FVector4f(0.0f, 0.0f, -1.0f, 0.0f) } },
		{ FName("LightVector"),					{ 3, FVector4f(1.0f, 0.0f, 0.0f, 0.0f) } },
		{ FName("ObjectRadius"),				{ 1, FVector4f(500.0f, 0.0f, 0.0f, 0.0f) } },
		{ FName("ObjectBounds"),				{ 3, FVector4f(0.0f, 0.0f, 0.0f, 0.0f) } },
		{ FName("PreSkinnedLocalBoundsHalf"),	{ 3, FVector4f(0.0f, 0.0f, 0.0f, 0.0f) } },
		{ FName("PreSkinnedLocalBoundsFull"),	{ 3, FVector4f(0.0f, 0.0f, 0.0f, 0.0f) } },
		{ FName("PreSkinnedLocalBoundsMin"),	{ 3, FVector4f(0.0f, 0.0f, 0.0f, 0.0f) } },
		{ FName("PreSkinnedLocalBoundsMax"),	{ 3, FVector4f(0.0f, 0.0f, 0.0f, 0.0f) } },
		{ FName("PreSkinnedPosition"),			{ 3, FVector4f(0.0f, 0.0f, 0.0f, 0.0f) } },
		{ FName("PreSkinnedNormal"),			{ 3, FVector4f(0.0f, 0.0f, 1.0f, 0.0f) } },
		{ FName("VertexColor"),					{ 4, FVector4f(1.0f, 1.0f, 1.0f, 1.0f) } },
		{ FName("DecalColor"),					{ 4, FVector4f(1.0f, 1.0f, 1.0f, 1.0f) } },
		{ FName("DecalLifetimeOpacity"),		{ 1, FVector4f(0.0f, 0.0f, 0.0f, 0.0f) } },
	};

	const bool bIsLightmassExport = IsLightmassExport();
	if (!bIsLightmassExport && !IsMaterialExport())
	{
		return {};
	}

	const FBakeConstant* Constant = ParticleConstants.Find(Name);
	if (!Constant && bIsLightmassExport)
	{
		Constant = LightmassConstants.Find(Name);
	}
	if (Constant)
	{
		switch (Constant->NumComponents)
		{
			case 1:		return ConstantFloat(Constant->Value.X);
			case 2:		return ConstantFloat2({ Constant->Value.X, Constant->Value.Y });
			case 3:		return ConstantFloat3({ Constant->Value.X, Constant->Value.Y, Constant->Value.Z });
			default:	return ConstantFloat4(Constant->Value);
		}
	}

	// A material bake renders the mesh flattened on its UV layout, so it looks at each texel along the vertex normal.
	static const FName NAME_CameraVector("CameraVector");
	static const FName NAME_ReflectionVector("ReflectionVector");
	if (!bIsLightmassExport && (Name == NAME_CameraVector || Name == NAME_ReflectionVector))
	{
		return VertexNormal();
	}
	return {};
}

// Material bakes pass the local position of the baked mesh in texture coordinates 6 and 7, see FHLSLMaterialTranslator::MaterialBakingWorldPosition.
static MIR::FValueRef MaterialBakingWorldPosition(FMaterialEmitter& Em)
{
	MIR::FValueRef LocalPosition = Em.Vector3(Em.TexCoord(6), Em.Subscript(Em.TexCoord(7), 0));
	return Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Double3, TEXT("TransformLocalPositionTo<PREV>World(Parameters, $0)") }, LocalPosition);
}

EMaterialValueType FMaterialEmitter::MaterialValueTypeFromMIRType(MIR::FType Type)
{
	using namespace MIR;
	if (IsSubstrateData(Type))
	{
		return MCT_Substrate;
	}
	if (Type.IsUserType())
	{
		return MaterialToMIR::VirtualTexture::GetMaterialValueType(Type);
	}

	switch (Type.GetKind())
	{
		case ETypeKind::Void:					return MCT_VoidStatement;
		case ETypeKind::Texture2D:				return MCT_Texture2D;
		case ETypeKind::TextureCube:			return MCT_TextureCube;
		case ETypeKind::Texture2DArray:			return MCT_Texture2DArray;
		case ETypeKind::TextureCubeArray:		return MCT_TextureCubeArray;
		case ETypeKind::Texture3D:				return MCT_VolumeTexture;
		case ETypeKind::TextureExternal:		return MCT_TextureExternal;
		case ETypeKind::SparseVolumeTexture:	return MCT_SparseVolumeTexture;
		case ETypeKind::TextureCollection:		return MCT_TextureCollection;
		case ETypeKind::Aggregate:				return MCT_MaterialAttributes;
		case ETypeKind::Primitive:
		{
			const FPrimitive& P = Type.GetPrimitive();
			// Scalars and row vectors.
			if (P.NumRows == 1)
			{
				switch (P.ScalarKind)
				{
					case EScalarKind::Boolean:
						if (P.NumColumns == 1) { return MCT_Bool; }
						break;
					case EScalarKind::Integer:
						if (P.NumColumns == 1) { return MCT_UInt1; }
						if (P.NumColumns == 2) { return MCT_UInt2; }
						if (P.NumColumns == 3) { return MCT_UInt3; }
						if (P.NumColumns == 4) { return MCT_UInt4; }
						break;
					case EScalarKind::Float:
						if (P.NumColumns == 1) { return MCT_Float1; }
						if (P.NumColumns == 2) { return MCT_Float2; }
						if (P.NumColumns == 3) { return MCT_Float3; }
						if (P.NumColumns == 4) { return MCT_Float4; }
						break;
					case EScalarKind::Double:
						if (P.NumColumns == 1) { return MCT_LWCScalar; }
						if (P.NumColumns == 2) { return MCT_LWCVector2; }
						if (P.NumColumns == 3) { return MCT_LWCVector3; }
						if (P.NumColumns == 4) { return MCT_LWCVector4; }
						break;
				}
				break;
			}
			// Matrices.
			if (P.NumRows == 3 && P.NumColumns == 3 && P.ScalarKind == EScalarKind::Float) { return MCT_Float3x3; }
			if (P.NumRows == 4 && P.NumColumns == 4)
			{
				if (P.ScalarKind == EScalarKind::Float) { return MCT_Float4x4; }
				if (P.ScalarKind == EScalarKind::Double) { return MCT_LWCMatrix; }
			}
			break;
		}
		default:
			break;
	}
	return MCT_Unknown;
}

EMaterialValueType FMaterialEmitter::GetTextureMaterialValueType(const UObject* TextureObject)
{
	return MaterialToMIR::VirtualTexture::GetTextureMaterialValueType(TextureObject);
}

MIR::FValueRef FMaterialEmitter::GetTextureUniformValue(MIR::FValueRef Value)
{
	if (Value && MaterialToMIR::VirtualTexture::IsType(Value->Type))
	{
		return MaterialToMIR::VirtualTexture::GetTextureUniformValue(Value);
	}
	return Value;
}

MIR::FValueRef FMaterialEmitter::EmitTextureUniformValue(MIR::FValueRef Value)
{
	if (Value && MaterialToMIR::VirtualTexture::IsType(Value->Type))
	{
		return MaterialToMIR::VirtualTexture::GetTextureUniformValue(*this, Value);
	}
	return Value;
}

UObject* FMaterialEmitter::GetTextureObject(MIR::FValueRef Value)
{
	MIR::FValueRef Uniform = FMaterialEmitter::GetTextureUniformValue(Value);
	return Uniform ? Uniform->GetTextureObject() : nullptr;
}

int32 FMaterialEmitter::GetTextureReferenceIndex(const MIR::FModule& Module, const MIR::FValue* Value)
{
	if (Value && MaterialToMIR::VirtualTexture::IsType(Value->Type))
	{
		return MaterialToMIR::VirtualTexture::GetTextureReferenceIndex(Module, Value);
	}
	UObject* TextureObject = Value ? Value->GetTextureObject() : nullptr;
	return TextureObject ? FMaterialModuleData::Get(Module).FindTextureIndex(TextureObject) : INDEX_NONE;
}

MIR::FValueRef FMaterialEmitter::TextureUniform(FName Name, UTexture* Texture, EMaterialSamplerType SamplerType)
{
	check(Texture);
	const EMaterialValueType MaterialType = Texture->GetMaterialType();
	if (MaterialType == MCT_TextureVirtual)
	{
		return MaterialToMIR::VirtualTexture::EmitTextureUniform(*this, Name, Texture, SamplerType);
	}
	return TextureUniform(Name, Texture, TypeFromMaterialValue(MaterialType), SamplerType);
}

static EMaterialSamplerType DemoteRegularTextureSamplerType(EMaterialSamplerType SamplerType)
{
	switch (SamplerType)
	{
		case SAMPLERTYPE_VirtualColor: return SAMPLERTYPE_Color;
		case SAMPLERTYPE_VirtualGrayscale: return SAMPLERTYPE_Grayscale;
		case SAMPLERTYPE_VirtualAlpha: return SAMPLERTYPE_Alpha;
		case SAMPLERTYPE_VirtualNormal: return SAMPLERTYPE_Normal;
		case SAMPLERTYPE_VirtualMasks: return SAMPLERTYPE_Masks;
		case SAMPLERTYPE_VirtualLinearColor: return SAMPLERTYPE_LinearColor;
		case SAMPLERTYPE_VirtualLinearGrayscale: return SAMPLERTYPE_LinearGrayscale;
		default: return SamplerType;
	}
}

static MIR::FTextureSampleAttributes GetRegularTextureSampleAttributes(const FMaterialEmitter& Em, MIR::FValueRef Texture, const MIR::FTextureSampleAttributes& Attributes)
{
	MIR::FTextureSampleAttributes Result = Attributes;
	if (Result.SamplerType == SAMPLERTYPE_MAX)
	{
		Result.SamplerType = Em.GetTextureSamplerType(Texture);
	}
	Result.SamplerType = DemoteRegularTextureSamplerType(Result.SamplerType);
	return Result;
}

MIR::FValueRef FMaterialEmitter::TextureGather(MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::ETextureReadMode GatherMode, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	if (!Texture || !TexCoord)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Check(Texture, TexCoord))
	{
		return ErrorValue;
	}
	if (MaterialToMIR::VirtualTexture::IsType(Texture->Type))
	{
		return MaterialToMIR::VirtualTexture::EmitTextureGather(*this, Texture, TexCoord, GatherMode, Attributes, bEnableFeedback);
	}
	return MIR::FEmitter::TextureGather(Texture, TexCoord, GatherMode, GetRegularTextureSampleAttributes(*this, Texture, Attributes));
}

MIR::FValueRef FMaterialEmitter::TextureSample(MIR::FValueRef Texture, MIR::FValueRef TexCoord, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	if (!Texture || !TexCoord)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Check(Texture, TexCoord))
	{
		return ErrorValue;
	}
	if (MaterialToMIR::VirtualTexture::IsType(Texture->Type))
	{
		return MaterialToMIR::VirtualTexture::EmitTextureSample(*this, Texture, TexCoord, bAutomaticViewMipBias, Attributes, bEnableFeedback);
	}
	return MIR::FEmitter::TextureSample(Texture, TexCoord, bAutomaticViewMipBias, GetRegularTextureSampleAttributes(*this, Texture, Attributes));
}

MIR::FValueRef FMaterialEmitter::TextureSampleLevel(MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef MipLevel, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	if (!Texture || !TexCoord || !MipLevel)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Check(Texture, TexCoord, MipLevel))
	{
		return ErrorValue;
	}
	if (MaterialToMIR::VirtualTexture::IsType(Texture->Type))
	{
		return MaterialToMIR::VirtualTexture::EmitTextureSampleLevel(*this, Texture, TexCoord, MipLevel, bAutomaticViewMipBias, Attributes, bEnableFeedback);
	}
	return MIR::FEmitter::TextureSampleLevel(Texture, TexCoord, MipLevel, bAutomaticViewMipBias, GetRegularTextureSampleAttributes(*this, Texture, Attributes));
}

MIR::FValueRef FMaterialEmitter::TextureSampleBias(MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef MipBias, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	if (!Texture || !TexCoord || !MipBias)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Check(Texture, TexCoord, MipBias))
	{
		return ErrorValue;
	}
	if (MaterialToMIR::VirtualTexture::IsType(Texture->Type))
	{
		return MaterialToMIR::VirtualTexture::EmitTextureSampleBias(*this, Texture, TexCoord, MipBias, bAutomaticViewMipBias, Attributes, bEnableFeedback);
	}
	return MIR::FEmitter::TextureSampleBias(Texture, TexCoord, MipBias, bAutomaticViewMipBias, GetRegularTextureSampleAttributes(*this, Texture, Attributes));
}

MIR::FValueRef FMaterialEmitter::TextureSampleGrad(MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef TexCoordDdx, MIR::FValueRef TexCoordDdy, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	if (!Texture || !TexCoord || !TexCoordDdx || !TexCoordDdy)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Check(Texture, TexCoord, TexCoordDdx, TexCoordDdy))
	{
		return ErrorValue;
	}
	if (MaterialToMIR::VirtualTexture::IsType(Texture->Type))
	{
		return MaterialToMIR::VirtualTexture::EmitTextureSampleGrad(*this, Texture, TexCoord, TexCoordDdx, TexCoordDdy, bAutomaticViewMipBias, Attributes, bEnableFeedback);
	}
	return MIR::FEmitter::TextureSampleGrad(Texture, TexCoord, TexCoordDdx, TexCoordDdy, bAutomaticViewMipBias, GetRegularTextureSampleAttributes(*this, Texture, Attributes));
}

MIR::FValueRef FMaterialEmitter::CustomHLSLTextureInput(MIR::FValueRef Value)
{
	return MaterialToMIR::VirtualTexture::EmitCustomHLSLTextureInput(*this, Value);
}

MIR::FValueRef FMaterialEmitter::TextureCollection(FName Name, UTextureCollection* TextureCollection)
{
	if (TextureCollection && TextureCollection->IsVirtualCollection())
	{
		return MaterialToMIR::VirtualTexture::EmitTextureCollection(*this, Name, TextureCollection);
	}
	return EmitTextureCollectionUniform(Name, TextureCollection, MIR::FType::MakeTextureCollection());
}

MIR::FValueRef FMaterialEmitter::TextureFromCollection(MIR::FValueRef Collection, MIR::FValueRef Index, MIR::FType MemberType)
{
	if (!Collection || !Index)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Check(Collection, Index))
	{
		return ErrorValue;
	}
	if (MaterialToMIR::VirtualTexture::IsCollectionType(Collection->Type))
	{
		return MaterialToMIR::VirtualTexture::EmitTextureFromCollection(*this, Collection, Index, MemberType);
	}
	return MIR::FEmitter::TextureFromCollection(Collection, Index, MemberType);
}

MIR::FValueRef FMaterialEmitter::TextureCollectionCount(MIR::FValueRef Collection)
{
	if (Collection && MaterialToMIR::VirtualTexture::IsCollectionType(Collection->Type))
	{
		return MaterialToMIR::VirtualTexture::EmitTextureCollectionCount(*this, Collection);
	}
	return MIR::FEmitter::TextureCollectionCount(Collection);
}

MIR::FValueRef FMaterialEmitter::TexCoord(int32 Index)
{
	check(Index >= 0);
	if (Index >= 8)
	{
		return Errorf(TEXT("Texture coordinate %d out of bounds (maximum index is 7)"), Index);
	}

	struct FTexCoord
	{
		int32 Index;

		MIR::FExternInfo GetInfo() const
		{
			return
			{
				.Name  = TEXTVIEW("TexCoord"),
				.Type  = MIR::FType::MakeFloatVector(2),
				.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::Pure,
			};
		}

		void AnalyzeInStage(MIR::FExternAnalysisContext& Context, MIR::EStage Stage)
		{
			FMaterialModuleData& ModuleData = FMaterialModuleData::Get(*Context.Module);

			// A texcoord used only in the vertex stage does not need to cross the VS->PS boundary, so it
			// must not claim a pixel interpolant slot. Track vertex-stage usage separately so it only sizes
			// the vertex MaterialVertexParameters fetch, not the interpolated set.
			if (Stage == MIR::EStage::Stage_Vertex)
			{
				ModuleData.NumVertexTexCoords = FMath::Max(ModuleData.NumVertexTexCoords, Index + 1);
				return;
			}

			// Pixel/Compute stages: these texcoords are interpolated across the VS->PS boundary, in the vertex interpolator
			// page of the same index, and the vertex stage computes them when the material customizes them.
			ModuleData.InterpolatedTexCoordsMask |= 1u << Index;
			Context.ReserveVertexInterpolatorPage(Index);
			if (MIR::FRootOutput* CustomizedUVOutput = ModuleData.CustomizedUVOutputs[Index])
			{
				Context.MarkLive(CustomizedUVOutput);
			}
		}
	
		void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
		{
			// Parameters.TexCoords<_DD?>[<Index>]
			Printer << TEXTVIEW("Parameters.TexCoords")
					<< MIR::FExternTag_IfDifferential(TEXTVIEW("_"))
				    << MIR::ExternTag_DD
					<< TEXT('[') << Index << TEXT(']');
		}
	};

	MIR::FValueRef Result = Extern<FTexCoord>({ Index });

	// Force TexCoord to full precision. Most TexCoord consumers are texture reads using the raw value, where the
	// TexCoord precision doesn't affect perf in any way, and TexCoord precision importantly doesn't propagate
	// through texture reads to affect anything else downstream.  TexCoord math is especially precision sensitive
	// due to tiling, where UV values above 64 or so start to show visible quantization.  Authors who want a
	// half-precision UV chain can apply explicit Half markup to the TextureCoordinate expression.
	if (Result.IsValid())
	{
		Result->PrecisionFlags |= MIR::EPrecisionFlags::FullRequested;
	}
	return Result;
}

MIR::FValueRef FMaterialEmitter::PotentiallyManipulatedTexCoord(MIR::FValueRef SourceUV)
{
	if (!SourceUV)
	{
		return SourceUV;
	}

	// Pass-through marker extern. Its Analyze callback flags the module as potentially manipulating texture coordinates.
	// ToHLSL emits the wrapped value so that codegen is unaffected.
	struct FPotentiallyManipulatedTexCoordMarker
	{
		// The wrapped value's type.
		MIR::FType SourceType;

		MIR::FExternInfo GetInfo() const
		{
			return {
				.Name  = TEXTVIEW("PotentiallyManipulatedTexCoord"),
				.Type  = SourceType,
				.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::PassthroughDifferentials | MIR::EExternFlags::Pure,
			};
		}

		void Analyze(MIR::FExternAnalysisContext& Context)
		{
			FMaterialModuleData::Get(*Context.Module).bPotentiallyManipulateTexCoords = true;
		}

		void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
		{
			Printer << TEXTVIEW("($0)");
		}

		void CopyTo(FPotentiallyManipulatedTexCoordMarker& Other) const
		{
			Other.SourceType = SourceType;
		}
	};

	return Extern<FPotentiallyManipulatedTexCoordMarker>({ SourceUV->Type }, SourceUV);
}

MIR::FValueRef FMaterialEmitter::LocalPosition(ELocalPositionOrigin LocalOrigin, EPositionIncludedOffsets IncludedOffsets)
{
	struct FLocalPosition
	{
		bool bLocalOriginIsInstance;
		bool bIncludeOffsets;

		MIR::FExternInfo GetInfo() const
		{
			return {
				.Name = TEXTVIEW("LocalPosition"),
				.Type = MIR::FType::MakeFloatVector(3),
				.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::Pure,
			};
		}

		void AnalyzeInStage(MIR::FExternAnalysisContext& Context, MIR::EStage Stage)
		{
			FMaterialModuleData& ModuleData = FMaterialModuleData::Get(*Context.Module);
			if (bLocalOriginIsInstance && Stage == MIR::Stage_Pixel)
			{
				ModuleData.IntegerEnvironmentDefines.Add(TEXT("NEEDS_INSTANCE_WORLD_TO_LOCAL_PS"), 1);
			}

			if (Stage != MIR::Stage_Vertex && !bIncludeOffsets)
			{
				ModuleData.EnvironmentDefines.Add(TEXT("NEEDS_WORLD_POSITION_EXCLUDING_SHADER_OFFSETS"));
			}
		}

		void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
		{
			switch (Printer.Differential)
			{
				case MIR::EExternDifferential::None:
					// Format: Get[Prev]Position[Instance|Primitive]Space[_NoMaterialOffsets](Parameters)
					Printer << TEXTVIEW("Get") << MIR::ExternTag_Prev << TEXTVIEW("Position");
					Printer << (bLocalOriginIsInstance ? TEXTVIEW("Instance") : TEXTVIEW("Primitive"));
					Printer << TEXTVIEW("Space");
					if (Printer.Stage != MIR::Stage_Vertex && !bIncludeOffsets)
					{
						Printer << TEXTVIEW("_NoMaterialOffsets");
					}
					Printer << TEXTVIEW("(Parameters)");
					break;

				default:
					Printer << TEXTVIEW("mul(Parameters.WorldPosition_") << MIR::ExternTag_DD;
					if (bLocalOriginIsInstance)
					{
						Printer << TEXTVIEW(", DFToFloat3x3(GetWorldToInstanceDF(Parameters)))");
					}
					else
					{
						Printer << (Printer.bIsPreviousFrame ? TEXTVIEW(", DFToFloat3x3(GetPrevWorldToLocalDF(Parameters)))") : TEXTVIEW(", DFToFloat3x3(GetWorldToLocalDF(Parameters)))"));
					}
					break;
			}
		}
	};

	// ELocalPositionOrigin::InstancePreSkinning uses a plain material-decl extern with no offset variants.
	if (LocalOrigin == ELocalPositionOrigin::InstancePreSkinning)
	{
		return ExternFromMaterialDecl(TEXT("PreSkinnedPosition"));
	}

	if ((int32)LocalOrigin >= 3)
	{
		return Errorf(TEXT("Unsupported LocalPositionOrigin with value '%s'."), *UEnum::GetValueAsString(LocalOrigin));
	}
	if ((int32)IncludedOffsets >= 2)
	{
		return Errorf(TEXT("Unsupported PositionIncludedOffsets with value '%s'."), *UEnum::GetValueAsString(IncludedOffsets));
	}

	return Extern<FLocalPosition>({ LocalOrigin == ELocalPositionOrigin::Instance, IncludedOffsets == EPositionIncludedOffsets::IncludeOffsets });
}

MIR::FValueRef FMaterialEmitter::WorldPosition(EWorldPositionIncludedOffsets WorldPositionShaderOffset)
{
	// Lightmass has no positions and material bakes render the mesh flattened on its UV layout, so the latter read the
	// position of the baked mesh instead. Both ignore the requested offsets and origin, like the legacy translator.
	if (IsLightmassExport() || IsMaterialExport())
	{
		const bool bIsLWC = (WorldPositionShaderOffset == WPT_Default || WorldPositionShaderOffset == WPT_ExcludeAllShaderOffsets) && UE::MaterialTranslatorUtils::IsLWCEnabled();
		MIR::FValueRef BakedWorldPosition = IsLightmassExport() ? ConstantFloat3({ 0.0f, 0.0f, 0.0f }) : MaterialBakingWorldPosition(*this);
		return Cast(BakedWorldPosition, bIsLWC ? MIR::FType::MakeDoubleVector(3) : MIR::FType::MakeFloatVector(3));
	}

	struct FWorldPosition
	{
		EWorldPositionIncludedOffsets WorldPositionShaderOffset;

		MIR::FExternInfo GetInfo() const
		{
			return {
				.Name = TEXTVIEW("WorldPosition"),
				.Type = (WorldPositionShaderOffset == WPT_Default || WorldPositionShaderOffset == WPT_ExcludeAllShaderOffsets)
				            ? MIR::FType::MakeDoubleVector(3)
				            : MIR::FType::MakeFloatVector(3),
				.Flags = MIR::EExternFlags::Pure,
			};
		}

		void Analyze(MIR::FExternAnalysisContext& Context)
		{
			FMaterialModuleData& ModuleData = FMaterialModuleData::Get(*Context.Module);
			ModuleData.bUsesVertexPosition = true;

			// PostProcess materials reconstruct WorldPosition from SceneDepth.
			// So a WorldPosition read in a PostProcess domain implies a SceneDepth read too.
			if (ModuleData.MaterialDomain == MD_PostProcess)
			{
				ModuleData.bUsesSceneDepth = true;
			}

			ModuleData.CompilationOutput.SetIsSceneTextureUsed(PPI_SceneDepth);
		}

		void AnalyzeInStage(MIR::FExternAnalysisContext& Context, MIR::EStage Stage)
		{
			if (Stage != MIR::Stage_Vertex && (WorldPositionShaderOffset == WPT_ExcludeAllShaderOffsets || WorldPositionShaderOffset == WPT_CameraRelativeNoOffsets))
			{
				FMaterialModuleData::Get(*Context.Module).EnvironmentDefines.Add(TEXT("NEEDS_WORLD_POSITION_EXCLUDING_SHADER_OFFSETS"));
			}
		}

		void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
		{
			switch (Printer.Differential)
			{
				case MIR::EExternDifferential::None:
					// Format: Get[Prev][Translated]WorldPosition[_NoMaterialOffsets](Parameters)
					Printer << TEXTVIEW("Get") << MIR::ExternTag_Prev;
					if (WorldPositionShaderOffset == WPT_CameraRelative || WorldPositionShaderOffset == WPT_CameraRelativeNoOffsets)
					{
						Printer << TEXTVIEW("Translated");
					}
					Printer << TEXTVIEW("WorldPosition");
					if (Printer.Stage != MIR::Stage_Vertex && (WorldPositionShaderOffset == WPT_ExcludeAllShaderOffsets || WorldPositionShaderOffset == WPT_CameraRelativeNoOffsets))
					{
						Printer << TEXTVIEW("_NoMaterialOffsets");
					}
					Printer << TEXTVIEW("(Parameters)");
					break;

				default:
					// Camera-relative variants use float vectors others require promotion to LWC.
					if (WorldPositionShaderOffset == WPT_Default || WorldPositionShaderOffset == WPT_ExcludeAllShaderOffsets)
					{
						Printer << TEXTVIEW("WSPromote(Parameters.WorldPosition_") << MIR::ExternTag_DD << TEXT(')');
					}
					else
					{
						Printer << TEXTVIEW("Parameters.WorldPosition_") << MIR::ExternTag_DD;
					}
					break;
			}
		}
	};

	MIR::FValueRef WorldPosition = Extern<FWorldPosition>({ WorldPositionShaderOffset });

	// Allow world position based math to be reduced to half precision when passed through a bounded output operator
	// (saturate, smoothstep, step, frac, sin, cos, fmod), similar to Time dependent math.  World position is one
	// of the most common sources of full precision math (world space interpolation gradients), so automating this
	// optimizes a lot of common cases without needing manual artist tagging.
	WorldPosition->PrecisionFlags |= MIR::EPrecisionFlags::Unbounded;

	// CastToNonLWCIfDisabled
	if (!UE::MaterialTranslatorUtils::IsLWCEnabled())
	{
		WorldPosition = CastToFloatKind(WorldPosition);
	}

	return WorldPosition;
}

MIR::FValueRef FMaterialEmitter::WorldPositionOrDefault(MIR::FValueRef InWorldPosition, EPositionOrigin PositionOrigin)
{
	if (PositionOrigin != EPositionOrigin::Absolute && PositionOrigin != EPositionOrigin::CameraRelative)
	{
		return Error(TEXT("Invalid EPositionOrigin enum value."));
	}
	if (InWorldPosition)
	{
		// Sanitize the explicitly provided input to the correct vector type if needed.
		return Cast(InWorldPosition, PositionOrigin == EPositionOrigin::Absolute ? MIR::FType::MakeDoubleVector(3) : MIR::FType::MakeFloatVector(3));
	}
	return WorldPosition(PositionOrigin == EPositionOrigin::CameraRelative ? EWorldPositionIncludedOffsets::WPT_CameraRelative : EWorldPositionIncludedOffsets::WPT_Default);
}

MIR::FValueRef FMaterialEmitter::ActorOrObjectPosition(EActorOrObjectPosition Mode, EPositionOrigin Origin)
{
	// Lightmass has no actor or object to read the position of.
	if (IsLightmassExport())
	{
		const bool bIsLWC = Origin == EPositionOrigin::Absolute && UE::MaterialTranslatorUtils::IsLWCEnabled();
		return ConstantZero(bIsLWC ? MIR::FType::MakeDoubleVector(3) : MIR::FType::MakeFloatVector(3));
	}

	struct FActorAndObjectPositionExtern
	{
		EActorOrObjectPosition Mode;
		bool bIsAbsolute;

		FActorAndObjectPositionExtern(EActorOrObjectPosition InMode, bool bInIsAbsolute)
		: Mode { InMode }
		, bIsAbsolute { bInIsAbsolute }
		{}

		MIR::FExternInfo GetInfo() const
		{
			return {
				.Name = TEXTVIEW("ActorAndObjectPosition"),
				.Type = bIsAbsolute ? MIR::FType::MakeDoubleVector(3) : MIR::FType::MakeFloatVector(3),
				.Flags = MIR::EExternFlags::Pure,
			};
		}

		void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
		{
			if (Printer.Differential != MIR::EExternDifferential::None)
			{
				Printer << (bIsAbsolute ? TEXTVIEW("WSPromote((MaterialFloat3)0)") : TEXTVIEW("(MaterialFloat3)0"));
				return;
			}
			// Get<Previous><Actor|Object><Translated>WorldPosition(Parameters)
			Printer << TEXTVIEW("Get");
			if (Mode == EActorOrObjectPosition::Actor && Printer.bIsPreviousFrame)
			{
				// Object doesn't have previous
				Printer << TEXTVIEW("Previous");
			}
			Printer << (Mode == EActorOrObjectPosition::Actor ? TEXTVIEW("Actor") : TEXTVIEW("Object"));
			if (!bIsAbsolute)
			{
				Printer << TEXTVIEW("Translated");
			}
			Printer << TEXTVIEW("WorldPosition(Parameters)");
		}

		void EmitDebugInfo(FString& Out) const
		{
			Out.Appendf(TEXT("IsActorPosition=%d, bIsAbsolute=%d"), Mode == EActorOrObjectPosition::Actor, bIsAbsolute);
		}

		void CopyTo(FActorAndObjectPositionExtern& Other) const
		{
			Other.Mode = Mode;
			Other.bIsAbsolute = bIsAbsolute;
		}
	};

	MIR::FValueRef Value = Extern<FActorAndObjectPositionExtern>({ Mode, Origin == EPositionOrigin::Absolute });
	if (Origin == EPositionOrigin::Absolute && !UE::MaterialTranslatorUtils::IsLWCEnabled())
	{
		Value = CastToFloatKind(Value);
	}
	return Value;
}

MIR::FValueRef FMaterialEmitter::PixelNormalWS()
{
	// The pixel normal of a material bake is derived from the UV layout the mesh is flattened on, so use the vertex normal instead.
	if (IsMaterialExport())
	{
		return VertexNormal();
	}

	static const FMaterialEmitter::FExternInlineDeclaration Decl{ .Type = MIR::FType::MakeFloatVector(3), .Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure, .CodeHLSL = TEXT("Parameters.WorldNormal"), .GraphProperties = MIR::EGraphProperties::ReadsPixelNormal, .PrecisionFlags = MIR::EPrecisionFlags::HalfRequested };
	return Extern<FMaterialEmitter::FExternFromInlineDecl>(&Decl);
}

MIR::FValueRef FMaterialEmitter::ViewProperty(EMaterialExposedViewProperty Property, bool bInvProperty)
{
	check(Property < MEVP_MAX);

	struct FViewPropertyExtern
	{
		const FMaterialExposedViewPropertyMeta* PropertyMeta;
		bool bInvProperty;
		MIR::FType Type;

		MIR::FExternInfo GetInfo() const
		{
			return {
				.Name = TEXT("ViewProperty"),
				.Type = Type,
				.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure,
			};
		}

		void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
		{
			Printer << (bInvProperty ? PropertyMeta->InvPropertyCode : PropertyMeta->PropertyCode);
		}

		void CopyTo(FViewPropertyExtern& Other) const
		{
			Other.PropertyMeta = PropertyMeta;
			Other.bInvProperty = bInvProperty;
			Other.Type = Type;
		}
	};

	const FMaterialExposedViewPropertyMeta& PropertyMeta = MaterialExternalCodeRegistry::Get().GetExternalViewPropertyCode(Property);
	const bool bHasCustomInverseCode = PropertyMeta.InvPropertyCode != nullptr;

	const MIR::FType PropertyType = TypeFromMaterialValue(PropertyMeta.Type);
	MIR::FValueRef Result = Extern<FViewPropertyExtern>({ &PropertyMeta, bInvProperty && bHasCustomInverseCode, PropertyType });

	// CastToNonLWCIfDisabled
	TOptional<MIR::FPrimitive> PrimitiveType = PropertyType.AsPrimitive();
	if (PrimitiveType && PrimitiveType->IsDouble() && !UE::MaterialTranslatorUtils::IsLWCEnabled())
	{
		Result = CastToFloatKind(Result);
	}

	// Fall back to compute the property's inverse from PropertyCode, if no custom inverse.
	if (bInvProperty && !bHasCustomInverseCode)
	{
		Result = Divide(ConstantFloat(1.0f), Result);
	}

	return Result;
}

MIR::FValueRef FMaterialEmitter::GameTime()
{
	// Lightmass renders a single still frame.
	if (IsLightmassExport())
	{
		return ConstantFloat(0.0f);
	}

	MIR::FValueRef GameTime = Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float1, TEXT("View.<PREVFRAME>GameTime") });

	// Time needs precision proportional to the frame delta (~0.016s at 60 fps), which half loses after just a handful of
	// seconds of uptime.  See EPrecisionFlags::Unbounded for how this propagates and where it gets cancelled.
	GameTime->PrecisionFlags |= MIR::EPrecisionFlags::Unbounded;

	return GameTime;
}

MIR::FValueRef FMaterialEmitter::RealTime()
{
	// Same as game time, see GameTime().
	if (IsLightmassExport())
	{
		return ConstantFloat(0.0f);
	}

	MIR::FValueRef RealTime = Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float1, TEXT("View.<PREVFRAME>RealTime") });

	// Unbounded for the same reason as game time, see GameTime() above.
	RealTime->PrecisionFlags |= MIR::EPrecisionFlags::Unbounded;

	return RealTime;
}

MIR::FValueRef FMaterialEmitter::UnMirrored()
{
	return Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float1, TEXT("Parameters.UnMirrored") });
}

MIR::FValueRef FMaterialEmitter::StateFrameIndexMod8()
{
	return Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Int1, TEXT("int(View.StateFrameIndexMod8)") });
}

MIR::FValueRef FMaterialEmitter::GIReplaceState()
{
	return Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Bool1, TEXT("GetGIReplaceState()") });
}

MIR::FValueRef FMaterialEmitter::MainDirectionalLightIlluminance()
{
	return Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float3, TEXT("MaterialExpressionMainDirectionalLightIlluminance()") });
}

MIR::FValueRef FMaterialEmitter::MainDirectionalLightDirection()
{
	return Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float3, TEXT("MaterialExpressionMainDirectionalLightDirection()") });
}

MIR::FValueRef FMaterialEmitter::DecalDDX()
{
	return Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float2, TEXT("ComputeDecalDDX(Parameters)") });
}

MIR::FValueRef FMaterialEmitter::DecalDDY()
{
	return Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float2, TEXT("ComputeDecalDDY(Parameters)") });
}

MIR::FValueRef FMaterialEmitter::BlackBody(MIR::FValueRef Temperature)
{
	return Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float3, TEXT("MaterialExpressionBlackBody($0)") }, CastToFloat(Temperature, 1));
}

MIR::FValueRef FMaterialEmitter::Fresnel(MIR::FValueRef Normal, MIR::FValueRef Exponent, MIR::FValueRef BaseReflectFraction)
{
	// pow(1 - max(0, Normal-dot-CameraVector), Exponent) * (1 - BaseReflectFraction) + BaseReflectFraction
	MIR::FValueRef N = Normal ? Cast(Normal, MIR::FType::MakeFloatVector(3)) : PixelNormalWS();
	MIR::FValueRef NormalDotCamera = Max(ConstantFloat(0.f), Dot(N, CameraVector()));

	// Manually clamp the base (matches the legacy ClampedPow) so non-normalized normals stay well-defined.
	MIR::FValueRef Base  = Max(Abs(Subtract(ConstantFloat(1.f), NormalDotCamera)), ConstantFloat(UE_KINDA_SMALL_NUMBER));
	MIR::FValueRef Scale = Multiply(Pow(Base, Exponent), Subtract(ConstantFloat(1.f), BaseReflectFraction));
	return Add(Scale, BaseReflectFraction);
}

MIR::FValueRef FMaterialEmitter::VertexNormal()
{
	static const FName NAME_VertexNormal("VertexNormal");
	return ExternFromMaterialDecl(NAME_VertexNormal);
}

MIR::FValueRef FMaterialEmitter::VertexTangent()
{
	static const FName NAME_VertexTangent("VertexTangent");
	return ExternFromMaterialDecl(NAME_VertexTangent);
}

MIR::FValueRef FMaterialEmitter::CustomPrimitiveDataFloat1(int32 Index, const UMaterialExpression* SourceExpression)
{
	struct FCustomPrimitiveExtern
	{
		int32 Index;

		MIR::FExternInfo GetInfo() const
		{
			return
				{
					.Name = TEXT("CustomPrimitive"),
					.Type = MIR::FType::MakeFloatScalar(),
					.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure,
				};
		}

		void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
		{
			if (Index >= FCustomPrimitiveData::NumCustomPrimitiveDataFloats)
			{
				Printer << TEXT("0.0f");
				return;
			}

			const int32 CustomDataIndex = Index / 4;
			const int32 ElementIndex    = Index % 4; // Index x, y, z or w

			Printer.Appendf(TEXT("GetPrimitiveData(Parameters).CustomPrimitiveData[%d][%d]"), CustomDataIndex, ElementIndex);
		}

		void EmitDebugInfo(FString& Out) const
		{
			Out.Appendf(TEXT("Index=%d"), Index);
		}
	};

	// Compatibility mode: the legacy translator tests the expression's own Material, which is null for expressions
	// inside a material function, so custom primitive data used through a function compiles in UI materials.
	const bool bIsUIDomain = (IsCompatibilityMode() && SourceExpression)
		? (SourceExpression->Material && SourceExpression->Material->MaterialDomain == MD_UI)
		: (GetMaterialInterface()->GetMaterial()->MaterialDomain == MD_UI);
	if (bIsUIDomain)
	{
		return Error(TEXT("Custom Primitive Data cannot be usd in materials with the UI domain."));
	}

	check(Index >= 0);
	return Extern<FCustomPrimitiveExtern>({ Index });
}

MIR::FValueRef FMaterialEmitter::CustomPrimitiveDataFloat4(int32 Index, const UMaterialExpression* SourceExpression)
{
	return Vector4(
		CustomPrimitiveDataFloat1(Index + 0, SourceExpression),
		CustomPrimitiveDataFloat1(Index + 1, SourceExpression),
		CustomPrimitiveDataFloat1(Index + 2, SourceExpression),
		CustomPrimitiveDataFloat1(Index + 3, SourceExpression));
}

bool FMaterialEmitter::IsStaticSwitchBranchDynamic(const UMaterialExpressionStaticBoolParameter* Parameter)
{
	if (Parameter->DynamicBranch)
	{
		return true;
	}

	const FStaticParameterSet* StaticParameters = GetStaticParameterSet();
	if (!BaseMaterial || !StaticParameters)
	{
		return false;
	}

	// The id's switches are the set's switches minus the forced-dynamic ones, so equal counts mean none is forced. Without
	// an id the override registry decides, and it forces nothing while no overrides exist.
	const FMaterialShaderMapId* ShaderMapId = ModuleParams->ShaderMapId;
	const bool bNoneForced = ShaderMapId
		? ShaderMapId->GetStaticSwitchParameters().Num() == StaticParameters->StaticSwitchParameters.Num()
		: !UMaterialStaticSwitchBranchOverrideRegistry::MayHaveOverrides();
	if (bNoneForced)
	{
		return false;
	}

	// Resolves the parameter owner the same way the static switch value lookup does.
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const FMaterialParameterInfo ParameterInfo = MakeParameterInfo(Parameter->GetParameterName());
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	const auto MatchesParameter = [&ParameterInfo](const FStaticSwitchParameter& Candidate) { return Candidate.ParameterInfo == ParameterInfo; };
	if (!StaticParameters->StaticSwitchParameters.ContainsByPredicate(MatchesParameter))
	{
		return false;
	}

	// The id was built on the game thread from the overrides in effect then, so deciding from it keeps the module matching
	// the id it is cached under even when an override changes during translation.
	if (ShaderMapId)
	{
		return !ShaderMapId->GetStaticSwitchParameters().ContainsByPredicate(MatchesParameter);
	}
	return BaseMaterial->IsStaticSwitchForcedDynamic(ParameterInfo.Name, GetShaderPlatform());
}

#endif // WITH_EDITOR
