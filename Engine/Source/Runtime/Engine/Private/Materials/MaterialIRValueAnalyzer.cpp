// Copyright Epic Games, Inc. All Rights Reserved.

#include "Runtime/Engine/Private/Materials/MaterialIRValueAnalyzer.h"

#if WITH_EDITOR

#include "Materials/MaterialExternalCodeRegistry.h"
#include "Materials/MaterialExpressionDBufferTexture.h"
#include "Materials/MaterialExpressionUtils.h"
#include "Materials/MaterialIRModule.h"
#include "Materials/MaterialIRDebug.h"
#include "Materials/MaterialIR.h"
#include "Materials/MaterialIRTypes.h"
#include "Materials/MaterialIRInternal.h"
#include "Materials/MaterialInsights.h"
#include "Materials/Material.h"
#include "MaterialCachedData.h"
#include "MaterialDomain.h"
#include "MaterialShared.h"
#include "ParameterCollection.h"
#include "Engine/Font.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "VT/RuntimeVirtualTexture.h"
#include "UObject/Package.h"
#include "Shader/Preshader2.h"

static void AnalysisError_Analyze(FMaterialIRValueAnalyzer& Analyzer, MIR::FAnalysisError* AnalysisError)
{
	Analyzer.Module->AddError(AnalysisError->Expression, AnalysisError->Message.ToString());
}

static void HardwarePartialDerivative_AnalyzeInStage(FMaterialIRValueAnalyzer& Analyzer, MIR::FHardwarePartialDerivative* PartialDerivative, MIR::EStage Stage)
{
	if (Stage == MIR::Stage_Vertex)
	{
		if (PartialDerivative->Source == MIR::EDerivativeSource::TextureSampleBias)
		{
			Analyzer.Module->AddError(nullptr, TEXT("(Node TextureSample) MipBias is only supported in the pixel shader"));
		}
		else
		{
			Analyzer.Module->AddError(nullptr, FString::Printf(TEXT("Invalid DD%c node used in vertex shader input!"), 'X' + (int32)PartialDerivative->Axis));
		}
	}
}

static EMaterialShaderFrequency MapToMaterialShaderFrequencyOrAny(MIR::EStage Stage)
{
	switch (Stage)
	{
		case MIR::EStage::Stage_Vertex: return EMaterialShaderFrequency::Vertex;
		case MIR::EStage::Stage_Pixel: return EMaterialShaderFrequency::Pixel;
		case MIR::EStage::Stage_Compute: return EMaterialShaderFrequency::Compute;
	}
	return EMaterialShaderFrequency::Any;
}

// Maps texture EMaterialValueType values to EMaterialTextureParameterType.
static EMaterialTextureParameterType TextureMaterialValueTypeToParameterType(EMaterialValueType Type)
{
	switch (Type)
	{
		case MCT_Texture2D: return EMaterialTextureParameterType::Standard2D;
		case MCT_Texture2DArray: return EMaterialTextureParameterType::Array2D;
		case MCT_TextureCube: return EMaterialTextureParameterType::Cube;
		case MCT_TextureCubeArray: return EMaterialTextureParameterType::ArrayCube;
		case MCT_VolumeTexture: return EMaterialTextureParameterType::Volume;
		case MCT_TextureVirtual: return EMaterialTextureParameterType::Virtual;
		default: UE_MIR_UNREACHABLE();
	}
}

static void Extern_Analyze(FMaterialIRValueAnalyzer& Analyzer, MIR::FExtern* Extern)
{
	MIR::FExternAnalysisContext Context = {
		.MaterialInterface = Analyzer.MaterialInterface,
		.Module = Analyzer.Module,
		.Extern_Internal = Extern,
	};  
	Extern->Analyze(Context);
}

static void Extern_AnalyzeInStage(FMaterialIRValueAnalyzer& Analyzer, MIR::FExtern* Extern, MIR::EStage Stage)
{
	MIR::FExternAnalysisContext Context = {
		.MaterialInterface = Analyzer.MaterialInterface,
		.Module = Analyzer.Module,
		.Extern_Internal = Extern,
	};  
	Extern->AnalyzeInStage(Context, Stage);
}

