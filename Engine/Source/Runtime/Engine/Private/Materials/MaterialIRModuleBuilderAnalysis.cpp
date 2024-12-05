// Copyright Epic Games, Inc. All Rights Reserved.

#include "Runtime/Engine/Private/Materials/MaterialIRModuleBuilderAnalysis.h"

#if WITH_EDITOR

#include "Materials/MaterialIRModule.h"
#include "Materials/MaterialIRDebug.h"
#include "Materials/MaterialIR.h"
#include "Materials/MaterialIRTypes.h"
#include "Materials/MaterialIRInternal.h"
#include "Materials/MaterialInsights.h"
#include "MaterialShared.h"
#include "Materials/MaterialInsights.h"
#include "Engine/Texture.h"
#include "Materials/Material.h"

namespace MIR = UE::MIR;

void AnalyzeExternalInput(FAnalysisData& Data, MIR::FExternalInput* ExternalInput)
{
	 Data.Module->GetStatistics().ExternalInputUsedMask[SF_Vertex][(int)ExternalInput->Id] = true;
	 Data.Module->GetStatistics().ExternalInputUsedMask[SF_Pixel][(int)ExternalInput->Id] = true;
}

void AnalyzeTextureObject(FAnalysisData& Data, MIR::FTextureObject* TextureObject)
{
	EMaterialTextureParameterType ParamType = MIR::Internal::TextureMaterialValueTypeToParameterType(TextureObject->Texture->GetMaterialType());

	FMaterialTextureParameterInfo ParamInfo {
		.ParameterInfo = { "", EMaterialParameterAssociation::GlobalParameter, INDEX_NONE },
		.TextureIndex = Data.Material->GetReferencedTextures().Find(TextureObject->Texture),
		.SamplerSource = SSM_FromTextureAsset, // TODO - Is this needed?
	};
			
	check(ParamInfo.TextureIndex != INDEX_NONE);

	TextureObject->Analysis_UniformParameterIndex = Data.CompilationOutput->UniformExpressionSet.FindOrAddTextureParameter(ParamType, ParamInfo);
}

static void AnalyzeTextureUniformParameter(FAnalysisData& Data, MIR::FUniformParameter* Parameter)
{
	EMaterialTextureParameterType ParamType = MIR::Internal::TextureMaterialValueTypeToParameterType(Parameter->Metadata.Value.Texture->GetMaterialType());
	
	FMaterialTextureParameterInfo ParamInfo {
		.ParameterInfo = Parameter->Info,
		.TextureIndex = Data.Material->GetReferencedTextures().Find(Parameter->Metadata.Value.Texture),
		.SamplerSource = SSM_FromTextureAsset, // TODO - Is this needed?
		.VirtualTextureLayerIndex = 0xff,
	};
	
	Parameter->Analysis_UniformParameterIndex = Data.CompilationOutput->UniformExpressionSet.FindOrAddTextureParameter(ParamType, ParamInfo);
}

