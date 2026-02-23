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

static void AnalyzeAnalysisError(FMaterialIRValueAnalyzer& Analyzer, MIR::FAnalysisError* AnalysisError)
{
	Analyzer.Module->AddError(AnalysisError->Expression, AnalysisError->Message.ToString());
}

static void ErrorUnlessFeatureLevelSupported(FMaterialIRModule* Module, ERHIFeatureLevel::Type RequiredFeatureLevel, const TCHAR* Message)
{
	ERHIFeatureLevel::Type FeatureLevel = Module->GetFeatureLevel();
	if (FeatureLevel < RequiredFeatureLevel)
	{
		FString FeatureLevelName;
		GetFeatureLevelName(FeatureLevel, FeatureLevelName);
		Module->AddError(nullptr, FString::Printf(TEXT("%s  Current feature level is %s."), Message, *FeatureLevelName));
	}
}

static void AnalyzeInStageHardwarePartialDerivative(FMaterialIRValueAnalyzer& Analyzer, MIR::FHardwarePartialDerivative* PartialDerivative, MIR::EStage Stage)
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

static void AnalyzeExtern(FMaterialIRValueAnalyzer& Analyzer, MIR::FExtern* Extern)
{
	MIR::FExternAnalysisContext Context = {
		.MaterialInterface = Analyzer.MaterialInterface,
		.Module = Analyzer.Module,
		.Extern_Internal = Extern,
	};  
	Extern->Analyze(Context);
}

static void AnalyzeInStageExtern(FMaterialIRValueAnalyzer& Analyzer, MIR::FExtern* Extern, MIR::EStage Stage)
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

static int32 RegisterTextureParameter(FMaterialIRValueAnalyzer& Analyzer, UObject* Texture, const FHashedMaterialParameterInfo& ParameterInfo, int32 VTLayerIndex = INDEX_NONE)
{
	check(Texture);
	check(VTLayerIndex == INDEX_NONE || (VTLayerIndex >= 0 && VTLayerIndex < UINT8_MAX));

	const FMaterialTextureParameterInfo TextureParameterInfo
	{
		.ParameterInfo = ParameterInfo,
		.TextureIndex = Analyzer.MaterialInterface->GetDefaultTextureIdx(Texture),
		.SamplerSource = SSM_FromTextureAsset,
		.VirtualTextureLayerIndex = static_cast<uint8>(VTLayerIndex == INDEX_NONE ? UINT8_MAX : VTLayerIndex),
	};
	check(TextureParameterInfo.TextureIndex != INDEX_NONE);

	const EMaterialTextureParameterType ParamType = MIR::Internal::TextureMaterialValueTypeToParameterType(MIR::Internal::GetTextureMaterialValueType(Texture));

	return Analyzer.CompilationOutput->UniformExpressionSet.FindOrAddTextureParameter(ParamType, TextureParameterInfo);
}

static void AccessTextureObject(FMaterialIRValueAnalyzer& Analyzer, MIR::FTextureObject* TextureObject)
{
	if (TextureObject->Analysis_UniformParameterIndex == INDEX_NONE)
	{
		const FHashedMaterialParameterInfo ParameterInfo{ TextureObject->Texture->GetFName(), EMaterialParameterAssociation::GlobalParameter, INDEX_NONE };
		TextureObject->Analysis_UniformParameterIndex = RegisterTextureParameter(Analyzer, TextureObject->Texture, ParameterInfo, 0);
	}
}

static void AccessRuntimeVirtualTextureObject(FMaterialIRValueAnalyzer& Analyzer, MIR::FRuntimeVirtualTextureObject* RVTextureObject)
{
	if (RVTextureObject->Analysis_UniformParameterIndex == INDEX_NONE)
	{
		const FHashedMaterialParameterInfo ParameterInfo{ RVTextureObject->RVTexture->GetFName(), EMaterialParameterAssociation::GlobalParameter, INDEX_NONE };
		RVTextureObject->Analysis_UniformParameterIndex = RegisterTextureParameter(Analyzer, RVTextureObject->RVTexture, ParameterInfo, RVTextureObject->VTLayerIndex);
	}
}

