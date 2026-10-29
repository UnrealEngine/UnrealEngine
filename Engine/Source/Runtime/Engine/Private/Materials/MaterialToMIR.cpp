// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Materials/MaterialToMIR.h"
#include "Materials/MaterialToMIRVirtualTexture.h"
#include "Materials/MIR/MIREmitter.h"
#include "Materials/MIR/MIRModule.h"
#include "Materials/MIR/MIRValues.h"
#include "Materials/MIR/MIRExtern.h"
#include "Materials/MIRToHLSLTranslator.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialExpressionReroute.h"
#include "Materials/MaterialExpressionNamedReroute.h"
#include "Materials/MaterialExpressionStaticBoolParameter.h"
#include "Materials/MaterialSharedPrivate.h"
#include "Materials/MaterialExternalCodeRegistry.h"
#include "Materials/MaterialStaticSwitchBranchOverrideRegistry.h"
#include "Engine/Texture.h"
#include "Engine/TextureCollection.h"
#include "MaterialShared.h"
#include "SceneTypes.h"
#include "StaticParameterSet.h"

namespace MaterialToMIR
{

static bool TryGetRerouteInput(UMaterialExpressionRerouteBase* Reroute, FExpressionInput& OutInput)
{
	if (UMaterialExpressionReroute* SimpleReroute = Cast<UMaterialExpressionReroute>(Reroute))
	{
		OutInput = SimpleReroute->Input;
		return true;
	}
	if (UMaterialExpressionNamedRerouteDeclaration* Declaration = Cast<UMaterialExpressionNamedRerouteDeclaration>(Reroute))
	{
		OutInput = Declaration->Input;
		return true;
	}
	if (UMaterialExpressionNamedRerouteUsage* Usage = Cast<UMaterialExpressionNamedRerouteUsage>(Reroute))
	{
		if (Usage->IsDeclarationValid())
		{
			OutInput = Usage->Declaration->Input;
			return true;
		}
	}
	return false;
}

MIR::FValueRef CheckInputIsConnected(MIR::FEmitter& Em, FExpressionInput& Input, const TCHAR* InputName)
{
	// Iteratively trace through reroute nodes to find the real connected expression.
	FExpressionInput TracedInput = Input;
	TArray<const UMaterialExpression*, TInlineAllocator<4>> Visited;
	while (UMaterialExpressionRerouteBase* Reroute = Cast<UMaterialExpressionRerouteBase>(TracedInput.Expression))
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
		return Em.Errorf(TEXT("Input '%s' must be connected."), InputName);
	}
	return {};
}

MIR::FValueRef CompileWithDefaultFloat(MIR::FEmitter& Em, const FExpressionInput* Input, float Default)
{
	MIR::FValueRef Value = Em.TryInput(Input);
	return Value ? Value : Value.To(Em.ConstantFloat(Default));
}

MIR::FValueRef CompileWithDefaultBool(MIR::FEmitter& Em, const FExpressionInput* Input, bool Default)
{
	MIR::FValueRef Value = Em.TryInput(Input);
	return Value ? Value : Value.To(Em.ConstantBool(Default));
}