static void AnalyzePrimitiveUniformParameter(FAnalysisData& Data, MIR::FUniformParameter* Parameter)
{
	FUniformExpressionSet& UniformExpressionSet = Data.CompilationOutput->UniformExpressionSet;

	UE::Shader::FValue DefaultValue;
	switch (Parameter->Metadata.Value.Type)
	{
		case EMaterialParameterType::Scalar: DefaultValue = Parameter->Metadata.Value.AsScalar(); break;
		case EMaterialParameterType::Vector: DefaultValue = Parameter->Metadata.Value.AsLinearColor(); break;
		default: UE_MIR_TODO();
	}

	// TODO: GetParameterOverrideValueForCurrentFunction?

	uint32 DefaultValueOffset;
	if (!MIR::Internal::Find(Data.UniformDefaultValueOffsets, DefaultValue, DefaultValueOffset))
	{
		DefaultValueOffset = UniformExpressionSet.AddDefaultParameterValue(DefaultValue);
		Data.UniformDefaultValueOffsets.Add(DefaultValue, DefaultValueOffset);
	}

	Parameter->Analysis_UniformParameterIndex = UniformExpressionSet.FindOrAddNumericParameter(Parameter->Metadata.Value.Type, Parameter->Info, DefaultValueOffset);

	// Get the parameter type as primitive
	MIR::FPrimitiveTypePtr ParameterType = Parameter->Type->AsPrimitive();

	// Only int and float parameters supported for now (TODO)
	check(ParameterType->ScalarKind == MIR::ScalarKind_Int || ParameterType->ScalarKind == MIR::ScalarKind_Float);

	// Depending on the number of compoents this parameter has, try to find a previous allocation that may fit it.
	uint32 ParameterUniformBufferOffset = UINT32_MAX;
	uint32 NumComponents = ParameterType->GetNumComponents();
	check(NumComponents > 0);
	check(NumComponents <= 4); // Only vectors supported for now

	uint32 UsedNumComponents;

	for (UsedNumComponents = NumComponents; UsedNumComponents < 4; ++UsedNumComponents)
	{
		auto& FreeOffsetsForCurrentNumComponents = Data.FreeOffsetsPerNumComponents[UsedNumComponents - 1];

		// If there are no available slots at this nubmer of components, try with a larger one
		if (FreeOffsetsForCurrentNumComponents.IsEmpty()) {
			continue;
		}
		
		// There is space for this number `NumComponents` in a a chunk with `i` free components
		ParameterUniformBufferOffset = FreeOffsetsForCurrentNumComponents.Last();
		FreeOffsetsForCurrentNumComponents.Pop();

		break;
	}
	
	// If UsedNumComponents is 4, it means we looked for all possible components sizes (1, 2 and 3) and
	// could not find a chunk that would fit this parameter. Allocate a new chunk.
	if (UsedNumComponents >= 4) {
		check(UsedNumComponents == 4); 
		ParameterUniformBufferOffset = UniformExpressionSet.AllocateFromUniformBuffer(16);
	}

	// Finally, check whether in the used slot there's any slack left, and if so, record it in the
	// appropriate free-list.
	int NumComponentsLeft = UsedNumComponents - NumComponents;
	if (NumComponentsLeft > 0) {
		int LeftOverOffset = ParameterUniformBufferOffset + NumComponents * 4;
		Data.FreeOffsetsPerNumComponents[NumComponentsLeft - 1].Push(LeftOverOffset);
	}

	// Add the parameter evaluation to the uniform data
	UniformExpressionSet.AddNumericParameterEvaluation(Parameter->Analysis_UniformParameterIndex, ParameterUniformBufferOffset);

	if (Data.Insights)
	{
		// Push information about this parameter allocation to the insights.
		// ParameterUniformBufferOffset is the byte offset of where the parameter will be inside
		// the uniform buffer. Since the uniform buffer is an array of 4D vectors of 4-byte components,
		// we first calculate UniformComponentIndexFromStart being the offset of the allocated
		// parameter in the uniform buffer expressed in "components" by dividing the byte offset by 4 bytes.
		// From this, we can work out the index of the 4D vector in the whole uniform buffer (stored in
		// SlotInsight.UniformIndex) and the first component occupied (SlotInsight.UniformComponetOffset).
		// Currently the allocation algorithm does not spread parameters across multiple uniform 4D constants,
		// hence SlotInsight.ParameterComponentOffset is always zero.

		uint32 UniformComponentIndexFromStart = ParameterUniformBufferOffset / 4;

		FMaterialInsights::FUniformParameterAllocationInsight ParamInsight;
		ParamInsight.UniformIndex = UniformComponentIndexFromStart / 4;
		ParamInsight.FirstUniformComponent = UniformComponentIndexFromStart % 4;
		ParamInsight.FirstParameterComponent = 0; // Explained above
		ParamInsight.ComponentsCount = NumComponents;
		ParamInsight.ParameterName = Parameter->Info.Name;

		switch (ParameterType->ScalarKind)
		{
			case MIR::ScalarKind_Int: ParamInsight.ComponentType = FMaterialInsights::FUniformBufferSlotComponentType::CT_Int; break;
			case MIR::ScalarKind_Float: ParamInsight.ComponentType = FMaterialInsights::FUniformBufferSlotComponentType::CT_Float; break;
			default: UE_MIR_UNREACHABLE();
		}

		Data.Insights->UniformParameterAllocationInsights.Push(ParamInsight);
	}
}

void AnalyzeUniformParameter(FAnalysisData& Data, MIR::FUniformParameter* Parameter)
{
	if (Parameter->Type->IsObjectOfKind(MIR::ObjectKind_Texture2D))
	{
		AnalyzeTextureUniformParameter(Data, Parameter);
	}
	else
	{
		check(Parameter->Type->AsPrimitive());
		AnalyzePrimitiveUniformParameter(Data, Parameter);
	}
}

void AnalyzeValue(FAnalysisData& Data, MIR::FValue* Value)
{
	#define EXPAND_CASE(ValueType) \
	case MIR::VK_##ValueType: \
	{ \
		Analyze##ValueType(Data, static_cast<MIR::F##ValueType*>(Value)); \
		break; \
	}

	switch (Value->Kind)
	{
		EXPAND_CASE(ExternalInput);
		EXPAND_CASE(TextureObject);
		EXPAND_CASE(UniformParameter);
		default: break;
	}

	#undef EXPAND_CASE
}
	
#endif // #if WITH_EDITOR