static void AccessTextureUniformParameter(FMaterialIRValueAnalyzer& Analyzer, MIR::FUniformParameter* UniformParameter)
{
	if (UniformParameter->Analysis_UniformParameterIndex == INDEX_NONE)
	{
		const FMaterialParameterValue& ParameterValue = Analyzer.Module->GetParameterMetadata(UniformParameter->ParameterIdInModule).Value;
		const FHashedMaterialParameterInfo& ParameterInfo = Analyzer.Module->GetParameterInfo(UniformParameter->ParameterIdInModule);
		UniformParameter->Analysis_UniformParameterIndex = RegisterTextureParameter(Analyzer, ParameterValue.AsTextureObject(), ParameterInfo, UniformParameter->VTLayerIndex);
	}
}

static void AccessTexture(FMaterialIRValueAnalyzer& Analyzer, MIR::FValue* TextureValue)
{
	if (MIR::FTextureObject* TextureObject = TextureValue->As<MIR::FTextureObject>())
	{
		AccessTextureObject(Analyzer, TextureObject);
	}
	else if (MIR::FRuntimeVirtualTextureObject* RVTextureObject = TextureValue->As<MIR::FRuntimeVirtualTextureObject>())
	{
		AccessRuntimeVirtualTextureObject(Analyzer, RVTextureObject);
	}
	else if (MIR::FUniformParameter* UniformParameter = TextureValue->As<MIR::FUniformParameter>())
	{
		AccessTextureUniformParameter(Analyzer, UniformParameter);
	}
	else
	{
		UE_MIR_UNREACHABLE();
	}
}

static int32 GetVTLayerIndex(MIR::FValue* TextureObject)
{
	if (MIR::FRuntimeVirtualTextureObject* RVTextureObject = TextureObject->As<MIR::FRuntimeVirtualTextureObject>())
	{
		return RVTextureObject->VTLayerIndex;
	}
	if (MIR::FUniformParameter* UniformParameter = TextureObject->As<MIR::FUniformParameter>())
	{
		return UniformParameter->VTLayerIndex;
	}
	return INDEX_NONE;
}

static int32 GetPageTableLayerIndex(MIR::FValue* TextureObject)
{
	if (MIR::FRuntimeVirtualTextureObject* RVTextureObject = TextureObject->As<MIR::FRuntimeVirtualTextureObject>())
	{
		return RVTextureObject->VTPageTableIndex;
	}
	if (MIR::FUniformParameter* UniformParameter = TextureObject->As<MIR::FUniformParameter>())
	{
		return UniformParameter->VTPageTableIndex;
	}
	return INDEX_NONE;
}

