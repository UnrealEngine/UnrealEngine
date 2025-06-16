// Copyright Epic Games, Inc. All Rights Reserved.

#include "Runtime/Engine/Private/Materials/MaterialIRValueAnalyzer.h"

#if WITH_EDITOR

#include "Materials/MaterialExternalCodeRegistry.h"
#include "Materials/MaterialExpressionUtils.h"
#include "Materials/MaterialIRModule.h"
#include "Materials/MaterialIRDebug.h"
#include "Materials/MaterialIR.h"
#include "Materials/MaterialIRTypes.h"
#include "Materials/MaterialIRInternal.h"
#include "Materials/MaterialInsights.h"
#include "Materials/Material.h"
#include "Materials/MaterialEnumeration.h"
#include "MaterialShared.h"
#include "Engine/Texture.h"
#include "UObject/Package.h"

static void AnalyzeExternalInput(FMaterialIRValueAnalyzer& Analyzer, MIR::FExternalInput* ExternalInput)
{
	FMaterialIRModule::FStatistics& Statistics = Analyzer.Module->GetStatistics();
	Statistics.ExternalInputUsedMask[MIR::Stage_Vertex][(int)ExternalInput->Id] = true;
	Statistics.ExternalInputUsedMask[MIR::Stage_Pixel][(int)ExternalInput->Id] = true;

	if (MIR::IsExternalInputTexCoordOrPartialDerivative(ExternalInput->Id))
	{
		int32 TexCoordIndex = MIR::ExternalInputToTexCoordIndex(ExternalInput->Id);
		Statistics.NumVertexTexCoords = FMath::Max(Statistics.NumVertexTexCoords, TexCoordIndex + 1);
		Statistics.NumPixelTexCoords = FMath::Max(Statistics.NumPixelTexCoords, TexCoordIndex + 1);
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

static void AnalyzeInStageInlineHLSL(FMaterialIRValueAnalyzer& Analyzer, MIR::FInlineHLSL* InlineHLSL, MIR::EStage Stage)
{
	if (!InlineHLSL->HasFlags(MIR::EValueFlags::HasDynamicHLSLCode))
	{
		check(InlineHLSL->ExternalCodeDeclaration != nullptr);
		const EMaterialShaderFrequency StageToMaterialFrequency = MapToMaterialShaderFrequencyOrAny(Stage);
		for (const FMaterialExternalCodeEnvironmentDefine& EnvironmentDefine : InlineHLSL->ExternalCodeDeclaration->EnvironmentDefines)
		{
			if ((int32)(EnvironmentDefine.ShaderFrequency & StageToMaterialFrequency) != 0)
			{
				Analyzer.EnvironmentDefines.Add(EnvironmentDefine.Name);
			}
		}
	}
}

static void AnalyzeInlineHLSL(FMaterialIRValueAnalyzer& Analyzer, MIR::FInlineHLSL* InlineHLSL)
{
	if (!InlineHLSL->HasFlags(MIR::EValueFlags::HasDynamicHLSLCode))
	{
		check(InlineHLSL->ExternalCodeDeclaration != nullptr);

		// Validate this external code can be used for the current material domain. Empty list implies no restriction on material domains.
		if (!InlineHLSL->ExternalCodeDeclaration->Domains.IsEmpty() &&
			InlineHLSL->ExternalCodeDeclaration->Domains.Find(Analyzer.Material->MaterialDomain) == INDEX_NONE)
		{
			FName AssetPathName = Analyzer.Material->GetOutermost()->GetFName();
			Analyzer.Module->AddError(nullptr, MaterialExpressionUtils::FormatUnsupportedMaterialDomainError(*InlineHLSL->ExternalCodeDeclaration, AssetPathName));
		}
	}
}

static int32 AcquireVTStackIndex(FMaterialIRValueAnalyzer& Analyzer, MIR::FVTPageTableRead& VTPageTableRead, int32 TextureUniformIndex, bool bGenerateFeedback)
{
	// Try to find matching VT stack entry
	const uint64 CoordinateHash = CityHash64(reinterpret_cast<const char*>(&VTPageTableRead.TexCoord), sizeof(void*));

	for (int32 VTStackIndex = 0; VTStackIndex < Analyzer.VTStacks.Num(); ++VTStackIndex)
	{
		const FMaterialIRValueAnalyzer::FVTStackEntry& VTStack = Analyzer.VTStacks[VTStackIndex];
		if (VTStack.TexCoord == VTPageTableRead.TexCoord &&
			VTStack.bGenerateFeedback == bGenerateFeedback &&
			VTStack.AddressU == VTPageTableRead.AddressU &&
			VTStack.AddressV == VTPageTableRead.AddressV)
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

	return Analyzer.CompilationOutput->UniformExpressionSet.AddVTStack(INDEX_NONE);
}

static void AnalyzeInStageVTPageTableRead(FMaterialIRValueAnalyzer& Analyzer, MIR::FVTPageTableRead* VTPageTableRead, MIR::EStage Stage)
{
	check(VTPageTableRead->TextureObject);
	MIR::FTextureObject* Texture = VTPageTableRead->TextureObject->As<MIR::FTextureObject>();
	check(Texture);

	const int32 TextureUniformIndex = (int32)Texture->Analysis_UniformParameterIndex;
	check(TextureUniformIndex >= 0);

	// Only support GPU feedback from pixel shader
	const bool bGenerateFeedback = VTPageTableRead->bEnableFeedback && Stage == MIR::Stage_Pixel;

	const int32 VTStackIndex = AcquireVTStackIndex(Analyzer, *VTPageTableRead, TextureUniformIndex, bGenerateFeedback);

	VTPageTableRead->VTStackIndex = VTStackIndex;
	VTPageTableRead->VTFeedbackRequestIndex = INDEX_NONE;

	// Acquire VT layer
	int32 VTLayerIndex = Analyzer.CompilationOutput->UniformExpressionSet.GetVTStack(VTStackIndex).FindLayer(TextureUniformIndex);
	if (VTLayerIndex == INDEX_NONE)
	{
		VTLayerIndex = Analyzer.CompilationOutput->UniformExpressionSet.AddVTLayer(VTStackIndex, TextureUniformIndex);
	}
	VTPageTableRead->VTLayerIndex = VTLayerIndex;

	// Acquire VT feedback request index
	if (bGenerateFeedback)
	{
		// Exclude current stack
		int32 VTFeedbackRequestIndex = 0;
		for (int32 VTStackSearchIndex = 0; VTStackSearchIndex + 1 < Analyzer.VTStacks.Num(); ++VTStackSearchIndex)
		{
			const FMaterialIRValueAnalyzer::FVTStackEntry& VTStack = Analyzer.VTStacks[VTStackSearchIndex];
			if (VTStack.bGenerateFeedback)
			{
				++VTFeedbackRequestIndex;
			}
		}
		VTPageTableRead->VTFeedbackRequestIndex = VTFeedbackRequestIndex;
	}
}

static void AnalyzeTextureObject(FMaterialIRValueAnalyzer& Analyzer, MIR::FTextureObject* TextureObject)
{
	EMaterialTextureParameterType ParamType = MIR::Internal::TextureMaterialValueTypeToParameterType(TextureObject->Texture->GetMaterialType());

	FMaterialTextureParameterInfo ParamInfo {
		.ParameterInfo = { "", EMaterialParameterAssociation::GlobalParameter, INDEX_NONE },
		.TextureIndex = Analyzer.Material->GetReferencedTextures().Find(TextureObject->Texture),
		.SamplerSource = SSM_FromTextureAsset, // TODO - Is this needed?
	};
			
	check(ParamInfo.TextureIndex != INDEX_NONE);

	TextureObject->Analysis_UniformParameterIndex = Analyzer.CompilationOutput->UniformExpressionSet.FindOrAddTextureParameter(ParamType, ParamInfo);
}

static void AnalyzeTextureUniformParameter(FMaterialIRValueAnalyzer& Analyzer, MIR::FUniformParameter* Parameter)
{
	UTexture* Texture = Analyzer.Module->GetParameterMetadata(Parameter->ParameterIdInModule).Value.Texture;

	FMaterialTextureParameterInfo ParamInfo {
		.ParameterInfo = Analyzer.Module->GetParameterInfo(Parameter->ParameterIdInModule),
		.TextureIndex = Analyzer.Material->GetReferencedTextures().Find(Texture),
		.SamplerSource = SSM_FromTextureAsset, // TODO - Is this needed?
		.VirtualTextureLayerIndex = 0xff,
	};

	EMaterialTextureParameterType ParamType = MIR::Internal::TextureMaterialValueTypeToParameterType(Texture->GetMaterialType());
	
	Parameter->Analysis_UniformParameterIndex = Analyzer.CompilationOutput->UniformExpressionSet.FindOrAddTextureParameter(ParamType, ParamInfo);
}

static void AnalyzePrimitiveUniformParameter(FMaterialIRValueAnalyzer& Analyzer, MIR::FUniformParameter* Parameter)
{
	FUniformExpressionSet& UniformExpressionSet = Analyzer.CompilationOutput->UniformExpressionSet;
	FMaterialParameterInfo ParameterInfo = Analyzer.Module->GetParameterInfo(Parameter->ParameterIdInModule);
	FMaterialParameterMetadata ParameterMetadata = Analyzer.Module->GetParameterMetadata(Parameter->ParameterIdInModule);

	UE::Shader::FValue DefaultValue;
	switch (ParameterMetadata.Value.Type)
	{
		case EMaterialParameterType::Scalar: DefaultValue = ParameterMetadata.Value.AsScalar(); break;
		case EMaterialParameterType::Vector: DefaultValue = ParameterMetadata.Value.AsLinearColor(); break;
		case EMaterialParameterType::DoubleVector: DefaultValue = ParameterMetadata.Value.AsVector4d(); break;
		case EMaterialParameterType::Enumeration: DefaultValue = Cast<IMaterialEnumerationProvider>(ParameterMetadata.Enumeration)->GetValueOrDefault(ParameterMetadata.Value.EnumEntry, 0); break;
		default: UE_MIR_TODO();
	}

	// TODO: GetParameterOverrideValueForCurrentFunction?

	uint32 DefaultValueOffset;
	if (!MIR::Internal::Find(Analyzer.UniformDefaultValueOffsets, DefaultValue, DefaultValueOffset))
	{
		DefaultValueOffset = UniformExpressionSet.AddDefaultParameterValue(DefaultValue);
		Analyzer.UniformDefaultValueOffsets.Add(DefaultValue, DefaultValueOffset);
	}

	Parameter->Analysis_UniformParameterIndex = UniformExpressionSet.FindOrAddNumericParameter(ParameterMetadata.Value.Type, ParameterInfo, DefaultValueOffset);

	// Make sure the parameter type is primitive
	MIR::FPrimitive PrimitiveType = Parameter->Type.GetPrimitive();

	// Only int, float and LWC parameters supported for now
	check(PrimitiveType.IsInteger() || PrimitiveType.IsAnyFloat());

	// Following code calculates GlobalComponentOffset.
	// GlobalComponentOffset is the i-th component in the array of float4s that make the uniform buffer.
	// For example a GlobalComponentOffset of 13 references PreshaderBuffer[3].y.
	// First, try to find an available sequence of free components in any previous allocation, in
	// order to reduce the number of allocations and thus preshader buffer memory footprint.
	// If the parameter type is too large and we can't find space for it in previous allocations,
	// allocate a new uniform buffer slot (a float4, 16 bytes) and put any unused component
	// in the appropriate freelist.

	uint32 GlobalComponentOffset = UINT32_MAX;
	uint32 NumComponents = PrimitiveType.NumComponents();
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
		check(UsedNumComponents == 4); 
		const uint32 SizeInBytes = PrimitiveType.IsLWC() ? 32 : 16;
		GlobalComponentOffset = UniformExpressionSet.AllocateFromUniformBuffer(SizeInBytes) / 4;
	}

	// Finally, check whether in the used slot there's any slack left, and if so, record it in the appropriate free-list.
	int NumComponentsLeft = UsedNumComponents - NumComponents;
	if (NumComponentsLeft > 0)
	{
		int LeftOverOffset = GlobalComponentOffset + NumComponents;
		Analyzer.FreeOffsetsPerNumComponents[NumComponentsLeft - 1].Push(LeftOverOffset);
	}

	// Add the parameter evaluation to the uniform data
	UniformExpressionSet.AddNumericParameterEvaluation(Parameter->Analysis_UniformParameterIndex, GlobalComponentOffset);

	if (Analyzer.Insights)
	{
		// Push information about this parameter allocation to the insights.
		FMaterialInsights::FUniformParameterAllocationInsight ParamInsight;
		ParamInsight.BufferSlotIndex = GlobalComponentOffset / 4;
		ParamInsight.BufferSlotOffset = GlobalComponentOffset % 4;
		ParamInsight.ComponentsCount = NumComponents;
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
	if (Parameter->Type.IsTexture2D())
	{
		AnalyzeTextureUniformParameter(Analyzer, Parameter);
	}
	else
	{
		check(Parameter->Type.AsPrimitive());
		AnalyzePrimitiveUniformParameter(Analyzer, Parameter);
	}
}

static void AnalyzeSetMaterialOutput(FMaterialIRValueAnalyzer& Analyzer, MIR::FSetMaterialOutput* SetMaterialOutput)
{
	if (SetMaterialOutput->Property == EMaterialProperty::MP_Normal)
	{
		if (SetMaterialOutput->HasSubgraphProperties(MIR::EGraphProperties::ReadsPixelNormal))
		{
			Analyzer.Module->AddError(nullptr, TEXT("Cannot set material attribute Normal to a value that depends on reading the pixel normal, as that would create a circular dependency."));
		}
	}
}

//////////////////////////////////////////////////////////////////////////////////////////
// FMaterialIRValueAnalyzer
//////////////////////////////////////////////////////////////////////////////////////////

void FMaterialIRValueAnalyzer::Setup(UMaterial* InMaterial, FMaterialIRModule* InModule, FMaterialCompilationOutput* InCompilationOutput, FMaterialInsights* InInsights)
{
	Material = InMaterial;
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
	for (MIR::FValue* Use : Value->GetUses())
	{
		if (Use)
		{
			Value->GraphProperties |= Use->GraphProperties;
		}
	}

	#define EXPAND_CASE(ValueType, ...) \
	case MIR::VK_##ValueType: \
	{ \
		Analyze##ValueType(*this, static_cast<MIR::F##ValueType*>(Value) , ## __VA_ARGS__); \
		break; \
	}

	// IMPORTANT: Before adding a case here, read the FMaterialIRValueAnalyzer documentation.
	switch (Value->Kind)
	{
		EXPAND_CASE(ExternalInput);
		EXPAND_CASE(TextureObject);
		EXPAND_CASE(UniformParameter);
		EXPAND_CASE(SetMaterialOutput);
		EXPAND_CASE(InlineHLSL);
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
		EXPAND_CASE(InlineHLSL);
		EXPAND_CASE(VTPageTableRead);
		default: break;
	}

	#undef EXPAND_CASE
}
	
#endif // #if WITH_EDITOR
