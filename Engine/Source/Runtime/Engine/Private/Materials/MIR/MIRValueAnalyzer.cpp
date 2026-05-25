// Copyright Epic Games, Inc. All Rights Reserved.

#include "MIRValueAnalyzer.h"

#if WITH_EDITOR

#include "Engine/Font.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCollection.h"
#include "MaterialCachedData.h"
#include "MaterialDomain.h"
#include "MaterialShared.h"
#include "Materials/MaterialExternalCodeRegistry.h"
#include "Materials/MaterialExpressionDBufferTexture.h"
#include "Materials/MaterialExpressionUtils.h"
#include "Materials/MIR/MIRMetadataBuilder.h"
#include "Materials/MIR/MIRModule.h"
#include "Materials/MIR/MIRDebug.h"
#include "Materials/MIR/MIRValues.h"
#include "Materials/MIR/MIRTypes.h"
#include "Materials/MIR/MIRInternal.h"
#include "Materials/MaterialInsights.h"
#include "Materials/Material.h"
#include "ParameterCollection.h"
#include "ShaderCompiler.h"
#include "Shader/Preshader2.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "UObject/Package.h"
#include "VT/RuntimeVirtualTexture.h"

namespace MIR {

// Analyzer-side shorthand: resolves the source expression and subgraph that emitted Value via the
// metadata builder, then forwards to the shared reporter. Keeps analyze-time call sites compact.
static void ReportError(FValueAnalyzer& Analyzer, const FValue* Value, FString Message)
{
	const FMetadataBuilder::FValueSource Source = Analyzer.MetadataBuilder->FindValueSource(Value);
	Internal::ReportError(Analyzer.Module, Source.Expression, Source.Subgraph, MoveTemp(Message));
}

static void AnalysisError_Analyze(FValueAnalyzer& Analyzer, MIR::FAnalysisError* AnalysisError)
{
	MIR::Internal::ReportError(Analyzer.Module, AnalysisError->Expression, AnalysisError->Subgraph, AnalysisError->Message.ToString());
}

static void PartialDerivative_AnalyzeInStage(FValueAnalyzer& Analyzer, MIR::FPartialDerivative* PartialDerivative, MIR::EStage Stage)
{
	if (Stage == MIR::Stage_Vertex)
	{
		ReportError(Analyzer, PartialDerivative, FString::Printf(TEXT("Screen-space partial derivative DD%c cannot be computed in the vertex stage."), 'X' + (int32)PartialDerivative->Axis));
	}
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
		case MCT_SparseVolumeTexture: return EMaterialTextureParameterType::SparseVolume;
		default: UE_MIR_UNREACHABLE();
	}
}

// Maps a MIR analysis stage to the EShaderFrequency mask bit.
static EShaderFrequencyMask StageToShaderFrequencyMask(MIR::EStage Stage)
{
	switch (Stage)
	{
		case MIR::EStage::Stage_Vertex:		return static_cast<EShaderFrequencyMask>(1u << SF_Vertex);
		case MIR::EStage::Stage_Pixel:		return static_cast<EShaderFrequencyMask>(1u << SF_Pixel);
		case MIR::EStage::Stage_Compute:	return static_cast<EShaderFrequencyMask>(1u << SF_Compute);
	}
	checkNoEntry();
	return static_cast<EShaderFrequencyMask>(0);
}

static void Extern_Analyze(FValueAnalyzer& Analyzer, MIR::FExtern* Extern)
{
	MIR::FExternAnalysisContext Context = {
		.MaterialInterface = Analyzer.MaterialInterface,
		.Module = Analyzer.Module,
		.BuildUserData = Analyzer.BuilderUserData,
		.MetadataBuilder = Analyzer.MetadataBuilder,
		.Extern_Internal = Extern,
	};
	Extern->Analyze(Context);
}

static void Extern_AnalyzeInStage(FValueAnalyzer& Analyzer, MIR::FExtern* Extern, MIR::EStage Stage)
{
	MIR::FExternAnalysisContext Context = {
		.MaterialInterface = Analyzer.MaterialInterface,
		.Module = Analyzer.Module,
		.BuildUserData = Analyzer.BuilderUserData,
		.MetadataBuilder = Analyzer.MetadataBuilder,
		.Extern_Internal = Extern,
	};
	Extern->AnalyzeInStage(Context, Stage);
}

// Struct to hold source binding indices resolved from the virtual texture source during analysis.
// Which fields are meaningful depends on the source's ETypeKind.
struct FVTSourceBindingInfo
{
	int32 TextureUniformIndex = INDEX_NONE;
	int32 PreknownLayerIndex = INDEX_NONE;
	int32 PreknownPageTableIndex = INDEX_NONE;
	int32 PreallocatedStackTextureIndex = INDEX_NONE;
};