static int32 AcquireVTStackIndex(FMaterialIRValueAnalyzer& Analyzer, MIR::FVTPageTableRead& VTPageTableRead, bool bGenerateFeedback)
{
	// Try to find matching VT stack entry
	for (int32 VTStackIndex = 0; VTStackIndex < Analyzer.VTStacks.Num(); ++VTStackIndex)
	{
		const FMaterialIRValueAnalyzer::FVTStackEntry& VTStack = Analyzer.VTStacks[VTStackIndex];
		if (VTStack.TexCoord == VTPageTableRead.TexCoord &&
			VTStack.bGenerateFeedback == bGenerateFeedback &&
			VTStack.AddressU == VTPageTableRead.AddressU &&
			VTStack.AddressV == VTPageTableRead.AddressV &&
			VTStack.MipValue == VTPageTableRead.MipValue &&
			VTStack.MipValueMode == VTPageTableRead.MipValueMode)
		{
			return VTStackIndex;
		}
	}

	// Add new VT stack entry
	FMaterialIRValueAnalyzer::FVTStackEntry& VTStack = Analyzer.VTStacks.AddDefaulted_GetRef();
	VTStack.TexCoord = VTPageTableRead.TexCoord;
	VTStack.bGenerateFeedback = bGenerateFeedback;
	VTStack.AddressU = VTPageTableRead.AddressU;
	VTStack.AddressV = VTPageTableRead.AddressV;
	VTStack.MipValue = VTPageTableRead.MipValue;
	VTStack.MipValueMode = VTPageTableRead.MipValueMode;

	return Analyzer.CompilationOutput->UniformExpressionSet.AddVTStack(INDEX_NONE);
}

static void VTPageTableRead_AnalyzeInStage(FMaterialIRValueAnalyzer& Analyzer, MIR::FVTPageTableRead* VTPageTableRead, MIR::EStage Stage)
{
	const MIR::FVirtualTextureUniform* VirtualTextureUniform = MIR::As<MIR::FVirtualTextureUniform>(VTPageTableRead->VirtualTextureUniform);
	check(VirtualTextureUniform);

	const int32 TextureUniformIndex = VirtualTextureUniform->Analysis_UniformIndex;
	check(TextureUniformIndex >= 0);

	// Only support GPU feedback from pixel shader
	const bool bGenerateFeedback = VTPageTableRead->bEnableFeedback && Stage == MIR::Stage_Pixel;

	const int32 VTStackIndex = AcquireVTStackIndex(Analyzer, *VTPageTableRead, bGenerateFeedback);

	VTPageTableRead->VTStackIndex = VTStackIndex;

	// Check if VT layer is already known. Otherwise, acquire VT layer
	int32 VTLayerIndex = VirtualTextureUniform->VTLayerIndex;
	if (VTLayerIndex != INDEX_NONE)
	{
		// The layer index in the VT stack is already known, so fetch the page table from the texture object and assign it to the VT stack
		VTPageTableRead->VTPageTableIndex = VirtualTextureUniform->VTPageTableIndex;
		Analyzer.CompilationOutput->UniformExpressionSet.SetVTLayer(VTStackIndex, VTLayerIndex, TextureUniformIndex);
	}
	else
	{
		VTLayerIndex = Analyzer.CompilationOutput->UniformExpressionSet.GetVTStack(VTStackIndex).FindLayer(TextureUniformIndex);
		if (VTLayerIndex == INDEX_NONE)
		{
			VTLayerIndex = Analyzer.CompilationOutput->UniformExpressionSet.AddVTLayer(VTStackIndex, TextureUniformIndex);
		}
		VTPageTableRead->VTPageTableIndex = VTLayerIndex;
	}
}

static void Branch_Analyze(FMaterialIRValueAnalyzer& Analyzer, MIR::FBranch* Branch)
{
	Branch->TrueBlock = Analyzer.Module->AllocateArray<MIR::FBlock>(Analyzer.Module->GetNumEntryPoints());
	MIR::ZeroArray(Branch->TrueBlock);

	Branch->FalseBlock = Analyzer.Module->AllocateArray<MIR::FBlock>(Analyzer.Module->GetNumEntryPoints());
	MIR::ZeroArray(Branch->FalseBlock);
}