static void AnalyzeInStageVTPageTableRead(FMaterialIRValueAnalyzer& Analyzer, MIR::FVTPageTableRead* VTPageTableRead, MIR::EStage Stage)
{
	check(VTPageTableRead->TextureObject);

	AccessTexture(Analyzer, VTPageTableRead->TextureObject);
	const int32 TextureUniformIndex = VTPageTableRead->TextureObject->GetUniformParameterIndex();
	check(TextureUniformIndex >= 0);

	// Only support GPU feedback from pixel shader
	const bool bGenerateFeedback = VTPageTableRead->bEnableFeedback && Stage == MIR::Stage_Pixel;

	const int32 VTStackIndex = AcquireVTStackIndex(Analyzer, *VTPageTableRead, bGenerateFeedback);

	VTPageTableRead->VTStackIndex = VTStackIndex;

	// Check if VT layer is already known. Otherwise, acquire VT layer
	int32 VTLayerIndex = GetVTLayerIndex(VTPageTableRead->TextureObject);
	if (VTLayerIndex != INDEX_NONE)
	{
		// The layer index in the VT stack is already known, so fetch the page table from the texture object and assign it to the VT stack
		VTPageTableRead->VTPageTableIndex = GetPageTableLayerIndex(VTPageTableRead->TextureObject);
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

static void AnalyzeBranch(FMaterialIRValueAnalyzer& Analyzer, MIR::FBranch* Branch)
{
	Branch->TrueBlock = Analyzer.Module->AllocateArray<MIR::FBlock>(Analyzer.Module->GetNumEntryPoints());
	MIR::ZeroArray(Branch->TrueBlock);

	Branch->FalseBlock = Analyzer.Module->AllocateArray<MIR::FBlock>(Analyzer.Module->GetNumEntryPoints());
	MIR::ZeroArray(Branch->FalseBlock);
}

static void AnalyzeTextureRead(FMaterialIRValueAnalyzer& Analyzer, MIR::FTextureRead* TextureRead)
{
	// Ensure a uniform parameter is allocated when a texture read instruction accesses the texture.
	// Otherwise, no uniform parameter must be allocated for the texture object in case it's used for other nodes only such as texture properties.
	AccessTexture(Analyzer, TextureRead->TextureObject);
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

static uint32 FindOrAddDefaultValueOffset(FMaterialIRValueAnalyzer& Analyzer, const FMaterialParameterValue& ParameterValue)
{
	UE::Shader::FValue DefaultValue;
	switch (ParameterValue.Type)
	{
		case EMaterialParameterType::Scalar: DefaultValue = ParameterValue.AsScalar(); break;
		case EMaterialParameterType::Vector: DefaultValue = ParameterValue.AsLinearColor(); break;
		case EMaterialParameterType::DoubleVector: DefaultValue = ParameterValue.AsVector4d(); break;
		default: UE_MIR_TODO();
	}

	uint32 DefaultValueOffset = 0;
	if (!MIR::Find(Analyzer.UniformDefaultValueOffsets, DefaultValue, DefaultValueOffset))
	{
		FUniformExpressionSet& UniformExpressionSet = Analyzer.CompilationOutput->UniformExpressionSet;
		DefaultValueOffset = UniformExpressionSet.AddDefaultParameterValue(DefaultValue);
		Analyzer.UniformDefaultValueOffsets.Add(DefaultValue, DefaultValueOffset);
	}

	return DefaultValueOffset;
}

static void AnalyzePrimitiveUniformParameter(FMaterialIRValueAnalyzer& Analyzer, MIR::FUniformParameter* Parameter)
{
	FUniformExpressionSet& UniformExpressionSet = Analyzer.CompilationOutput->UniformExpressionSet;
	FMaterialParameterInfo ParameterInfo = Analyzer.Module->GetParameterInfo(Parameter->ParameterIdInModule);
	FMaterialParameterMetadata ParameterMetadata = Analyzer.Module->GetParameterMetadata(Parameter->ParameterIdInModule);

	// TODO: GetParameterOverrideValueForCurrentFunction?

	const uint32 DefaultValueOffset = FindOrAddDefaultValueOffset(Analyzer, ParameterMetadata.Value);

	Parameter->Analysis_UniformParameterIndex = UniformExpressionSet.FindOrAddNumericParameter(ParameterMetadata.Value.Type, ParameterInfo, DefaultValueOffset);

	// Make sure the parameter type is primitive
	MIR::FPrimitive PrimitiveType = Parameter->Type.GetPrimitive();

	// Only int, float and LWC parameters supported for now
	check(PrimitiveType.IsInteger() || PrimitiveType.IsAnyFloat());

	const uint32 GlobalComponentOffset = NextGlobalComponentOffset(Analyzer, PrimitiveType);

	// Add the parameter evaluation to the uniform data
	UniformExpressionSet.AddNumericParameterEvaluation(Parameter->Analysis_UniformParameterIndex, GlobalComponentOffset);

	if (Analyzer.Insights)
	{
		// Push information about this parameter allocation to the insights.
		FMaterialInsights::FUniformParameterAllocationInsight ParamInsight;
		ParamInsight.BufferSlotIndex = GlobalComponentOffset / 4;
		ParamInsight.BufferSlotOffset = GlobalComponentOffset % 4;
		ParamInsight.ComponentsCount = PrimitiveType.NumComponents();
		ParamInsight.ParameterName = ParameterInfo.Name;

		switch (PrimitiveType.ScalarKind)
		{
			case MIR::EScalarKind::Int:   ParamInsight.ComponentType = FMaterialInsights::FUniformBufferSlotComponentType::CT_Int; break;
			case MIR::EScalarKind::Float: ParamInsight.ComponentType = FMaterialInsights::FUniformBufferSlotComponentType::CT_Float; break;
			case MIR::EScalarKind::Double:   ParamInsight.ComponentType = FMaterialInsights::FUniformBufferSlotComponentType::CT_LWC; break;
			default: UE_MIR_UNREACHABLE();
		}

		Analyzer.Insights->UniformParameterAllocationInsights.Push(ParamInsight);
	}
}

static void AnalyzeUniformParameter(FMaterialIRValueAnalyzer& Analyzer, MIR::FUniformParameter* Parameter)
{
	if (!Parameter->Type.IsTexture())
	{
		check(Parameter->Type.AsPrimitive());
		AnalyzePrimitiveUniformParameter(Analyzer, Parameter);
	}
}

static void AnalyzePreshaderParameter(FMaterialIRValueAnalyzer& Analyzer, MIR::FPreshaderParameter* Parameter)
{
	FUniformExpressionSet& UniformExpressionSet = Analyzer.CompilationOutput->UniformExpressionSet;

	// Get parameter name from source parameter
	FName SourceParameterName;
	if (MIR::FUniformParameter* UniformSourceParameter = Parameter->SourceParameter->As<MIR::FUniformParameter>())
	{
		SourceParameterName = Analyzer.Module->GetParameterInfo(UniformSourceParameter->ParameterIdInModule).Name;
	}
	else if (MIR::FTextureObject* TextureObject = Parameter->SourceParameter->As<MIR::FTextureObject>())
	{
		SourceParameterName = TextureObject->Texture->GetFName();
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

static void AnalyzeSetMaterialOutput(FMaterialIRValueAnalyzer& Analyzer, MIR::FSetMaterialOutput* SetMaterialOutput)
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

static void AnalyzeMaterialParameterCollection(FMaterialIRValueAnalyzer& Analyzer, MIR::FMaterialParameterCollection* MaterialParameterCollection)
{
	int32 CollectionIndex = Analyzer.Module->FindOrAddParameterCollection(MaterialParameterCollection->Collection);
		
	if (CollectionIndex == INDEX_NONE)
	{
		Analyzer.Module->AddError(nullptr, TEXT("Material references too many MaterialParameterCollections!  A material may only reference 2 different collections."));
	}

	MaterialParameterCollection->Analysis_CollectionIndex = CollectionIndex;
}

static void AnalyzeGetVertexInterpolator(FMaterialIRValueAnalyzer& Analyzer, MIR::FGetVertexInterpolator* GetVertexInterpolator)
{
	// Record in the compilation output that the material is using vertex interpolators
	Analyzer.Module->GetCompilationOutput().bUsesVertexInterpolator = true;

	// Since this value is being analyzed it means it is actually used by the material to compute some output.
	// Push its paired set instruction to the list of vertex stage entry points to make it enabled and visible, so that it gets analyzed too.
	Analyzer.Module->GetEntryPoint(MIR::EStage::Stage_Vertex).Outputs.Push(GetVertexInterpolator->SetInstr);
}

static void AnalyzeSetVertexInterpolator(FMaterialIRValueAnalyzer& Analyzer, MIR::FSetVertexInterpolator* SetVertexInterpolator)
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
	UniformDefaultValueOffsets = {};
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
			Analyze##ValueType(*this, static_cast<MIR::F##ValueType*>(Value)); \
			break; \
		}

	// IMPORTANT: Before adding a case here, read the FMaterialIRValueAnalyzer documentation.
	switch (Value->Kind)
	{
		EXPAND_CASE(AnalysisError);
		EXPAND_CASE(MaterialParameterCollection);
		EXPAND_CASE(UniformParameter);
		EXPAND_CASE(Branch);
		EXPAND_CASE(TextureRead);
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
		AnalyzeInStage##ValueType(*this, static_cast<MIR::F##ValueType*>(Value), Stage); \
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