// Fills FVTSourceBindingInfo from the virtual texture source value based on the source's ETypeKind.
// For indirect-VT-from-collection samples (TextureUniform is an FIndirectVTFromCollection, not an FTextureUniform),
// Out is left in its default empty state since there is no per-layer UB texture parameter, and the layer index in
// TextureVirtualSample is implicitly 0 — the runtime entry value carries the layer.
static void PopulateVTSourceBindingInfo(const MIR::FVTPageTableRead& VTPageTableRead, FValueAnalyzer& Analyzer, FVTSourceBindingInfo& Out)
{
	if (VTPageTableRead.TextureUniform->IsA(MIR::VK_IndirectVTFromCollection))
	{
		// No texture-uniform binding: the source is an FIndirectVTFromCollection instruction.
		return;
	}

	const MIR::FValue* Source = VTPageTableRead.TextureUniform;
	switch (Source->Type.GetKind())
	{
		case MIR::ETypeKind::VirtualTexture:
		{
			const MIR::FTextureUniform* TexUniform = Source->GetTextureUniform();
			checkf(TexUniform, TEXT("VirtualTexture VT source must be an FTextureUniform"));
			Out.TextureUniformIndex = TexUniform->Analysis_UniformIndex;
			break;
		}
		case MIR::ETypeKind::RuntimeVirtualTexture:
		case MIR::ETypeKind::AdaptiveRuntimeVirtualTexture:
		{
			const MIR::FTextureUniform* VTUniform = Source->GetTextureUniform();
			checkf(VTUniform, TEXT("RuntimeVirtualTexture VT source must be an FTextureUniform"));
			Out.TextureUniformIndex = VTUniform->Analysis_UniformIndex;
			Out.PreknownLayerIndex = VTUniform->VTLayerIndex;
			Out.PreknownPageTableIndex = VTUniform->VTPageTableIndex;
			// Layers are determined by the RVT asset and the stack is preallocated.
			if (VTUniform->VTLayerIndex != INDEX_NONE)
			{
				Out.PreallocatedStackTextureIndex = Analyzer.MaterialInterface->GetDefaultTextureIdx(VTUniform->Texture);
				check(Out.PreallocatedStackTextureIndex != INDEX_NONE);
			}
			break;
		}
		case MIR::ETypeKind::MeshPaintVirtualTexture:
		{
			// MeshPaint has no UB-allocated texture parameter, so no info to populate.
			break;
		}
		default:
			checkf(false, TEXT("PopulateVTSourceBindingInfo: unsupported source ETypeKind"));
			break;
	}
}

static int32 AcquireVTStackIndex(FValueAnalyzer& Analyzer, MIR::FVTPageTableRead& VTPageTableRead, bool bGenerateFeedback, const FVTSourceBindingInfo& BindingInfo)
{
	// Try to find matching VT stack entry, ignoring bGenerateFeedback to share stacks.
	const MIR::ETypeKind SourceTypeKind = VTPageTableRead.TextureUniform->Type.GetKind();
	
	// Indirect-VT-from-collection sources carry their own per-collection page-table source and unpacking,
	// so two such samples can only share a stack if they reference the exact same source value.
	MIR::FValue* SourceIndirect = MIR::As<MIR::FIndirectVTFromCollection>(VTPageTableRead.TextureUniform);

	for (int32 VTStackIndex = 0; VTStackIndex < Analyzer.VTStacks.Num(); ++VTStackIndex)
	{
		FValueAnalyzer::FVTStackEntry& VTStack = Analyzer.VTStacks[VTStackIndex];

		const FMaterialVirtualTextureStack& VTStackData = Analyzer.Module->GetCompilationOutput().UniformExpressionSet.GetVTStack(VTStackIndex);
		const bool bStackIsFull =
			BindingInfo.TextureUniformIndex != INDEX_NONE &&
			VTStackData.AreLayersFull() &&
			VTStackData.FindLayer(BindingInfo.TextureUniformIndex) == INDEX_NONE;

		// TypeKind check keeps different VT variants (asset VT vs RVT vs adaptive RVT vs mesh-paint) on separate stacks
		// since they emit different HLSL, env defines, and uniform-buffer layouts.
		if (!bStackIsFull &&
			VTStack.TypeKind == SourceTypeKind &&
			VTStack.SourceTextureUniformIndirect == SourceIndirect &&
			VTStack.TexCoord == VTPageTableRead.TexCoord &&
			VTStack.AddressU == VTPageTableRead.AddressU &&
			VTStack.AddressV == VTPageTableRead.AddressV &&
			VTStack.MipValue == VTPageTableRead.MipValue &&
			VTStack.MipValueMode == VTPageTableRead.MipValueMode &&
			VTStack.bIsAdaptive == VTPageTableRead.IsAdaptive() &&
			VTStack.AspectRatio == VTPageTableRead.AspectRatio &&
			VTStack.PreallocatedStackTextureIndex == BindingInfo.PreallocatedStackTextureIndex)
		{
			VTStack.bGenerateFeedback |= bGenerateFeedback;
			return VTStackIndex;
		}
	}

	// Add new VT stack entry
	FValueAnalyzer::FVTStackEntry& VTStack = Analyzer.VTStacks.AddDefaulted_GetRef();
	VTStack.TexCoord = VTPageTableRead.TexCoord;
	VTStack.bGenerateFeedback = bGenerateFeedback;
	VTStack.AddressU = VTPageTableRead.AddressU;
	VTStack.AddressV = VTPageTableRead.AddressV;
	VTStack.MipValue = VTPageTableRead.MipValue;
	VTStack.MipValueMode = VTPageTableRead.MipValueMode;
	VTStack.bIsAdaptive = VTPageTableRead.IsAdaptive();
	VTStack.AspectRatio = VTPageTableRead.AspectRatio;
	VTStack.PreallocatedStackTextureIndex = BindingInfo.PreallocatedStackTextureIndex;
	VTStack.TypeKind = SourceTypeKind;
	VTStack.SourceTextureUniformIndirect = SourceIndirect;

	const int32 NewStackIndex = Analyzer.Module->GetCompilationOutput().UniformExpressionSet.AddVTStack(BindingInfo.PreallocatedStackTextureIndex);
	Analyzer.Module->AddVTStackTypeKind(SourceTypeKind);
	return NewStackIndex;
}