// Returns the next available offset into the preshader buffer for a float vector with the specified number of components (1-4).
static uint32 NextGlobalComponentOffset(FMaterialIRValueAnalyzer& Analyzer, const MIR::FPrimitive& PrimitiveType)
{
	const uint32 NumComponents = PrimitiveType.NumComponents();
	const bool bAreComponentsDouble = PrimitiveType.IsDouble();

	// Following code calculates GlobalComponentOffset.
	// GlobalComponentOffset is the i-th component in the array of float4s that make the uniform buffer.
	// For example a GlobalComponentOffset of 13 references PreshaderBuffer[3].y.
	// First, try to find an available sequence of free components in any previous allocation, in
	// order to reduce the number of allocations and thus preshader buffer memory footprint.
	// If the parameter type is too large and we can't find space for it in previous allocations,
	// allocate a new uniform buffer slot (a float4, 16 bytes) and put any unused component
	// in the appropriate freelist.

	uint32 GlobalComponentOffset = UINT32_MAX;
	check(NumComponents <= 4); // Only vectors supported for now

	uint32 UsedNumComponents;

	for (UsedNumComponents = NumComponents; UsedNumComponents < 4; ++UsedNumComponents)
	{
		auto& FreeOffsetsForCurrentNumComponents = Analyzer.FreeOffsetsPerNumComponents[UsedNumComponents - 1];

		// If there are no available slots at this nubmer of components, try with a larger one
		if (FreeOffsetsForCurrentNumComponents.IsEmpty())
		{
			continue;
		}

		// There is space for this number `NumComponents` in a a chunk with `i` free components
		GlobalComponentOffset = FreeOffsetsForCurrentNumComponents.Last();
		FreeOffsetsForCurrentNumComponents.Pop();

		break;
	}

	// If UsedNumComponents is 4, it means we looked for all possible components sizes (1, 2 and 3) and
	// could not find a chunk that would fit this parameter. Allocate a new chunk.
	if (UsedNumComponents >= 4)
	{
		FUniformExpressionSet& UniformExpressionSet = Analyzer.CompilationOutput->UniformExpressionSet;
		check(UsedNumComponents == 4);
		const uint32 NumOfFloat4s = bAreComponentsDouble ? 2 : 1;
		GlobalComponentOffset = UniformExpressionSet.AllocateFromUniformBuffer(NumOfFloat4s) * 4;
	}

	// Finally, check whether in the used slot there's any slack left, and if so, record it in the appropriate free-list.
	int32 NumComponentsLeft = UsedNumComponents - NumComponents;
	if (NumComponentsLeft > 0)
	{
		int32 LeftOverOffset = GlobalComponentOffset + NumComponents;
		Analyzer.FreeOffsetsPerNumComponents[NumComponentsLeft - 1].Push(LeftOverOffset);
	}

	return GlobalComponentOffset;
}

static const MIR::FConstant* GetConstantComponent(const MIR::FValue* Constant, int32 Index)
{
	if (const MIR::FConstant* Scalar = MIR::As<MIR::FConstant>(Constant))
	{
		check(Index == 0);
		return Scalar;
	}
	else
	{
		return MIR::As<MIR::FConstant>(MIR::As<MIR::FComposite>(Constant)->GetComponents()[Index]);
	}
}