MIR::FValueRef EmitViewportUV(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ViewportUV"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitCameraVector(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("CameraVector"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitReflectionVector(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ReflectionVector"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitPixelDepth(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("PixelDepth"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitObjectLocalBoundsMin(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ObjectLocalBoundsMin"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitObjectLocalBoundsMax(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ObjectLocalBoundsMax"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitPreSkinnedLocalBoundsHalf(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("PreSkinnedLocalBoundsHalf"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitPreSkinnedLocalBoundsFull(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("PreSkinnedLocalBoundsFull"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitPreSkinnedLocalBoundsMin(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("PreSkinnedLocalBoundsMin"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitPreSkinnedLocalBoundsMax(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("PreSkinnedLocalBoundsMax"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitParticleSubUVCoords0(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ParticleSubUVCoords0"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitParticleSubUVCoords0(MIR::FEmitter& Em, MIR::FValueRef Dependency)
{
	static const FName Name(TEXT("ParticleSubUVCoords0"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name, Dependency);
}

MIR::FValueRef EmitParticleSubUVCoords1(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ParticleSubUVCoords1"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitParticleSubUVLerp(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ParticleSubUVLerp"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitTangentToWorld(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("TangentToWorld"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitGetPreViewTranslation(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetPreViewTranslation"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitGetLocalToWorldDF(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetLocalToWorldDF"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitGetWorldToLocalDF(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetWorldToLocalDF"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitGetWorldToLocal(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetWorldToLocal"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitTranslatedWorldToCameraView(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("TranslatedWorldToCameraView"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitTranslatedWorldToView(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("TranslatedWorldToView"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitCameraViewToTranslatedWorld(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("CameraViewToTranslatedWorld"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitViewToTranslatedWorld(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ViewToTranslatedWorld"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitWorldToParticle(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("WorldToParticle"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitGetWorldToParticle(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetWorldToParticle"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitParticleToWorld(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ParticleToWorld"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitGetParticleToWorld(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetParticleToWorld"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitGetWorldToInstance(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetWorldToInstance"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitGetWorldToInstanceDF(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetWorldToInstanceDF"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitGetInstanceToWorldDF(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetInstanceToWorldDF"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

MIR::FValueRef EmitGetInstanceToWorld(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetInstanceToWorld"));
	return Em.Extern<MIR::FExternFromMaterialDecl>(Name);
}

EShaderFrequencyMask StageToShaderFrequencyMask(MIR::EStage Stage)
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

MIR::FType MIRTypeFromMaterialValueType(EMaterialValueType Type)
{
	switch (Type)
	{
		case MCT_TextureVirtual: return VirtualTexture::GetType();
		case MCT_TextureMeshPaint: return VirtualTexture::GetMeshPaintType();
		case MCT_MaterialCacheField: return VirtualTexture::GetMaterialCacheFieldType();
		default: return MIR::FType::FromMaterialValueType(Type);
	}
}

MIR::FExternFromMaterialDecl MakeExternFromMaterialDecl(FName Name)
{
	const FMaterialExternalCodeDeclaration* Declaration = MaterialExternalCodeRegistry::Get().FindExternalCode(Name);
	return Declaration
		? MIR::FExternFromMaterialDecl(Declaration, MIRTypeFromMaterialValueType(Declaration->GetReturnTypeValue()))
		: MIR::FExternFromMaterialDecl(Name);
}

MIR::FValueRef TryEmitFeatureOwnedExternFromMaterialDecl(MIR::FEmitter& Em, FName Name)
{
	const FMaterialExternalCodeDeclaration* Declaration = MaterialExternalCodeRegistry::Get().FindExternalCode(Name);
	if (Declaration && Declaration->GetReturnTypeValue() == MCT_TextureMeshPaint)
	{
		return VirtualTexture::EmitMeshPaintTexture(Em);
	}
	return {};
}

EMaterialValueType MaterialValueTypeFromMIRType(MIR::FType Type)
{
	using namespace MIR;
	if (Type.IsUserType())
	{
		return VirtualTexture::GetMaterialValueType(Type);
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
		case ETypeKind::SubstrateData:			return MCT_Substrate;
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

EMaterialValueType GetTextureMaterialValueType(const UObject* TextureObject)
{
	return VirtualTexture::GetTextureMaterialValueType(TextureObject);
}

MIR::FValueRef GetTextureUniformValue(MIR::FValueRef Value)
{
	if (Value && VirtualTexture::IsType(Value->Type))
	{
		return VirtualTexture::GetTextureUniformValue(Value);
	}
	return Value;
}

MIR::FValueRef GetTextureUniformValue(MIR::FEmitter& Em, MIR::FValueRef Value)
{
	if (Value && VirtualTexture::IsType(Value->Type))
	{
		return VirtualTexture::GetTextureUniformValue(Em, Value);
	}
	return Value;
}

UObject* GetTextureObject(MIR::FValueRef Value)
{
	MIR::FValueRef Uniform = GetTextureUniformValue(Value);
	return Uniform ? Uniform->GetTextureObject() : nullptr;
}

int32 GetTextureReferenceIndex(const MIR::FModule& Module, const MIR::FValue* Value)
{
	if (Value && VirtualTexture::IsType(Value->Type))
	{
		return VirtualTexture::GetTextureReferenceIndex(Module, Value);
	}
	return Value ? Value->GetTextureReferenceIndex() : INDEX_NONE;
}

MIR::FValueRef EmitTextureUniform(MIR::FEmitter& Em, FName Name, UTexture* Texture, EMaterialSamplerType SamplerType)
{
	check(Texture);
	const EMaterialValueType MaterialType = Texture->GetMaterialType();
	if (MaterialType == MCT_TextureVirtual)
	{
		return VirtualTexture::EmitTextureUniform(Em, Name, Texture, SamplerType);
	}
	return Em.TextureUniform(Name, Texture, MIR::FType::FromMaterialValueType(MaterialType), SamplerType);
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

static MIR::FTextureSampleAttributes GetRegularTextureSampleAttributes(MIR::FValueRef Texture, const MIR::FTextureSampleAttributes& Attributes)
{
	MIR::FTextureSampleAttributes Result = Attributes;
	if (Result.SamplerType == SAMPLERTYPE_MAX)
	{
		MIR::FValueRef Uniform = GetTextureUniformValue(Texture);
		if (const MIR::FTextureUniform* TextureUniform = Uniform ? Uniform->As<MIR::FTextureUniform>() : nullptr)
		{
			Result.SamplerType = TextureUniform->SamplerType;
		}
	}
	Result.SamplerType = DemoteRegularTextureSamplerType(Result.SamplerType);
	return Result;
}

MIR::FValueRef EmitTextureGather(MIR::FEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::ETextureReadMode GatherMode, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	if (!Texture || !TexCoord)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Em.Check(Texture, TexCoord))
	{
		return ErrorValue;
	}
	if (VirtualTexture::IsType(Texture->Type))
	{
		return VirtualTexture::EmitTextureGather(Em, Texture, TexCoord, GatherMode, Attributes, bEnableFeedback);
	}
	return Em.TextureGather(Texture, TexCoord, GatherMode, GetRegularTextureSampleAttributes(Texture, Attributes));
}

MIR::FValueRef EmitTextureSample(MIR::FEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	if (!Texture || !TexCoord)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Em.Check(Texture, TexCoord))
	{
		return ErrorValue;
	}
	if (VirtualTexture::IsType(Texture->Type))
	{
		return VirtualTexture::EmitTextureSample(Em, Texture, TexCoord, bAutomaticViewMipBias, Attributes, bEnableFeedback);
	}
	return Em.TextureSample(Texture, TexCoord, bAutomaticViewMipBias, GetRegularTextureSampleAttributes(Texture, Attributes));
}

MIR::FValueRef EmitTextureSampleLevel(MIR::FEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef MipLevel, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	if (!Texture || !TexCoord || !MipLevel)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Em.Check(Texture, TexCoord, MipLevel))
	{
		return ErrorValue;
	}
	if (VirtualTexture::IsType(Texture->Type))
	{
		return VirtualTexture::EmitTextureSampleLevel(Em, Texture, TexCoord, MipLevel, bAutomaticViewMipBias, Attributes, bEnableFeedback);
	}
	return Em.TextureSampleLevel(Texture, TexCoord, MipLevel, bAutomaticViewMipBias, GetRegularTextureSampleAttributes(Texture, Attributes));
}

MIR::FValueRef EmitTextureSampleBias(MIR::FEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef MipBias, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	if (!Texture || !TexCoord || !MipBias)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Em.Check(Texture, TexCoord, MipBias))
	{
		return ErrorValue;
	}
	if (VirtualTexture::IsType(Texture->Type))
	{
		return VirtualTexture::EmitTextureSampleBias(Em, Texture, TexCoord, MipBias, bAutomaticViewMipBias, Attributes, bEnableFeedback);
	}
	return Em.TextureSampleBias(Texture, TexCoord, MipBias, bAutomaticViewMipBias, GetRegularTextureSampleAttributes(Texture, Attributes));
}

MIR::FValueRef EmitTextureSampleGrad(MIR::FEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef TexCoordDdx, MIR::FValueRef TexCoordDdy, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback)
{
	if (!Texture || !TexCoord || !TexCoordDdx || !TexCoordDdy)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Em.Check(Texture, TexCoord, TexCoordDdx, TexCoordDdy))
	{
		return ErrorValue;
	}
	if (VirtualTexture::IsType(Texture->Type))
	{
		return VirtualTexture::EmitTextureSampleGrad(Em, Texture, TexCoord, TexCoordDdx, TexCoordDdy, bAutomaticViewMipBias, Attributes, bEnableFeedback);
	}
	return Em.TextureSampleGrad(Texture, TexCoord, TexCoordDdx, TexCoordDdy, bAutomaticViewMipBias, GetRegularTextureSampleAttributes(Texture, Attributes));
}

MIR::FValueRef EmitCustomHLSLTextureInput(MIR::FEmitter& Em, MIR::FValueRef Value)
{
	return VirtualTexture::EmitCustomHLSLTextureInput(Em, Value);
}

MIR::FValueRef EmitTextureCollection(MIR::FEmitter& Em, FName Name, UTextureCollection* TextureCollection)
{
	if (TextureCollection && TextureCollection->IsVirtualCollection())
	{
		return VirtualTexture::EmitTextureCollection(Em, Name, TextureCollection);
	}
	return Em.TextureCollection(Name, TextureCollection);
}

MIR::FValueRef EmitTextureFromCollection(MIR::FEmitter& Em, MIR::FValueRef Collection, MIR::FValueRef Index, MIR::FType MemberType)
{
	if (!Collection || !Index)
	{
		return {};
	}
	if (MIR::FValueRef ErrorValue = Em.Check(Collection, Index))
	{
		return ErrorValue;
	}
	if (VirtualTexture::IsCollectionType(Collection->Type))
	{
		return VirtualTexture::EmitTextureFromCollection(Em, Collection, Index, MemberType);
	}
	return Em.TextureFromCollection(Collection, Index, MemberType);
}

MIR::FValueRef EmitTextureCollectionCount(MIR::FEmitter& Em, MIR::FValueRef Collection)
{
	if (Collection && VirtualTexture::IsCollectionType(Collection->Type))
	{
		return VirtualTexture::EmitTextureCollectionCount(Em, Collection);
	}
	return Em.TextureCollectionCount(Collection);
}

MIR::FValueRef EmitTexCoord(MIR::FEmitter& Em, int32 Index)
{
	check(Index >= 0);
	if (Index >= 8)
	{
		return Em.Errorf(TEXT("Texture coordinate %d out of bounds (maximum index is 7)"), Index);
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
				.Flags = MIR::EExternFlags::Inline,
			};
		}

		void AnalyzeInStage(MIR::FExternAnalysisContext& Context, MIR::EStage Stage)
		{
			MIR::FModule::FStatistics& Statistics = Context.Module->GetStatistics();

			// A texcoord used only in the vertex stage does not need to cross the VS->PS boundary, so it
			// must not claim a pixel interpolant slot. Track vertex-stage usage separately so it only sizes
			// the vertex MaterialVertexParameters fetch, not the interpolated set.
			if (Stage == MIR::EStage::Stage_Vertex)
			{
				Statistics.NumVertexTexCoords = FMath::Max(Statistics.NumVertexTexCoords, Index + 1);
				return;
			}

			// Pixel/Compute stages: these texcoords are interpolated across the VS->PS boundary.
			Statistics.InterpolatedTexCoordsMask |= 1u << Index;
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

	MIR::FValueRef Result = Em.Extern<FTexCoord>({ Index });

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

MIR::FValueRef EmitPotentiallyManipulatedTexCoord(MIR::FEmitter& Em, MIR::FValueRef SourceUV)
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
				.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::PassthroughDifferentials,
			};
		}

		void Analyze(MIR::FExternAnalysisContext& Context)
		{
			Context.Module->SetPotentiallyManipulateTexCoords();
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

	return Em.Extern<FPotentiallyManipulatedTexCoordMarker>({ SourceUV->Type }, SourceUV);
}

MIR::FValueRef EmitLocalPosition(MIR::FEmitter& Em, ELocalPositionOrigin LocalOrigin, EPositionIncludedOffsets IncludedOffsets)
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
				.Flags = MIR::EExternFlags::Inline,
			};
		}

		void AnalyzeInStage(MIR::FExternAnalysisContext& Context, MIR::EStage Stage)
		{
			if (bLocalOriginIsInstance && Stage == MIR::Stage_Pixel)
			{
				Context.Module->AddIntegerEnvironmentDefine(TEXT("NEEDS_INSTANCE_WORLD_TO_LOCAL_PS"), 1);
			}

			if (Stage != MIR::Stage_Vertex && !bIncludeOffsets)
			{
				Context.Module->AddEnvironmentDefine(TEXT("NEEDS_WORLD_POSITION_EXCLUDING_SHADER_OFFSETS"));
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
		return Em.Extern<MIR::FExternFromMaterialDecl>({ TEXT("PreSkinnedPosition") });
	}

	if ((int32)LocalOrigin >= 3)
	{
		return Em.Errorf(TEXT("Unsupported LocalPositionOrigin with value '%s'."), *UEnum::GetValueAsString(LocalOrigin));
	}
	if ((int32)IncludedOffsets >= 2)
	{
		return Em.Errorf(TEXT("Unsupported PositionIncludedOffsets with value '%s'."), *UEnum::GetValueAsString(IncludedOffsets));
	}

	return Em.Extern<FLocalPosition>({ LocalOrigin == ELocalPositionOrigin::Instance, IncludedOffsets == EPositionIncludedOffsets::IncludeOffsets });
}

MIR::FValueRef EmitWorldPosition(MIR::FEmitter& Em, EWorldPositionIncludedOffsets WorldPositionShaderOffset)
{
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
			};
		}

		void Analyze(MIR::FExternAnalysisContext& Context)
		{
			Context.Module->SetUsesVertexPosition();

			// PostProcess materials reconstruct WorldPosition from SceneDepth.
			// So a WorldPosition read in a PostProcess domain implies a SceneDepth read too.
			if (Context.Module->GetMaterialDomain() == MD_PostProcess)
			{
				Context.Module->SetUsesSceneDepth();
			}

			Context.Module->GetCompilationOutput().SetIsSceneTextureUsed(PPI_SceneDepth);
		}

		void AnalyzeInStage(MIR::FExternAnalysisContext& Context, MIR::EStage Stage)
		{
			if (Stage != MIR::Stage_Vertex && (WorldPositionShaderOffset == WPT_ExcludeAllShaderOffsets || WorldPositionShaderOffset == WPT_CameraRelativeNoOffsets))
			{
				Context.Module->AddEnvironmentDefine(TEXT("NEEDS_WORLD_POSITION_EXCLUDING_SHADER_OFFSETS"));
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

	MIR::FValueRef WorldPosition = Em.Extern<FWorldPosition>({ WorldPositionShaderOffset });

	// Allow world position based math to be reduced to half precision when passed through a bounded output operator
	// (saturate, smoothstep, step, frac, sin, cos, fmod), similar to Time dependent math.  World position is one
	// of the most common sources of full precision math (world space interpolation gradients), so automating this
	// optimizes a lot of common cases without needing manual artist tagging.
	WorldPosition->PrecisionFlags |= MIR::EPrecisionFlags::Unbounded;

	// CastToNonLWCIfDisabled
	if (!UE::MaterialTranslatorUtils::IsLWCEnabled())
	{
		WorldPosition = Em.CastToFloatKind(WorldPosition);
	}

	return WorldPosition;
}

MIR::FValueRef EmitWorldPositionOrDefault(MIR::FEmitter& Em, MIR::FValueRef InWorldPosition, EPositionOrigin PositionOrigin)
{
	if (PositionOrigin != EPositionOrigin::Absolute && PositionOrigin != EPositionOrigin::CameraRelative)
	{
		return Em.Error(TEXT("Invalid EPositionOrigin enum value."));
	}
	if (InWorldPosition)
	{
		// Sanitize the explicitly provided input to the correct vector type if needed.
		return Em.Cast(InWorldPosition, PositionOrigin == EPositionOrigin::Absolute ? MIR::FType::MakeDoubleVector(3) : MIR::FType::MakeFloatVector(3));
	}
	return EmitWorldPosition(Em, PositionOrigin == EPositionOrigin::CameraRelative ? EWorldPositionIncludedOffsets::WPT_CameraRelative : EWorldPositionIncludedOffsets::WPT_Default);
}

MIR::FValueRef EmitActorOrObjectPosition(MIR::FEmitter& Em, EActorOrObjectPosition Mode, EPositionOrigin Origin)
{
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

	MIR::FValueRef Value = Em.Extern<FActorAndObjectPositionExtern>({ Mode, Origin == EPositionOrigin::Absolute });
	if (Origin == EPositionOrigin::Absolute && !UE::MaterialTranslatorUtils::IsLWCEnabled())
	{
		Value = Em.CastToFloatKind(Value);
	}
	return Value;
}

MIR::FValueRef EmitPixelNormalWS(MIR::FEmitter& Em)
{
	static const MIR::FExternInlineDeclaration Decl{ .Type =MIR::FType::MakeFloatVector(3), .CodeHLSL = TEXT("Parameters.WorldNormal"), .GraphProperties = MIR::EGraphProperties::ReadsPixelNormal, .PrecisionFlags = MIR::EPrecisionFlags::HalfRequested };
	return Em.Extern<MIR::FExternFromInlineDecl>(&Decl);
}

MIR::FValueRef EmitViewProperty(MIR::FEmitter& Em, EMaterialExposedViewProperty Property, bool bInvProperty)
{
	check(Property < MEVP_MAX);

	struct FViewPropertyExtern
	{
		const FMaterialExposedViewPropertyMeta* PropertyMeta;
		bool bInvProperty;

		MIR::FExternInfo GetInfo() const
		{
			return {
				.Name = TEXT("ViewProperty"),
				.Type = MIR::FType::FromMaterialValueType(PropertyMeta->Type),
				.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::ZeroDifferentials,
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
		}
	};

	const FMaterialExposedViewPropertyMeta& PropertyMeta = MaterialExternalCodeRegistry::Get().GetExternalViewPropertyCode(Property);
	const bool bHasCustomInverseCode = PropertyMeta.InvPropertyCode != nullptr;

	MIR::FValueRef Result = Em.Extern<FViewPropertyExtern>({ &PropertyMeta, bInvProperty && bHasCustomInverseCode });

	// CastToNonLWCIfDisabled
	TOptional<MIR::FPrimitive> PrimitiveType = MIR::FType::FromMaterialValueType(PropertyMeta.Type).AsPrimitive();
	if (PrimitiveType && PrimitiveType->IsDouble() && !UE::MaterialTranslatorUtils::IsLWCEnabled())
	{
		Result = Em.CastToFloatKind(Result);
	}

	// Fall back to compute the property's inverse from PropertyCode, if no custom inverse.
	if (bInvProperty && !bHasCustomInverseCode)
	{
		Result = Em.Divide(Em.ConstantFloat(1.0f), Result);
	}

	return Result;
}

MIR::FValueRef EmitGameTime(MIR::FEmitter& Em)
{
	MIR::FValueRef GameTime = Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float1, TEXT("View.<PREVFRAME>GameTime") });

	// Time needs precision proportional to the frame delta (~0.016s at 60 fps), which half loses after just a handful of
	// seconds of uptime.  See EPrecisionFlags::Unbounded for how this propagates and where it gets cancelled.
	GameTime->PrecisionFlags |= MIR::EPrecisionFlags::Unbounded;

	return GameTime;
}

MIR::FValueRef EmitRealTime(MIR::FEmitter& Em)
{
	MIR::FValueRef RealTime = Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float1, TEXT("View.<PREVFRAME>RealTime") });

	// Unbounded for the same reason as game time, see EmitGameTime above.
	RealTime->PrecisionFlags |= MIR::EPrecisionFlags::Unbounded;

	return RealTime;
}

MIR::FValueRef EmitUnMirrored(MIR::FEmitter& Em)
{
	return Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float1, TEXT("Parameters.UnMirrored") });
}

MIR::FValueRef EmitStateFrameIndexMod8(MIR::FEmitter& Em)
{
	return Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Int1, TEXT("int(View.StateFrameIndexMod8)") });
}

MIR::FValueRef EmitGIReplaceState(MIR::FEmitter& Em)
{
	return Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Bool1, TEXT("GetGIReplaceState()") });
}

MIR::FValueRef EmitMainDirectionalLightIlluminance(MIR::FEmitter& Em)
{
	return Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float3, TEXT("MaterialExpressionMainDirectionalLightIlluminance()") });
}

MIR::FValueRef EmitMainDirectionalLightDirection(MIR::FEmitter& Em)
{
	return Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float3, TEXT("MaterialExpressionMainDirectionalLightDirection()") });
}

MIR::FValueRef EmitDecalDDX(MIR::FEmitter& Em)
{
	return Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float2, TEXT("ComputeDecalDDX(Parameters)") });
}

MIR::FValueRef EmitDecalDDY(MIR::FEmitter& Em)
{
	return Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float2, TEXT("ComputeDecalDDY(Parameters)") });
}

MIR::FValueRef EmitBlackBody(MIR::FEmitter& Em, MIR::FValueRef Temperature)
{
	return Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float3, TEXT("MaterialExpressionBlackBody($0)") }, Em.CastToFloat(Temperature, 1));
}

MIR::FValueRef EmitFresnel(MIR::FEmitter& Em, MIR::FValueRef Normal, MIR::FValueRef Exponent, MIR::FValueRef BaseReflectFraction)
{
	// pow(1 - max(0, Normal-dot-CameraVector), Exponent) * (1 - BaseReflectFraction) + BaseReflectFraction
	MIR::FValueRef N = Normal ? Em.Cast(Normal, MIR::FType::MakeFloatVector(3)) : EmitPixelNormalWS(Em);
	MIR::FValueRef Dot = Em.Max(Em.ConstantFloat(0.f), Em.Dot(N, EmitCameraVector(Em)));

	// Manually clamp the base (matches the legacy ClampedPow) so non-normalized normals stay well-defined.
	MIR::FValueRef Base  = Em.Max(Em.Abs(Em.Subtract(Em.ConstantFloat(1.f), Dot)), Em.ConstantFloat(UE_KINDA_SMALL_NUMBER));
	MIR::FValueRef Scale = Em.Multiply(Em.Pow(Base, Exponent), Em.Subtract(Em.ConstantFloat(1.f), BaseReflectFraction));
	return Em.Add(Scale, BaseReflectFraction);
}

MIR::FValueRef EmitVertexNormal(MIR::FEmitter& Em)
{
	static const FName NAME_VertexNormal("VertexNormal");
	return Em.Extern<MIR::FExternFromMaterialDecl>(NAME_VertexNormal);
}

MIR::FValueRef EmitVertexTangent(MIR::FEmitter& Em)
{
	static const FName NAME_VertexTangent("VertexTangent");
	return Em.Extern<MIR::FExternFromMaterialDecl>(NAME_VertexTangent);
}

MIR::FValueRef EmitCustomPrimitiveDataFloat1(MIR::FEmitter& Em, int32 Index, const UMaterialExpression* SourceExpression)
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
					.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::ZeroDifferentials,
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

	// Compatibility profile: the legacy translator tests the expression's own Material, which is null for expressions
	// inside a material function, so custom primitive data used through a function compiles in UI materials.
	const bool bIsUIDomain = (Em.IsCompatibilityProfile() && SourceExpression)
		? (SourceExpression->Material && SourceExpression->Material->MaterialDomain == MD_UI)
		: (Em.GetMaterialInterface()->GetMaterial()->MaterialDomain == MD_UI);
	if (bIsUIDomain)
	{
		return Em.Error(TEXT("Custom Primitive Data cannot be usd in materials with the UI domain."));
	}

	check(Index >= 0);
	return Em.Extern<FCustomPrimitiveExtern>({ Index });
}

MIR::FValueRef EmitCustomPrimitiveDataFloat4(MIR::FEmitter& Em, int32 Index, const UMaterialExpression* SourceExpression)
{
	return Em.Vector4(
		EmitCustomPrimitiveDataFloat1(Em, Index + 0, SourceExpression),
		EmitCustomPrimitiveDataFloat1(Em, Index + 1, SourceExpression),
		EmitCustomPrimitiveDataFloat1(Em, Index + 2, SourceExpression),
		EmitCustomPrimitiveDataFloat1(Em, Index + 3, SourceExpression));
}

bool IsStaticSwitchBranchDynamic(MIR::FEmitter& Em, const UMaterialExpressionStaticBoolParameter* Expression)
{
	if (Expression->DynamicBranch)
	{
		return true;
	}

	const UMaterial* BaseMaterial = Em.GetBaseMaterial();
	const FStaticParameterSet* StaticParameters = Em.GetStaticParameterSet();
	if (!BaseMaterial || !StaticParameters)
	{
		return false;
	}

	// The id's switches are the set's switches minus the forced-dynamic ones, so equal counts mean none is forced. Without
	// an id the override registry decides, and it forces nothing while no overrides exist.
	const FMaterialShaderMapId* ShaderMapId = Em.GetShaderMapId();
	const bool bNoneForced = ShaderMapId
		? ShaderMapId->GetStaticSwitchParameters().Num() == StaticParameters->StaticSwitchParameters.Num()
		: !UMaterialStaticSwitchBranchOverrideRegistry::MayHaveOverrides();
	if (bNoneForced)
	{
		return false;
	}

	// Resolves the parameter owner the same way the static switch value lookup does.
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const FMaterialParameterInfo ParameterInfo = Em.MakeParameterInfo(Expression->GetParameterName());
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
	return BaseMaterial->IsStaticSwitchForcedDynamic(ParameterInfo.Name, Em.GetShaderPlatform());
}

} // MaterialToMIR
#endif // WITH_EDITOR
