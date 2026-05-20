// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Materials/MaterialExpressionsToMIRCommon.h"
#include "Materials/MIR/MIREmitter.h"
#include "Materials/MIR/MIRModule.h"
#include "Materials/MIR/MIRExtern.h"
#include "Materials/MIRToHLSLTranslator.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialExpressionReroute.h"
#include "Materials/MaterialExpressionNamedReroute.h"
#include "Materials/MaterialSharedPrivate.h"
#include "Engine/TextureCollection.h"
#include "SceneTypes.h"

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

void CheckInputIsConnected(MIR::FEmitter& Em, FExpressionInput& Input, const TCHAR* InputName)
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
		Em.Errorf(TEXT("Input '%s' must be connected."), InputName);
	}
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

EMaterialValueType MaterialValueTypeFromMIRType(MIR::FType Type)
{
	using namespace MIR;

	switch (Type.GetKind())
	{
		case ETypeKind::Void:					return MCT_VoidStatement;
		case ETypeKind::Texture2D:				return MCT_Texture2D;
		case ETypeKind::TextureCube:			return MCT_TextureCube;
		case ETypeKind::Texture2DArray:			return MCT_Texture2DArray;
		case ETypeKind::TextureCubeArray:		return MCT_TextureCubeArray;
		case ETypeKind::Texture3D:				return MCT_VolumeTexture;
		case ETypeKind::TextureExternal:		return MCT_TextureExternal;
		case ETypeKind::VirtualTexture:			return MCT_TextureVirtual;
		case ETypeKind::RuntimeVirtualTexture:	return MCT_TextureVirtual;
		case ETypeKind::AdaptiveRuntimeVirtualTexture: return MCT_TextureVirtual;
		case ETypeKind::MeshPaintVirtualTexture: return MCT_TextureMeshPaint;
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

MIR::FValueRef EmitTexCoord(MIR::FEmitter& Em, int32 Index)
{
	check(Index >= 0);
	if (Index >= 8)
	{
		Em.Errorf(TEXT("Texture coordinate %d out of bounds (max is 8)"), Index);
		return Em.Poison();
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
			// @massimo.tristano I think we can avoid fully interpolating texture coordinates when they're
			// only used inside a vertex stage. We should make a different #define to store the number of
			// texture coordinates we need in the MaterialVertexParameter, so that it is not automatically
			// interpolated for the pixel shader, saving perf. 
			// 	 if (Stage == MIR::EStage::Stage_Vertex)
			// 	 {
			//       <here bump the number of texcoords only used in vertex shader>
			//       return;
			// 	 }

			// @massimo.tristano this follows the logic in the old translator. A better way would instead be
			// to **allocate** an index to a texture coordinate based on usage and map that index here. 
			MIR::FModule::FStatistics& Statistics = Context.Module->GetStatistics();
			Statistics.NumInterpolatedTexCoords = FMath::Max(Statistics.NumInterpolatedTexCoords, Index + 1);
			Statistics.InterpolatedTexCoordsMask |= 1 << Index;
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

	return Em.Extern<FTexCoord>({ Index });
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

		void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
		{
			switch (Printer.Differential)
			{
				case MIR::EExternDifferential::None:
					// Format: Get[Prev]Position[Instance|Primitive]Space[_NoMaterialOffsets](Parameters)
					Printer << TEXTVIEW("Get") << MIR::ExternTag_Prev << TEXTVIEW("Position");
					Printer << (bLocalOriginIsInstance ? TEXTVIEW("Instance") : TEXTVIEW("Primitive"));
					Printer << TEXTVIEW("Space");
					if (Printer.Stage == MIR::Stage_Pixel && !bIncludeOffsets)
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
		Em.Errorf(TEXT("Unsupported LocalPositionOrigin with value '%s'."), *UEnum::GetValueAsString(LocalOrigin));
		return Em.Poison();
	}
	if ((int32)IncludedOffsets >= 2)
	{
		Em.Errorf(TEXT("Unsupported PositionIncludedOffsets with value '%s'."), *UEnum::GetValueAsString(IncludedOffsets));
		return Em.Poison();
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
			Context.Module->GetCompilationOutput().SetIsSceneTextureUsed(PPI_SceneDepth);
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
					if (Printer.Stage == MIR::Stage_Pixel && (WorldPositionShaderOffset == WPT_ExcludeAllShaderOffsets || WorldPositionShaderOffset == WPT_CameraRelativeNoOffsets))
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
		Em.Error(TEXT("Invalid EPositionOrigin enum value."));
		return Em.Poison();
	}
	if (InWorldPosition)
	{
		// Sanitize the explicitly provided input to the correct vector type if needed.
		return Em.Cast(InWorldPosition, PositionOrigin == EPositionOrigin::Absolute ? MIR::FType::MakeDoubleVector(3) : MIR::FType::MakeFloatVector(3));
	}
	return EmitWorldPosition(Em, PositionOrigin == EPositionOrigin::CameraRelative ? EWorldPositionIncludedOffsets::WPT_CameraRelative : EWorldPositionIncludedOffsets::WPT_Default);
}

MIR::FValueRef EmitPixelNormalWS(MIR::FEmitter& Em)
{
	static const MIR::FExternInlineDeclaration Decl{ .Type =MIR::FType::MakeFloatVector(3), .CodeHLSL = TEXT("Parameters.WorldNormal"), .GraphProperties = MIR::EGraphProperties::ReadsPixelNormal };
	return Em.Extern<MIR::FExternFromInlineDecl>(&Decl);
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

MIR::FValueRef EmitCustomPrimitiveDataFloat1(MIR::FEmitter& Em, int32 Index)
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

	if (Em.GetMaterialInterface()->GetMaterial()->MaterialDomain == MD_UI)
	{
		Em.Error(TEXT("Custom Primitive Data cannot be usd in materials with the UI domain."));
		return Em.Poison();
	}

	check(Index >= 0);
	return Em.Extern<FCustomPrimitiveExtern>({ Index });
}

MIR::FValueRef EmitCustomPrimitiveDataFloat4(MIR::FEmitter& Em, int32 Index)
{
	return Em.Vector4(
		EmitCustomPrimitiveDataFloat1(Em, Index + 0),
		EmitCustomPrimitiveDataFloat1(Em, Index + 1),
		EmitCustomPrimitiveDataFloat1(Em, Index + 2),
		EmitCustomPrimitiveDataFloat1(Em, Index + 3));
}

// FExtern carrying the per-collection metadata. Inlined at use sites to Material.TextureCollection_<N>.
struct FTextureCollectionExtern
{
	UTextureCollection* TextureCollection;
	FScriptName ParameterName;
	TEnumAsByte<EMaterialParameterAssociation> Association;
	int32 LayerIndex;
	bool bIsVirtualCollection;
	int32 Analysis_UniformIndex;

	MIR::FExternInfo GetInfo() const
	{
		return {
			.Name = TEXTVIEW("TextureCollection"),
			.Type = MIR::FType::MakeTextureCollection(),
			.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::NoDifferentials,
		};
	}

	void Analyze(MIR::FExternAnalysisContext& Context)
	{
		if (!TextureCollection)
		{
			Context.Module->AddError(nullptr, TEXT("Missing texture collection."));
			return;
		}

		TConstArrayView<TObjectPtr<UTextureCollection>> RefCollections = Context.MaterialInterface->GetReferencedTextureCollections();
		const int32 TextureCollectionIndex = RefCollections.Find(TextureCollection);
		if (TextureCollectionIndex == INDEX_NONE)
		{
			Context.Module->AddError(nullptr, FString::Printf(TEXT("Could not resolve referenced texture collection '%s'."), *TextureCollection->GetName()));
			return;
		}

		FMaterialTextureCollectionParameterInfo Info;
		Info.ParameterInfo = FMemoryImageMaterialParameterInfo(FName(ParameterName), Association, LayerIndex);
		Info.TextureCollectionIndex = TextureCollectionIndex;
		Info.bIsVirtualCollection = bIsVirtualCollection;
#if WITH_EDITORONLY_DATA
		Info.ShaderFrequencyMask = static_cast<EShaderFrequencyMask>(0);
#endif

		Analysis_UniformIndex = Context.Module->GetCompilationOutput().UniformExpressionSet.FindOrAddTextureCollectionParameter(Info);
	}

	void AnalyzeInStage(MIR::FExternAnalysisContext& Context, MIR::EStage Stage)
	{
		if (Analysis_UniformIndex < 0)
		{
			return;
		}
		Context.Module->GetCompilationOutput().UniformExpressionSet.AddTextureCollectionShaderFrequencyMask(
			Analysis_UniformIndex,
			StageToShaderFrequencyMask(Stage)
		);
	}

	void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
	{
		Printer << ::GetMaterialUBName(Printer.Stage) << TEXTVIEW(".TextureCollection_") << Analysis_UniformIndex;
	}

	void CopyTo(FTextureCollectionExtern& Other) const
	{
		Other.TextureCollection = TextureCollection;
		Other.ParameterName = ParameterName;
		Other.Association = Association;
		Other.LayerIndex = LayerIndex;
		Other.bIsVirtualCollection = bIsVirtualCollection;
		Other.Analysis_UniformIndex = Analysis_UniformIndex;
	}
};

MIR::FValueRef EmitTextureCollection(MIR::FEmitter& Em, FName ParameterName, UTextureCollection* TextureCollection)
{
	if (!TextureCollection)
	{
		Em.Error(TEXT("Missing texture collection."));
		return Em.Poison();
	}

	if (TextureCollection->IsVirtualCollection())
	{
		Em.Error(TEXT("Virtual texture collections are not yet supported by the new material translator."));
		return Em.Poison();
	}

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const FMaterialParameterInfo ParameterInfo = Em.MakeParameterInfo(ParameterName);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	FTextureCollectionExtern Proto = {};
	Proto.TextureCollection = TextureCollection;
	Proto.ParameterName = FScriptName{ ParameterInfo.Name };
	Proto.Association = ParameterInfo.Association;
	Proto.LayerIndex = ParameterInfo.Index;
	Proto.bIsVirtualCollection = TextureCollection->IsVirtualCollection();
	Proto.Analysis_UniformIndex = INDEX_NONE;

	return Em.Extern<FTextureCollectionExtern>(Proto);
}

MIR::FValueRef EmitTextureFromCollection(MIR::FEmitter& Em, MIR::FValueRef CollectionValue, MIR::FValueRef Index, ETextureCollectionMemberType MemberType)
{
	if (!CollectionValue || !Index)
	{
		return {};
	}
	if (CollectionValue.IsPoison() || Index.IsPoison())
	{
		return MIR::FPoison::Get();
	}

	if (!CollectionValue->Type.IsTextureCollection())
	{
		Em.Error(TEXT("TextureFromCollection requires a texture collection value as its first argument."));
		return Em.Poison();
	}

	MIR::FValueRef IndexScalar = Em.CastToInt(Index, 1);
	if (IndexScalar.IsPoison())
	{
		return MIR::FPoison::Get();
	}

	struct FTextureFromCollectionExtern
	{
		ETextureCollectionMemberType MemberType;

		MIR::FExternInfo GetInfo() const
		{
			return {
				.Name = TEXTVIEW("TextureFromCollection"),
				.Type = MIR::FType::FromMaterialValueType(MaterialValueTypeFromTextureCollectionMemberType(MemberType)),
				.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::NoDifferentials,
			};
		}

		void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
		{
			Printer << TEXTVIEW("TextureFromCollection_") << TextureKindHLSLName(MemberType)
				<< TEXT('(') << Printer.Arg(0) << TEXTVIEW(", ") << Printer.Arg(1) << TEXT(')');
		}

		static FStringView TextureKindHLSLName(ETextureCollectionMemberType MemberType)
		{
			switch (MemberType)
			{
				case ETextureCollectionMemberType::Texture2D:		return TEXTVIEW("Texture2D");
				case ETextureCollectionMemberType::TextureCube:		return TEXTVIEW("TextureCube");
				case ETextureCollectionMemberType::Texture2DArray:	return TEXTVIEW("Texture2DArray");
				case ETextureCollectionMemberType::TextureCubeArray:	return TEXTVIEW("TextureCubeArray");
				case ETextureCollectionMemberType::TextureVolume:	return TEXTVIEW("Texture3D");
			}
			checkNoEntry();
			return TEXTVIEW("Texture2D");
		}
	};

	return Em.Extern<FTextureFromCollectionExtern>({ MemberType }, CollectionValue, IndexScalar);
}

MIR::FValueRef EmitTextureCollectionCount(MIR::FEmitter& Em, MIR::FValueRef CollectionValue)
{
	if (!CollectionValue)
	{
		return {};
	}
	if (CollectionValue.IsPoison())
	{
		return MIR::FPoison::Get();
	}

	if (!CollectionValue->Type.IsTextureCollection())
	{
		Em.Error(TEXT("TextureCollectionCount requires a texture collection value."));
		return Em.Poison();
	}

	struct FTextureCollectionCountExtern
	{
		MIR::FExternInfo GetInfo() const
		{
			return {
				.Name = TEXTVIEW("TextureCollectionCount"),
				.Type = MIR::FType::MakeIntScalar(),
				.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::NoDifferentials,
			};
		}

		void ToHLSL(MIR::FExternPrinterHLSL& Printer) const
		{
			Printer << TEXTVIEW("GetCountFromResourceCollection(") << Printer.Arg(0) << TEXT(')');
		}
	};

	return Em.Extern<FTextureCollectionCountExtern>({}, CollectionValue);
}

} // MaterialToMIR
#endif // WITH_EDITOR