static UE::Shader::FValue ConstantToShaderValue(const MIR::FValue* Constant)
{
	UE::Shader::FValue DefaultShaderValue;
	DefaultShaderValue.Type = Constant->Type.ToValueType();

	MIR::FPrimitive PrimitiveType = Constant->Type.GetPrimitive();
	for (int i = 0, NumComponents = PrimitiveType.NumComponents(); i < NumComponents; ++i)
	{
		switch (PrimitiveType.ScalarKind)
		{
			case MIR::EScalarKind::Boolean: DefaultShaderValue.Component.Add(GetConstantComponent(Constant, i)->Boolean); break;
			case MIR::EScalarKind::Integer: DefaultShaderValue.Component.Add((int)GetConstantComponent(Constant, i)->Integer); break;
			case MIR::EScalarKind::Float:   DefaultShaderValue.Component.Add(GetConstantComponent(Constant, i)->Float); break;
			case MIR::EScalarKind::Double:  DefaultShaderValue.Component.Add(GetConstantComponent(Constant, i)->Double); break;
		}
	}

	return DefaultShaderValue;
}

static void PrimitiveUniform_Analyze(FMaterialIRValueAnalyzer& Analyzer, MIR::FPrimitiveUniform* PrimitiveUniform)
{
	MIR::FPrimitive PrimitiveType = PrimitiveUniform->Type.GetPrimitive();
	FUniformExpressionSet& UniformExpressionSet = Analyzer.CompilationOutput->UniformExpressionSet;

	// Declare the default value on the Uniform Expression Set and retrieve its uniform buffer offset.
	UE::Shader::FValue DefaultShaderValue = ConstantToShaderValue(PrimitiveUniform->DefaultConstant);

	uint32 DefaultValueOffset = 0;
	if (!MIR::Find(Analyzer.UniformPrimitiveDefaultValueOffsets, DefaultShaderValue, DefaultValueOffset))
	{
		DefaultValueOffset = UniformExpressionSet.AddDefaultParameterValue(DefaultShaderValue);
		Analyzer.UniformPrimitiveDefaultValueOffsets.Add(DefaultShaderValue, DefaultValueOffset);
	}

	// Determine the Material Parameter Type from the primitive uniform's type.
	// TODO: By the way material parameters work we are confined to only a very limited set of types that we could potentially support.
	//       We should rework the parameter system to accept any primitive type: for example, we should split parameters into "primitive" parameters
	//       and all other "object" (e.g. texture) parameters. Then make primitive parameter be of any primitive type and allocate them onto the
	//       uniform buffer efficiently.
	EMaterialParameterType MaterialParameterType;
	if (PrimitiveUniform->Type == MIR::FType::MakeFloatScalar())
	{
		MaterialParameterType = EMaterialParameterType::Scalar;
	}
	else if (PrimitiveUniform->Type == MIR::FType::MakeFloatVector(4))
	{
		MaterialParameterType = EMaterialParameterType::Vector;
	}
	else if (PrimitiveUniform->Type == MIR::FType::MakeDoubleVector(4))
	{
		MaterialParameterType = EMaterialParameterType::DoubleVector;
	}
	else
	{
		Analyzer.Module->AddError(nullptr, FString::Printf(TEXT("Primitive uniforms can currently only be of these types: float, float4 or double4. Specified type is '%s'."), *PrimitiveUniform->Type.GetSpelling()));
		return;
	}

	// Register the numeric parameter on the Uniform Expression Set.
	// A few important remarks and findings: FindOrAddNumericParameter` API should be improved upon. It has several "leaks":
	//    - It uses MaterialParameterXXX which are front-end concepts. It should instead have its own, decoupled way to specify a uniform, and the material should keep a "binding table" between material parameters (frontend) and uniform values (backend).
	//      This binding table would be generated by the translator and stored in MaterialCompilationOutput for instance.
	//    - With the change above, the Material runtime would "push" values to the uniform buffer, rather than the latter "pulling" from the Material, in a sort of backwards direction. (Things should always go one direction, from higher level to lower level).
	//    - UE::Shader::FValue isn't great either. It encompasses ALL possible values, coupling together primitive and "objects" for no reason. FindOrAddNumericParameter should take a "PrimitiveValue" as the default as it makes no sense to specify
	//      a non primitive Value here, or, even better, take no default value at all, and delegate it to the Material runtime to provide some value, default or overriden by the user. Another example of "backwards" dependency.
	PrimitiveUniform->Analysis_UniformIndex = UniformExpressionSet.FindOrAddNumericParameter(MaterialParameterType, { FName(PrimitiveUniform->Name) }, DefaultValueOffset);

	// Allocate the space for the parameter on the uniform buffer.
	const uint32 GlobalComponentOffset = NextGlobalComponentOffset(Analyzer, PrimitiveType);
	 
	// Add the parameter evaluation to the uniform data
	UniformExpressionSet.AddNumericParameterEvaluation(PrimitiveUniform->Analysis_UniformIndex, GlobalComponentOffset);
	 
	// If an insights instance is provided, add information about this parameter to it.
	if (Analyzer.Insights)
	{
		// Push information about this parameter allocation to the insights.
		FMaterialInsights::FUniformParameterAllocationInsight ParamInsight;
		ParamInsight.BufferSlotIndex = GlobalComponentOffset / 4;
		ParamInsight.BufferSlotOffset = GlobalComponentOffset % 4;
		ParamInsight.ComponentsCount = PrimitiveType.NumComponents();
		ParamInsight.ParameterName = FName(PrimitiveUniform->Name);
	 
		switch (PrimitiveType.ScalarKind)
		{
			case MIR::EScalarKind::Integer:    ParamInsight.ComponentType = FMaterialInsights::FUniformBufferSlotComponentType::CT_Int; break;
			case MIR::EScalarKind::Float:  ParamInsight.ComponentType = FMaterialInsights::FUniformBufferSlotComponentType::CT_Float; break;
			case MIR::EScalarKind::Double: ParamInsight.ComponentType = FMaterialInsights::FUniformBufferSlotComponentType::CT_LWC; break;
			default: UE_MIR_UNREACHABLE();
		}
	 
		Analyzer.Insights->UniformParameterAllocationInsights.Push(ParamInsight);
	}
}