static void VTPageTableRead_AnalyzeInStage(FValueAnalyzer& Analyzer, MIR::FVTPageTableRead* VTPageTableRead, MIR::EStage Stage)
{
	check(VTPageTableRead->TextureUniform);

	FVTSourceBindingInfo BindingInfo;
	PopulateVTSourceBindingInfo(*VTPageTableRead, Analyzer, BindingInfo);

	// Only support GPU feedback from pixel shader
	const bool bGenerateFeedback = VTPageTableRead->bEnableFeedback && Stage == MIR::Stage_Pixel;

	const int32 VTStackIndex = AcquireVTStackIndex(Analyzer, *VTPageTableRead, bGenerateFeedback, BindingInfo);
	VTPageTableRead->VTStackIndex = VTStackIndex;

	FUniformExpressionSet& UniformExpressionSet = Analyzer.Module->GetCompilationOutput().UniformExpressionSet;

	// Mark the VT stack as used in this stage. Sources that contribute a per-layer texture parameter (asset-VT, RVT) also push a frequency-mask entry on that parameter.
	EShaderFrequencyMask const FrequencyMask = StageToShaderFrequencyMask(Stage);
	UniformExpressionSet.AddVTStackShaderFrequencyMask(VTStackIndex, FrequencyMask);
	if (BindingInfo.TextureUniformIndex != INDEX_NONE)
	{
		UniformExpressionSet.AddTextureShaderFrequencyMask(EMaterialTextureParameterType::Virtual, BindingInfo.TextureUniformIndex, FrequencyMask);
	}

	if (BindingInfo.PreknownLayerIndex != INDEX_NONE)
	{
		// RVT case: the layer index in the VT stack is pre-baked by the asset.
		VTPageTableRead->VTPageTableIndex = BindingInfo.PreknownPageTableIndex;
		UniformExpressionSet.SetVTLayer(VTStackIndex, BindingInfo.PreknownLayerIndex, BindingInfo.TextureUniformIndex);
	}
	else if (BindingInfo.TextureUniformIndex != INDEX_NONE)
	{
		// Asset virtual texture case: assign or reuse a layer for this texture parameter.
		int32 AcquiredVTLayerIndex = UniformExpressionSet.GetVTStack(VTStackIndex).FindLayer(BindingInfo.TextureUniformIndex);
		if (AcquiredVTLayerIndex == INDEX_NONE)
		{
			AcquiredVTLayerIndex = UniformExpressionSet.AddVTLayer(VTStackIndex, BindingInfo.TextureUniformIndex);
		}
		VTPageTableRead->VTPageTableIndex = AcquiredVTLayerIndex;
	}
	else
	{
		VTPageTableRead->VTPageTableIndex = 0;
	}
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

static void PrimitiveUniform_Analyze(FValueAnalyzer& Analyzer, MIR::FPrimitiveUniform* PrimitiveUniform)
{
	MIR::FPrimitive PrimitiveType = PrimitiveUniform->Type.GetPrimitive();
	FUniformExpressionSet& UniformExpressionSet = Analyzer.Module->GetCompilationOutput().UniformExpressionSet;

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
	else if (PrimitiveUniform->Type == MIR::FType::MakeBoolScalar())
	{
		MaterialParameterType = EMaterialParameterType::StaticSwitch;
	}
	else
	{
		ReportError(Analyzer, PrimitiveUniform, FString::Printf(TEXT("Primitive uniforms can currently only be of these types: float, float4, double4 or bool. Specified type is '%s'."), *PrimitiveUniform->Type.GetSpelling()));
		return;
	}

	// Register the numeric parameter on the Uniform Expression Set.
	// A few important remarks and findings: FindOrAddNumericParameter` API should be improved upon. It has several "leaks":
	//    - It uses MaterialParameterXXX which are front-end concepts. It should instead have its own, decoupled way to specify a uniform, and the material should keep a "binding table" between material parameters (frontend) and uniform values (backend).
	//      This binding table would be generated by the translator and stored in MaterialCompilationOutput for instance.
	//    - With the change above, the Material runtime would "push" values to the uniform buffer, rather than the latter "pulling" from the Material, in a sort of backwards direction. (Things should always go one direction, from higher level to lower level).
	//    - UE::Shader::FValue isn't great either. It encompasses ALL possible values, coupling together primitive and "objects" for no reason. FindOrAddNumericParameter should take a "PrimitiveValue" as the default as it makes no sense to specify
	//      a non primitive Value here, or, even better, take no default value at all, and delegate it to the Material runtime to provide some value, default or overriden by the user. Another example of "backwards" dependency.
	PrimitiveUniform->Analysis_UniformIndex = UniformExpressionSet.FindOrAddNumericParameter(MaterialParameterType, { FName(PrimitiveUniform->Name), PrimitiveUniform->Association, PrimitiveUniform->LayerIndex }, DefaultValueOffset);

	// Allocate the space for the parameter on the uniform buffer.
	int32 PreshaderIndex = Analyzer.Preshader->AddValueInfo(PrimitiveUniform);
	 
	// Add the parameter evaluation to the uniform data.  Note that we don't know the used component count until the entire
	// tree has been processed, so the final component count is filled in during fixup.
	int32 ComponentCount = (MaterialParameterType == EMaterialParameterType::Vector || MaterialParameterType == EMaterialParameterType::DoubleVector) ? 4 : 1;
	UniformExpressionSet.AddNumericParameterEvaluation(PrimitiveUniform->Analysis_UniformIndex, PreshaderIndex, ComponentCount);
}

static int32 RegisterTextureUniform(
	FValueAnalyzer& Analyzer, 
	FName Name, 
	UObject* TextureObject, 
	EMaterialValueType TextureValueType, 
	int32 VTLayerIndex,
	EMaterialParameterAssociation Association = EMaterialParameterAssociation::GlobalParameter, int32 LayerIndex = INDEX_NONE)
{
	check(VTLayerIndex <= UINT8_MAX);

	// TODO: TextureIndex should *not* rely on MaterialInterface->GetDefaultTextureIdx, as this relies on CachedExpressionData which
	//       should be removed entirely. Instead, we should investigate what this TextureIndex is, and instead determine it here directly.
	const FMaterialTextureParameterInfo TextureParameterInfo
	{
		.ParameterInfo            = { Name, Association, LayerIndex },
		.TextureIndex             = Analyzer.MaterialInterface->GetDefaultTextureIdx(TextureObject),
		.SamplerSource            = SSM_FromTextureAsset,
		.VirtualTextureLayerIndex = (uint8)VTLayerIndex,
	};

	check(TextureParameterInfo.TextureIndex != INDEX_NONE);

	const EMaterialTextureParameterType ParamType = TextureMaterialValueTypeToParameterType(TextureValueType);
	return Analyzer.Module->GetCompilationOutput().UniformExpressionSet.FindOrAddTextureParameter(ParamType, TextureParameterInfo);
}

static int32 RegisterTextureExternalUniform(FValueAnalyzer& Analyzer, UTexture* TextureObject)
{
	// It should not be possible to have nullptr here as we fail before translation
	check(TextureObject);

	const FMaterialExternalTextureParameterInfo ExternalTextureInfo
	{
		.ExternalTextureGuid = TextureObject->GetExternalTextureGuid(),
		.SourceTextureIndex = Analyzer.MaterialInterface->GetDefaultTextureIdx(TextureObject),
	};

	return Analyzer.Module->GetCompilationOutput().UniformExpressionSet.FindOrAddExternalTextureParameter(ExternalTextureInfo);
}

static void TextureCollectionUniform_Analyze(FValueAnalyzer& Analyzer, MIR::FTextureCollectionUniform* TextureCollectionUniform)
{
	UTextureCollection* Collection = TextureCollectionUniform->TextureCollection;
	if (!Collection)
	{
		ReportError(Analyzer, TextureCollectionUniform, TEXT("Missing texture collection."));
		return;
	}

	TConstArrayView<TObjectPtr<UTextureCollection>> RefCollections = Analyzer.MaterialInterface->GetReferencedTextureCollections();
	const int32 TextureCollectionIndex = RefCollections.Find(Collection);
	if (TextureCollectionIndex == INDEX_NONE)
	{
		ReportError(Analyzer, TextureCollectionUniform, FString::Printf(TEXT("Could not resolve referenced texture collection '%s'."), *Collection->GetName()));
		return;
	}

	FMaterialTextureCollectionParameterInfo Info;
	Info.ParameterInfo = FMemoryImageMaterialParameterInfo(FName(TextureCollectionUniform->ParameterName), TextureCollectionUniform->Association, TextureCollectionUniform->LayerIndex);
	Info.TextureCollectionIndex = TextureCollectionIndex;
	Info.bIsVirtualCollection = TextureCollectionUniform->bIsVirtualCollection;
#if WITH_EDITORONLY_DATA
	Info.ShaderFrequencyMask = static_cast<EShaderFrequencyMask>(0);
#endif

	FUniformExpressionSet& UES = Analyzer.Module->GetCompilationOutput().UniformExpressionSet;
	TextureCollectionUniform->Analysis_UniformIndex = UES.FindOrAddTextureCollectionParameter(Info);
	int32& TypePrefixCounter = TextureCollectionUniform->bIsVirtualCollection ? Analyzer.NextVirtualCollectionTypePrefix : Analyzer.NextNonVirtualCollectionTypePrefix;
	TextureCollectionUniform->Analysis_TypePrefixIndex = TypePrefixCounter++;

	if (TextureCollectionUniform->bIsVirtualCollection)
	{
		// The Material UB layout for virtual collections includes a packed-uniforms block whose presence is
		// gated by this define. See IndirectVirtualTextureCommon.ush.
		Analyzer.Module->AddIntegerEnvironmentDefine(FName(TEXT("TEXTURE_COLLECTION_PACKED_UNIFORMS")), 1);
	}
}

static void TextureCollectionUniform_AnalyzeInStage(FValueAnalyzer& Analyzer, MIR::FTextureCollectionUniform* TextureCollectionUniform, MIR::EStage Stage)
{
	if (TextureCollectionUniform->Analysis_UniformIndex < 0)
	{
		return;
	}
	Analyzer.Module->GetCompilationOutput().UniformExpressionSet.AddTextureCollectionShaderFrequencyMask(
		TextureCollectionUniform->Analysis_UniformIndex,
		StageToShaderFrequencyMask(Stage)
	);
}

static void TextureUniform_Analyze(FValueAnalyzer& Analyzer, MIR::FTextureUniform* TextureUniform)
{
	if (TextureUniform->Type.IsRuntimeVirtualTexture())
	{
		// RVT: layer index is baked by the asset.
		TextureUniform->Analysis_UniformIndex = RegisterTextureUniform(Analyzer, FName(TextureUniform->Name), TextureUniform->Texture, MCT_TextureVirtual, TextureUniform->VTLayerIndex, TextureUniform->Association, TextureUniform->LayerIndex);
		return;
	}
	if (TextureUniform->Type.IsSparseVolumeTexture())
	{
		TextureUniform->Analysis_UniformIndex = RegisterTextureUniform(Analyzer, FName(TextureUniform->Name), TextureUniform->Texture, MCT_SparseVolumeTexture, UINT8_MAX, TextureUniform->Association, TextureUniform->LayerIndex);
		return;
	}

	UTexture* AssetTexture = Cast<UTexture>(TextureUniform->Texture);
	check(AssetTexture);
	EMaterialValueType TextureValueType = AssetTexture->GetMaterialType();
	if (TextureValueType == MCT_TextureVirtual && !TextureUniform->Type.IsVirtualTexture())
	{
		// Downgrade virtual texture to regular texture when virtual texture support is disabled.
		TextureValueType = MCT_Texture2D;
	}
	if (TextureValueType == MCT_TextureExternal)
	{
		TextureUniform->Analysis_UniformIndex = RegisterTextureExternalUniform(Analyzer, AssetTexture);
	}
	else
	{
		TextureUniform->Analysis_UniformIndex = RegisterTextureUniform(Analyzer, FName(TextureUniform->Name), TextureUniform->Texture, TextureValueType, UINT8_MAX, TextureUniform->Association, TextureUniform->LayerIndex);
	}
}

static void PreshaderParameter_Analyze(FValueAnalyzer& Analyzer, MIR::FPreshaderParameter* Parameter)
{
	FUniformExpressionSet& UniformExpressionSet = Analyzer.Module->GetCompilationOutput().UniformExpressionSet;

	// Get parameter name from source parameter
	FName SourceParameterName;
	EMaterialParameterAssociation SourceAssociation = EMaterialParameterAssociation::GlobalParameter;
	int32 SourceLayerIndex = INDEX_NONE;
	if (MIR::FTextureUniform* TextureUniform = Parameter->SourceParameter->As<MIR::FTextureUniform>())
	{
		SourceParameterName = FName{ TextureUniform->Name };
		SourceAssociation = TextureUniform->Association;
		SourceLayerIndex = TextureUniform->LayerIndex;
	}
	else
	{
		SourceParameterName = NAME_None;
	}

	// Make sure the parameter type is primitive
	MIR::FPrimitive PrimitiveType = Parameter->Type.GetPrimitive();

	// Only int, float and LWC parameters supported for now
	check(PrimitiveType.IsInteger() || PrimitiveType.IsAnyFloat());

	// Get Preshader2 type, and if it's an RVT double parameter, convert its type as LWC.  These are never read by
	// other non-uniforms, and so are directly stored as LWC by the op.
	EPreshader2Type Preshader2Type = FPreshaderEmitter::ToPreshader2Type(PrimitiveType.ScalarKind);

	if (Parameter->Opcode == EPreshader2Opcode::RuntimeVirtualTextureUniform && Preshader2Type == EPreshader2Type::Double)
	{
		Preshader2Type = EPreshader2Type::LWC;
	}

	int32 PreshaderIndex = Analyzer.Preshader->AddValueInfo(Parameter);

	const FHashedMaterialParameterInfo HashedSourceParameterInfo{ SourceParameterName, SourceAssociation, SourceLayerIndex };

	// UniformIndex argument only applies for RuntimeVirtualTextureUniform, but it's harmless to pass it in regardless.
	UE::Preshader2::EmitTextureOp(Analyzer.Preshader->Data, Parameter->Opcode,
		Preshader2Type, (uint8)PrimitiveType.NumComponents(), (uint16)PreshaderIndex,
		HashedSourceParameterInfo, Parameter->TextureIndex, Parameter->Payload.UniformIndex);
}

static void SetMaterialOutput_Analyze(FValueAnalyzer& Analyzer, MIR::FSetMaterialOutput* SetMaterialOutput)
{
	// If this output is evaluated in the vertex stage, ensure its input is also valid there.
	// Inputs marked "PixelStageOnly" cannot be used when generating vertex-stage code
	if (SetMaterialOutput->Frequency == MIR::EMaterialOutputFrequency::PerVertex && SetMaterialOutput->Arg->HasGraphProperties(MIR::EGraphProperties::PixelStageOnly, Analyzer.CurrentEntryPointIndex))
	{
		ReportError(Analyzer, SetMaterialOutput->Arg, FString::Printf(TEXT("Input to output '%s' is not available during the vertex stage."), *SetMaterialOutput->Name));
		return;
	}

	// Normal output cannot read the pixel normal
	if (SetMaterialOutput->Property == EMaterialProperty::MP_Normal && SetMaterialOutput->HasGraphProperties(MIR::EGraphProperties::ReadsPixelNormal, Analyzer.CurrentEntryPointIndex))
	{
		ReportError(Analyzer, SetMaterialOutput->Arg, TEXT("Cannot set material attribute %s to a value that depends on reading the pixel normal, as that would create a circular dependency."));
		return;
	}

	// Register the material output argument into the module. This "declares" the final output value of a material property.
	if (SetMaterialOutput->Property < MP_MaterialAttributes)
	{
		Analyzer.Module->SetPropertyValue(SetMaterialOutput->Property, SetMaterialOutput->Arg);
	}
}

static void MaterialParameterCollection_Analyze(FValueAnalyzer& Analyzer, MIR::FMaterialParameterCollection* MaterialParameterCollection)
{
	int32 CollectionIndex = Analyzer.Module->FindOrAddParameterCollection(MaterialParameterCollection->Collection);
		
	if (CollectionIndex == INDEX_NONE)
	{
		ReportError(Analyzer, MaterialParameterCollection, TEXT("Material references too many MaterialParameterCollections!  A material may only reference 2 different collections."));
	}

	MaterialParameterCollection->Analysis_CollectionIndex = CollectionIndex;
}

static void GetVertexInterpolator_Analyze(FValueAnalyzer& Analyzer, MIR::FGetVertexInterpolator* GetVertexInterpolator)
{

	// GetVertexInterpolator is intrinsically pixel-only. Stamp the property onto every entry point so that any walk reaching
	// this value carries the flag upward, regardless of which entry point happens to discover it first.
	GetVertexInterpolator->SetGraphProperties(MIR::EGraphProperties::PixelStageOnly);

	// Record in the compilation output that the material is using vertex interpolators
	Analyzer.Module->GetCompilationOutput().bUsesVertexInterpolator = true;

	// Since this value is being analyzed it means it is actually used by the material to compute some output.
	// Push its paired set instruction to the list of vertex stage entry points to make it enabled and visible, so that it gets analyzed too.
	Analyzer.Module->GetEntryPoint(MIR::EStage::Stage_Vertex).Outputs.Push(GetVertexInterpolator->SetInstr);
}

static void SetVertexInterpolator_Analyze(FValueAnalyzer& Analyzer, MIR::FSetVertexInterpolator* SetVertexInterpolator)
{
	int32& NumInterpRegisters = Analyzer.Module->GetStatistics().NumUsedVertexInterpolatorFloatRegisters;

	// Allocate the appropriat number of slots (float scalars) used by this interpolator.
	SetVertexInterpolator->Analysis_BaseInterpolatorFloatRegister = NumInterpRegisters;
	NumInterpRegisters += SetVertexInterpolator->Arg->Type.GetPrimitive().NumComponents();

	// Validate that not too many interpolators are being used.
	// NumInterpRegisters tracks float scalars and the codegen packs two scalars per float2
	// TexCoord entry, so the budget is 16 entries * 2 = 32 scalars.
	// @massimo.tristano todo: expose a way to control the maximum number of interpolators.
	const int32 MaxNumVertexInterpolatorScalars = 8 * 2 * 2;
	if (NumInterpRegisters > MaxNumVertexInterpolatorScalars)
	{
		ReportError(Analyzer, SetVertexInterpolator, FString::Printf(TEXT("Maximum number of vertex interpolator scalars exceeded (%d / %d)."), NumInterpRegisters, MaxNumVertexInterpolatorScalars));
		return;
	}
}

static void Call_Analyze(FValueAnalyzer& Analyzer, MIR::FCall* Call)
{
	if (Call->Function->UniqueId == 0)
	{
		const MIR::FFunctionHLSL* FunctionHLSL = static_cast<const MIR::FFunctionHLSL*>(Call->Function);
		Analyzer.Module->AddFunctionHLSL(FunctionHLSL);
		uint32 UniqueId = Analyzer.Module->GetFunctionHLSLs().Num();
		check(UniqueId <= UINT16_MAX);
		Call->Function->UniqueId = UniqueId;
	}
}

static void Call_AnalyzeInStage(FValueAnalyzer& Analyzer, MIR::FCall* Call, MIR::EStage Stage)
{
	Call->Function->Analysis_CallStageMask |= MIR::StageToMask(Stage);
}

static void TextureUniform_AnalyzeInStage(FValueAnalyzer& Analyzer, MIR::FTextureUniform* TextureUniform, MIR::EStage Stage)
{
	EMaterialTextureParameterType ParamType;
	switch (TextureUniform->Type.GetKind())
	{
		case MIR::ETypeKind::Texture2D:			    ParamType = EMaterialTextureParameterType::Standard2D;   break;
		case MIR::ETypeKind::TextureCube:		    ParamType = EMaterialTextureParameterType::Cube;         break;
		case MIR::ETypeKind::Texture2DArray:	    ParamType = EMaterialTextureParameterType::Array2D;      break;
		case MIR::ETypeKind::TextureCubeArray:	    ParamType = EMaterialTextureParameterType::ArrayCube;    break;
		case MIR::ETypeKind::Texture3D:			    ParamType = EMaterialTextureParameterType::Volume;       break;
		case MIR::ETypeKind::SparseVolumeTexture:   ParamType = EMaterialTextureParameterType::SparseVolume; break;
		case MIR::ETypeKind::VirtualTexture:	    ParamType = EMaterialTextureParameterType::Virtual;      break;
		case MIR::ETypeKind::RuntimeVirtualTexture: ParamType = EMaterialTextureParameterType::Virtual;      break;
		default:
			return;
	}

	Analyzer.Module->GetCompilationOutput().UniformExpressionSet.AddTextureShaderFrequencyMask(
		ParamType,
		TextureUniform->Analysis_UniformIndex,
		StageToShaderFrequencyMask(Stage)
	);
}


// Returns whether Value is a preshader candidate: uniform and non-constant. Pure constants are
// emitted as HLSL literals directly and do not need preshader bytecode; non-uniform values are
// evaluated per-invocation on the GPU and thus are not preshaders either.
// Texture uniforms are excluded because they are bound through texture parameter slots, not the preshader scalar buffer.
static bool IsPreshaderCandidate(const MIR::FValue* Value)
{
	return Value
		&& Value->HasFlags(MIR::EValueFlags::Uniform)
		&& !Value->IsConstant()
		&& !Value->IsA(MIR::VK_TextureUniform)
		&& !Value->IsA(MIR::VK_TextureCollectionUniform);
}

// Marks the given value as PreshaderOut: it is a uniform value directly consumed by at least one
// non-uniform value, so its result must be visible to the GPU through a uniform buffer slot.
// PreshaderOut is additive with Preshader (it does not clear it): every PreshaderOut is also a
// Preshader since it is evaluated on the CPU-side preshader. Called for uniform uses of a non-uniform
// value, i.e. on the fringe of the uniform subgraph.
static void MarkPreshaderOut(FPreshaderEmitter* Preshader, MIR::FValue* Value)
{
	if (!IsPreshaderCandidate(Value) || Value->HasFlags(MIR::EValueFlags::PreshaderOut))
	{
		return;
	}

	Value->SetFlags(MIR::EValueFlags::PreshaderOut);

	// If this is an alias, mark the underlying value as PreshaderOut as well.  This may waste some space in the output buffer
	// if there is a mix of used and unused components, but this is assumed to be rare, and we want to err on the side of avoiding
	// the need to generate extra move opcodes, to save CPU perf.
	if (Value->Analysis_PreshaderOffset)
	{
		if (MIR::FValue* Alias = Preshader->ValueInfos[Value->Analysis_PreshaderOffset].Alias)
		{
			Alias->SetFlags(MIR::EValueFlags::PreshaderOut);
		}
	}

	// Composite is emitted here, as their emission is deferred, assuming composites will often be folded into operators or
	// dead stripped by the trivial tail swizzle optimization, unless there is a case where the final result actually needs
	// to be available on the GPU (the case we are encountering here).
	if (!Value->Analysis_PreshaderOffset)
	{
		// All other preshader compatible child expressions should already have been processed.
		MIR::FComposite* Composite = Value->As<MIR::FComposite>();
		check(Composite);
		Preshader->EmitComposite(Composite);
	}
}

// Trivial Tail Swizzle optimization -- if this use is a swizzle (Composite of Subscripts all pointing to the same
// vector input value, or all identical values), we want to mark that underlying value as "PreshaderOut" rather than
// this one.  This prevents trivial tail swizzles from generating extra CPU preshader opcodes, given that swizzle on
// load is free.  For example, this is a common pattern that occurs when 3 components of a vector param are fetched:
//
//     _0 = Composite( Subscript(Param,0), Subscript(Param,1), Subscript(Param,2) );
//
// We're trying to avoid this generating an ".xyz" swizzle on the CPU.  For this example, the swizzle has the same
// order of components, but this optimization also applies if the components are reordered.  We want to apply this
// optimization here, to simplify downstream logic, which may involve multiple passes over the tree.  We can also
// accept constants as any of the parameters, as swizzling in a constant is also free.
static bool ApplyTrivialTailSwizzle(FPreshaderEmitter* Preshader, MIR::FValue* Value)
{
	if (Value->HasFlags(MIR::EValueFlags::TrivialTailSwizzle))
	{
		return true;
	}

	MIR::FComposite* Composite{};
	if (!Value->Type.IsVector() || Value->GetUses().IsEmpty() || !(Composite = Value->As<MIR::FComposite>()))
	{
		return false;
	}

	// A Subscript aliases its underlying Arg, anything else aliases itself. Constants are free to swizzle in.
	// The composite is a trivial tail swizzle if every non-constant component aliases the same source.
	// Null component slots are produced by the Branch composite-stripping optimization to mark "this attribute is
	// shared between the two arms and lives on the parent result instead", so they don't constrain the source either.
	MIR::FValue* SourceAlias = nullptr;
	for (MIR::FValue* Component : Composite->GetComponents())
	{
		if (!Component || Component->As<MIR::FConstant>())
		{
			continue;
		}

		// A Subscript aliases its underlying Arg, anything else aliases itself.
		MIR::FSubscript* ComponentAsSubscript = Component->As<MIR::FSubscript>();
		MIR::FValue* ComponentAlias = ComponentAsSubscript ? ComponentAsSubscript->Arg : Component;

		// Anchor the expected source on the first non-constant component.
		if (!SourceAlias)
		{
			SourceAlias = ComponentAlias;
		}
		// Any disagreeing alias means this composite is not a pure swizzle of a single source.
		else if (SourceAlias != ComponentAlias)
		{
			return false;
		}
	}

	// Push GPU materialization onto the source so this composite degenerates to a free swizzle.
	if (SourceAlias)
	{
		MarkPreshaderOut(Preshader, SourceAlias);
	}

	// Tag the composite so downstream codegen knows to emit it as a swizzle on its source rather than a real value.
	Composite->SetFlags(MIR::EValueFlags::TrivialTailSwizzle);
	return true;
}

static void AnalyzeForPreshader(FPreshaderEmitter* Preshader, MIR::FValue* Value) 
{
	MIR::FSubscript* ValueAsSubscript = Value->As<MIR::FSubscript>();
	for (MIR::FValue* Use : Value->GetUses())
	{
		if (!Use)
		{
			continue;
		}

		// GetUses() returns every dependency of Value, but dead slots of an aggregate Composite
		// (e.g. unused MaterialAttributes components) were pruned upstream and never analyzed.
		// EmitValue assigns a non-zero Analysis_PreshaderOffset to every value it analyzes.
		// Composites are the one exception, as their emission is deferred. So a non-Composite
		// still sitting at offset zero is a pruned dead slot and must be skipped.
		if (Use->Analysis_PreshaderOffset == 0 && !Use->IsA(MIR::VK_Composite))
		{
			continue;
		}

		// Updated used component mask of uniform values.  Can't be done in UniformParameter_Analyze, because it needs
		// access to the parent Value to fetch its subscript index.
		if (MIR::FPrimitiveUniform* UseAsPrimitiveUniform = Use->As<MIR::FPrimitiveUniform>())
		{
			UseAsPrimitiveUniform->Analysis_ComponentMask |=
				Use->Type.IsScalar() ? 1 << 0
				: ValueAsSubscript   ? 1 << FMath::Clamp(ValueAsSubscript->Index, 0, 3)
				: 0xf;
		}

		// If this value is not Uniform, each of its uniform uses is on the fringe of the uniform subgraph
		// and must be materialized for the GPU as PreshaderOut. Skip if the trivial tail swizzle
		// optimization applied.
		if (!Value->HasFlags(MIR::EValueFlags::Uniform) && IsPreshaderCandidate(Use))
		{
			if (!ApplyTrivialTailSwizzle(Preshader, Use))
			{
				MarkPreshaderOut(Preshader, Use);
			}
		}
	}

	// Every preshader candidate (uniform non-constant value) is evaluated on the CPU-side preshader and
	// receives the Preshader flag. Values on the fringe also get PreshaderOut additively (set earlier
	// via MarkPreshaderOut). Pure constants are emitted as HLSL literals and need no preshader.
	if (IsPreshaderCandidate(Value))
	{
		Value->SetFlags(MIR::EValueFlags::Preshader);
		Preshader->EmitValue(Value);
	}
}

//////////////////////////////////////////////////////////////////////////////////////////
// FValueAnalyzer
//////////////////////////////////////////////////////////////////////////////////////////

// Resolve EPrecisionFlags::Analysis_Half for a single value, given that all of its inputs have already been
// resolved by earlier Analyze() calls in dependency order.  FullRequested or HalfRequested is set on resolved
// values so it can be propagated to subsequent uses.
static void ResolveAnalysisPrecision(MIR::FValue* Value, bool bDefaultParametersHalf)
{
	// Half precision only applies to 32-bit float values. Bools, integers, and doubles (LWC) stay full.
	if (!Value->Type.IsFloat())
	{
		return;
	}

	// Explicitly marked as full precision, no further action needed.
	if (EnumHasAnyFlags(Value->PrecisionFlags, MIR::EPrecisionFlags::FullRequested))
	{
		return;
	}

	// Explicitly marked as half precision, set Analysis_Half and no further action needed.
	if (EnumHasAnyFlags(Value->PrecisionFlags, MIR::EPrecisionFlags::HalfRequested))
	{
		Value->Flags |= MIR::EValueFlags::Analysis_Half;
		return;
	}

	// Inherit precision from uses.
	bool bHasFullRequest = false;
	bool bHasHalfRequest = false;

	if (const MIR::FTextureRead* TextureRead = Value->As<MIR::FTextureRead>())
	{
		// Texture read instructions only inherit precision from their texture object operand.  Other inputs
		// (especially TexCoord) should not propagate their precision.
		const MIR::EPrecisionFlags TexFlags = TextureRead->TextureUniform->PrecisionFlags;
		bHasFullRequest = EnumHasAnyFlags(TexFlags, MIR::EPrecisionFlags::FullRequested);
		bHasHalfRequest = EnumHasAnyFlags(TexFlags, MIR::EPrecisionFlags::HalfRequested);
	}
	else
	{
		for (const MIR::FValue* Use : Value->GetUses())
		{
			// For now, only propagate precision for uniforms.
			if (!Use || !Use->HasFlags(MIR::EValueFlags::Uniform))
			{
				continue;
			}

			// Skip texture resources: their precision markup is consumed exclusively by FTextureRead above.  This check
			// specifically prevents precision markup from propagating to FPreshaderParameter (TextureSize / TexelSize).
			// If the user wants to override the precision of those, they can separately mark them up.
			if (Use->Type.IsTexture() || Use->Type.IsRuntimeVirtualTexture() || Use->Type.IsSparseVolumeTexture())
			{
				continue;
			}

			bHasFullRequest |= EnumHasAnyFlags(Use->PrecisionFlags, MIR::EPrecisionFlags::FullRequested);
			bHasHalfRequest |= EnumHasAnyFlags(Use->PrecisionFlags, MIR::EPrecisionFlags::HalfRequested);
		}
	}

	bool bResolvedHalf;
	if (bHasFullRequest)
	{
		bResolvedHalf = false;
	}
	else if (bHasHalfRequest)
	{
		bResolvedHalf = true;
	}
	else if (Value->Kind == MIR::VK_PreshaderParameter)
	{
		// Preshader parameters are things like texture sizes and runtime virtual texture uniforms.  Default those to full precision.
		bResolvedHalf = false;
	}
	else
	{
		// Parameters default to half if bDefaultParametersHalf is set, while texture reads always default to half.
		bResolvedHalf = (bDefaultParametersHalf && Value->Kind == MIR::VK_PrimitiveUniform) || Value->Kind == MIR::VK_TextureRead;
	}

	if (bResolvedHalf)
	{
		Value->PrecisionFlags |= MIR::EPrecisionFlags::HalfRequested;
		Value->Flags |= MIR::EValueFlags::Analysis_Half;
	}
	else if (bHasFullRequest)
	{
		Value->PrecisionFlags |= MIR::EPrecisionFlags::FullRequested;
	}
}

void FValueAnalyzer::Analyze(MIR::FValue* Value)
{
	#define EXPAND_CASE(ValueType) \
		case MIR::VK_##ValueType: \
		{ \
			ValueType##_Analyze(*this, static_cast<MIR::F##ValueType*>(Value)); \
			break; \
		}

	// IMPORTANT: Before adding a case here, read the FValueAnalyzer documentation.
	switch (Value->Kind)
	{
		EXPAND_CASE(AnalysisError);
		EXPAND_CASE(MaterialParameterCollection);
		EXPAND_CASE(PrimitiveUniform);
		EXPAND_CASE(TextureUniform);
		EXPAND_CASE(TextureCollectionUniform);
		EXPAND_CASE(PreshaderParameter);
		EXPAND_CASE(SetMaterialOutput);
		EXPAND_CASE(Extern);
		EXPAND_CASE(GetVertexInterpolator);
		EXPAND_CASE(SetVertexInterpolator);
		EXPAND_CASE(Call);
		default: break;
	}

	#undef EXPAND_CASE

	// Precision resolution must run before AnalyzeForPreshader so that the preshader fixup pass downstream
	// (FPreshaderEmitter::PreshaderFixup) can see Analysis_Half on PreshaderOut values to split the buffer
	// into full and half regions.
	ResolveAnalysisPrecision(Value, bDefaultParametersHalf);

	AnalyzeForPreshader(Preshader, Value);
}

void FValueAnalyzer::AnalyzeInStage(MIR::FValue* Value, MIR::EStage Stage)
{
	#define EXPAND_CASE(ValueType) \
	case MIR::VK_##ValueType: \
	{ \
		ValueType##_AnalyzeInStage(*this, static_cast<MIR::F##ValueType*>(Value), Stage); \
		break; \
	}

	// IMPORTANT: Before adding a case here, read the FValueAnalyzer documentation.
	switch (Value->Kind)
	{
		EXPAND_CASE(Extern);
		EXPAND_CASE(PartialDerivative);
		EXPAND_CASE(Call);
		EXPAND_CASE(TextureUniform);
		EXPAND_CASE(TextureCollectionUniform);
		EXPAND_CASE(VTPageTableRead);
		default: break;
	}

	#undef EXPAND_CASE
}

} // namespace MIR

#endif // #if WITH_EDITOR