static int32 RegisterTextureUniform(FMaterialIRValueAnalyzer& Analyzer, FName Name, UObject* TextureObject, EMaterialValueType TextureValueType, int32 VTLayerIndex)
{
	check(VTLayerIndex <= UINT8_MAX);

	// TODO: TextureIndex should *not* rely on MaterialInterface->GetDefaultTextureIdx, as this relies on CachedExpressionData which
	//       should be removed entirely. Instead, we should investigate what this TextureIndex is, and instead determine it here directly.
	const FMaterialTextureParameterInfo TextureParameterInfo
	{
		.ParameterInfo            = { Name },
		.TextureIndex             = Analyzer.MaterialInterface->GetDefaultTextureIdx(TextureObject),
		.SamplerSource            = SSM_FromTextureAsset,
		.VirtualTextureLayerIndex = (uint8)VTLayerIndex,
	};

	check(TextureParameterInfo.TextureIndex != INDEX_NONE);

	const EMaterialTextureParameterType ParamType = TextureMaterialValueTypeToParameterType(TextureValueType);
	return Analyzer.CompilationOutput->UniformExpressionSet.FindOrAddTextureParameter(ParamType, TextureParameterInfo);
}

static void TextureUniform_Analyze(FMaterialIRValueAnalyzer& Analyzer, MIR::FTextureUniform* TextureUniform)
{
	TextureUniform->Analysis_UniformIndex = RegisterTextureUniform(Analyzer, FName(TextureUniform->Name), TextureUniform->Texture, TextureUniform->Texture->GetMaterialType(), UINT8_MAX);
}

static void VirtualTextureUniform_Analyze(FMaterialIRValueAnalyzer& Analyzer, MIR::FVirtualTextureUniform* VirtualTextureUniform)
{
	VirtualTextureUniform->Analysis_UniformIndex = RegisterTextureUniform(Analyzer, FName(VirtualTextureUniform->Name), VirtualTextureUniform->VirtualTexture, MCT_TextureVirtual, VirtualTextureUniform->VTLayerIndex);
}

static void PreshaderParameter_Analyze(FMaterialIRValueAnalyzer& Analyzer, MIR::FPreshaderParameter* Parameter)
{
	FUniformExpressionSet& UniformExpressionSet = Analyzer.CompilationOutput->UniformExpressionSet;

	// Get parameter name from source parameter
	FName SourceParameterName;
	if (MIR::FTextureUniform* TextureUniform = Parameter->SourceParameter->As<MIR::FTextureUniform>())
	{
		SourceParameterName = FName{ TextureUniform->Name };
	}
	else if (MIR::FVirtualTextureUniform* VirtualTextureUniform = Parameter->SourceParameter->As<MIR::FVirtualTextureUniform>())
	{
		SourceParameterName = FName{ VirtualTextureUniform->Name };
	}
	else
	{
		SourceParameterName = NAME_None;
	}

	// Make sure the parameter type is primitive
	MIR::FPrimitive PrimitiveType = Parameter->Type.GetPrimitive();

	// Only int, float and LWC parameters supported for now
	check(PrimitiveType.IsInteger() || PrimitiveType.IsAnyFloat());

	const uint32 GlobalComponentOffset = NextGlobalComponentOffset(Analyzer, PrimitiveType);

	UE::Shader::FPreshaderData& PreshaderData = Analyzer.GetPreshaderData();
	const FHashedMaterialParameterInfo HashedSourceParameterInfo{ SourceParameterName, EMaterialParameterAssociation::GlobalParameter, INDEX_NONE };

	// UniformIndex argument only applies for RuntimeVirtualTextureUniform, but it's harmless to pass it in regardless.
	UE::Preshader2::EmitTextureOp(PreshaderData, Parameter->Opcode, (uint16)GlobalComponentOffset, HashedSourceParameterInfo, Parameter->TextureIndex, Parameter->Payload.UniformIndex);

	Parameter->Analysis_PreshaderOffset = GlobalComponentOffset;
}

static void SetMaterialOutput_Analyze(FMaterialIRValueAnalyzer& Analyzer, MIR::FSetMaterialOutput* SetMaterialOutput)
{
	// If this output is evaluated in the vertex stage, ensure its input is also valid there.
	// Inputs marked "PixelStageOnly" cannot be used when generating vertex-stage code
	if (SetMaterialOutput->Frequency == MIR::EMaterialOutputFrequency::PerVertex && SetMaterialOutput->Arg->HasSubgraphProperties(MIR::EGraphProperties::PixelStageOnly))
	{
		Analyzer.Module->AddError({}, FString::Printf(TEXT("Input to output '%s' is not available during the vertex stage."), *SetMaterialOutput->Name));
		return;
	}
	
	// Normal output cannot read the pixel normal
	if (SetMaterialOutput->Property == EMaterialProperty::MP_Normal && SetMaterialOutput->HasSubgraphProperties(MIR::EGraphProperties::ReadsPixelNormal))
	{
		Analyzer.Module->AddError(nullptr, TEXT("Cannot set material attribute %s to a value that depends on reading the pixel normal, as that would create a circular dependency."));
		return;
	}

	// Register the material output argument into the module. This "declares" the final output value of a material property.
	if (SetMaterialOutput->Property < MP_MaterialAttributes)
	{
		Analyzer.Module->SetPropertyValue(SetMaterialOutput->Property, SetMaterialOutput->Arg);
	}
}

static void MaterialParameterCollection_Analyze(FMaterialIRValueAnalyzer& Analyzer, MIR::FMaterialParameterCollection* MaterialParameterCollection)
{
	int32 CollectionIndex = Analyzer.Module->FindOrAddParameterCollection(MaterialParameterCollection->Collection);
		
	if (CollectionIndex == INDEX_NONE)
	{
		Analyzer.Module->AddError(nullptr, TEXT("Material references too many MaterialParameterCollections!  A material may only reference 2 different collections."));
	}

	MaterialParameterCollection->Analysis_CollectionIndex = CollectionIndex;
}

static void GetVertexInterpolator_Analyze(FMaterialIRValueAnalyzer& Analyzer, MIR::FGetVertexInterpolator* GetVertexInterpolator)
{
	// Record in the compilation output that the material is using vertex interpolators
	Analyzer.Module->GetCompilationOutput().bUsesVertexInterpolator = true;

	// Since this value is being analyzed it means it is actually used by the material to compute some output.
	// Push its paired set instruction to the list of vertex stage entry points to make it enabled and visible, so that it gets analyzed too.
	Analyzer.Module->GetEntryPoint(MIR::EStage::Stage_Vertex).Outputs.Push(GetVertexInterpolator->SetInstr);
}

static void SetVertexInterpolator_Analyze(FMaterialIRValueAnalyzer& Analyzer, MIR::FSetVertexInterpolator* SetVertexInterpolator)
{
	int32& NumInterpRegisters = Analyzer.Module->GetStatistics().NumUsedVertexInterpolatorFloatRegisters;

	// Allocate the appropriat number of slots (float scalars) used by this interpolator.
	SetVertexInterpolator->Analysis_BaseInterpolatorFloatRegister = NumInterpRegisters;
	NumInterpRegisters += SetVertexInterpolator->Arg->Type.GetPrimitive().NumComponents();

	// Validate that not too many interpolators are being used.
	// @massimo.tristano todo: expose a way to control the maximum number of interpolators.
	const int32 MaxNumVertexInterpolatorSlots = 8 * 2;
	if (NumInterpRegisters > MaxNumVertexInterpolatorSlots)
	{
		Analyzer.Module->AddError({}, FString::Printf(TEXT("Maximum number of vertex interpolator exceeded (%d)."), MaxNumVertexInterpolatorSlots));
		return;
	}
}

//////////////////////////////////////////////////////////////////////////////////////////
// FMaterialIRValueAnalyzer
//////////////////////////////////////////////////////////////////////////////////////////

void FMaterialIRValueAnalyzer::Setup(UMaterialInterface* InMaterialInterface, FMaterialIRModule* InModule, FMaterialCompilationOutput* InCompilationOutput, FMaterialInsights* InInsights)
{
	MaterialInterface = InMaterialInterface;
	Module = InModule;
	Insights = InInsights;
	CompilationOutput = InCompilationOutput;
	UniformPrimitiveDefaultValueOffsets = {};
	FreeOffsetsPerNumComponents[0] = {};
	FreeOffsetsPerNumComponents[1] = {};
	FreeOffsetsPerNumComponents[2] = {};
	EnvironmentDefines = {};
	VTStacks = {};
}

void FMaterialIRValueAnalyzer::Analyze(MIR::FValue* Value)
{
	#define EXPAND_CASE(ValueType) \
		case MIR::VK_##ValueType: \
		{ \
			ValueType##_Analyze(*this, static_cast<MIR::F##ValueType*>(Value)); \
			break; \
		}

	// IMPORTANT: Before adding a case here, read the FMaterialIRValueAnalyzer documentation.
	switch (Value->Kind)
	{
		EXPAND_CASE(AnalysisError);
		EXPAND_CASE(MaterialParameterCollection);
		EXPAND_CASE(PrimitiveUniform);
		EXPAND_CASE(TextureUniform);
		EXPAND_CASE(VirtualTextureUniform);
		EXPAND_CASE(Branch);
		EXPAND_CASE(PreshaderParameter);
		EXPAND_CASE(SetMaterialOutput);
		EXPAND_CASE(Extern);
		EXPAND_CASE(GetVertexInterpolator);
		EXPAND_CASE(SetVertexInterpolator);
		default: break;
	}

	#undef EXPAND_CASE
}

void FMaterialIRValueAnalyzer::AnalyzeInStage(MIR::FValue* Value, MIR::EStage Stage)
{
	#define EXPAND_CASE(ValueType) \
	case MIR::VK_##ValueType: \
	{ \
		ValueType##_AnalyzeInStage(*this, static_cast<MIR::F##ValueType*>(Value), Stage); \
		break; \
	}

	// IMPORTANT: Before adding a case here, read the FMaterialIRValueAnalyzer documentation.
	switch (Value->Kind)
	{
		EXPAND_CASE(Extern);
		EXPAND_CASE(VTPageTableRead);
		EXPAND_CASE(HardwarePartialDerivative);
		default: break;
	}

	#undef EXPAND_CASE
}
	
#endif // #if WITH_EDITOR
