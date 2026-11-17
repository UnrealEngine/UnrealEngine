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
#include "Materials/MaterialExpressionUtils.h"
#include "UObject/Package.h"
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
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitCameraVector(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("CameraVector"));
	if (MIR::FValueRef Value = TryEmitBakeReplacement(Em, Name))
	{
		return Value;
	}
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitReflectionVector(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ReflectionVector"));
	if (MIR::FValueRef Value = TryEmitBakeReplacement(Em, Name))
	{
		return Value;
	}
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitPixelDepth(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("PixelDepth"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitObjectLocalBoundsMin(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ObjectLocalBoundsMin"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitObjectLocalBoundsMax(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ObjectLocalBoundsMax"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitPreSkinnedLocalBoundsHalf(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("PreSkinnedLocalBoundsHalf"));
	if (MIR::FValueRef Value = TryEmitBakeReplacement(Em, Name))
	{
		return Value;
	}
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitPreSkinnedLocalBoundsFull(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("PreSkinnedLocalBoundsFull"));
	if (MIR::FValueRef Value = TryEmitBakeReplacement(Em, Name))
	{
		return Value;
	}
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitPreSkinnedLocalBoundsMin(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("PreSkinnedLocalBoundsMin"));
	if (MIR::FValueRef Value = TryEmitBakeReplacement(Em, Name))
	{
		return Value;
	}
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitPreSkinnedLocalBoundsMax(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("PreSkinnedLocalBoundsMax"));
	if (MIR::FValueRef Value = TryEmitBakeReplacement(Em, Name))
	{
		return Value;
	}
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitParticleSubUVCoords0(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ParticleSubUVCoords0"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitParticleSubUVCoords0(MIR::FEmitter& Em, MIR::FValueRef Dependency)
{
	static const FName Name(TEXT("ParticleSubUVCoords0"));
	return EmitExternFromMaterialDecl(Em, Name, { Dependency });
}

MIR::FValueRef EmitParticleSubUVCoords1(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ParticleSubUVCoords1"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitParticleSubUVLerp(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ParticleSubUVLerp"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitTangentToWorld(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("TangentToWorld"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitGetPreViewTranslation(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetPreViewTranslation"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitGetLocalToWorldDF(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetLocalToWorldDF"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitGetWorldToLocalDF(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetWorldToLocalDF"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitGetWorldToLocal(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetWorldToLocal"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitTranslatedWorldToCameraView(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("TranslatedWorldToCameraView"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitTranslatedWorldToView(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("TranslatedWorldToView"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitCameraViewToTranslatedWorld(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("CameraViewToTranslatedWorld"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitViewToTranslatedWorld(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ViewToTranslatedWorld"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitWorldToParticle(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("WorldToParticle"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitGetWorldToParticle(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetWorldToParticle"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitParticleToWorld(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("ParticleToWorld"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitGetParticleToWorld(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetParticleToWorld"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitGetWorldToInstance(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetWorldToInstance"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitGetWorldToInstanceDF(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetWorldToInstanceDF"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitGetInstanceToWorldDF(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetInstanceToWorldDF"));
	return EmitExternFromMaterialDecl(Em, Name);
}

MIR::FValueRef EmitGetInstanceToWorld(MIR::FEmitter& Em)
{
	static const FName Name(TEXT("GetInstanceToWorld"));
	return EmitExternFromMaterialDecl(Em, Name);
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

MIR::FType TypeFromMaterialValue(MIR::FEmitter& Em, EMaterialValueType Type)
{
	switch (Type)
	{
		case MCT_TextureVirtual: return VirtualTexture::GetType();
		case MCT_TextureMeshPaint: return VirtualTexture::GetMeshPaintType();
		case MCT_MaterialCacheField: return VirtualTexture::GetMaterialCacheFieldType();
		case MCT_MaterialAttributes: return GetMaterialAttributesType(Em);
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
		case MCT_ToonProfileId: return MIR::FType::MakeSubstrateToonProfileId();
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
		case MCT_Substrate: return MIR::FType::MakeSubstrateData();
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
static MIR::FType GetAggregateAttributeType(MIR::FEmitter& Em, const UMaterialAggregate* Aggregate, const FMaterialAggregateAttribute& Attribute, MIR::FValueRef& OutError)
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
		case EMaterialAggregateAttributeType::MaterialAttributes: return GetMaterialAttributesType(Em);
		case EMaterialAggregateAttributeType::SubstrateData: return MIR::FType::MakeSubstrateData();
		case EMaterialAggregateAttributeType::Aggregate:
		{
			if (!Attribute.Aggregate)
			{
				OutError = Em.Errorf(TEXT("Material aggregate '%s' attribute '%s' references a missing aggregate."), *Aggregate->GetName(), *Attribute.Name.ToString());
				return MIR::FType::MakePoison();
			}

			const MIR::FAggregate* Nested = DeclareMaterialAggregate(Em, Attribute.Aggregate, OutError);
			return Nested ? MIR::FType::MakeAggregate(Nested) : MIR::FType::MakePoison();
		}
		default: UE_MIR_UNREACHABLE();
	}
}

// Creates the MIR aggregate of a material aggregate and its attributes in the module user data, declaring the nested
// aggregates its attributes reference. Returns null and sets OutError if an attribute references a missing or cyclic
// nested aggregate.
static const MIR::FAggregate* CreateMaterialAggregateDeclaration(MIR::FEmitter& Em, const UMaterialAggregate* Aggregate, MIR::FAggregateConstructor Constructor, MIR::FValueRef& OutError)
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
static const MIR::FAggregate* RecordMaterialAggregate(MIR::FEmitter& Em, const UMaterialAggregate* Aggregate, const MIR::FAggregate& Declared)
{
	Declared.Validate();
	Em.ModuleUserData().GetOrSetNew<FMaterialAggregateDeclarations>().Aggregates.Add(Aggregate, &Declared);
	return &Declared;
}

// Returns the MIR aggregate previously declared for the given material aggregate, or null.
static const MIR::FAggregate* FindDeclaredMaterialAggregate(MIR::FEmitter& Em, const UMaterialAggregate* Aggregate)
{
	return Em.ModuleUserData().GetOrSetNew<FMaterialAggregateDeclarations>().Aggregates.FindRef(Aggregate);
}

const MIR::FAggregate* DeclareMaterialAggregate(MIR::FEmitter& Em, const UMaterialAggregate* Aggregate, MIR::FValueRef& OutError, MIR::FAggregateConstructor Constructor)
{
	check(Aggregate);
	if (const MIR::FAggregate* Declared = FindDeclaredMaterialAggregate(Em, Aggregate))
	{
		return Declared;
	}

	checkf(Aggregate != MaterialAttributesAggregate::Get(), TEXT("The MaterialAttributes aggregate must be declared with DeclareMaterialAttributesAggregate() before it is used."));

	// Loaded aggregates have their cycles cleared, but aggregates edited without PostEditChangeProperty (e.g. from
	// scripts) may still be cyclic. Fail rather than recurse forever.
	bool bAlreadyInProgress = false;
	Em.ModuleUserData().GetOrSetNew<FMaterialAggregateDeclarations>().InProgress.Add(Aggregate, &bAlreadyInProgress);
	if (bAlreadyInProgress)
	{
		OutError = Em.Errorf(TEXT("Material aggregate '%s' references itself through its nested aggregates."), *Aggregate->GetName());
		return nullptr;
	}

	const MIR::FAggregate* Declared = CreateMaterialAggregateDeclaration(Em, Aggregate, Constructor, OutError);
	Em.ModuleUserData().GetOrSetNew<FMaterialAggregateDeclarations>().InProgress.Remove(Aggregate);
	return Declared ? RecordMaterialAggregate(Em, Aggregate, *Declared) : nullptr;
}

// Emits the value of a MaterialAttributes attribute left unassigned. A few properties have legacy defaults that don't
// follow from the attribute type.
static MIR::FValueRef ConstructMaterialAttribute(MIR::FEmitter& Em, const MIR::FAggregate& Aggregate, int32 AttributeIndex)
{
	const UMaterial* Material = Em.GetBaseMaterial();
	const bool bIsTangentSpaceNormal = Em.GetMaterialDomain() == MD_DeferredDecal || Material->bTangentSpaceNormal;

	static const FName NAME_VertexNormal = TEXT("VertexNormal");
	static const FName NAME_VertexTangent = TEXT("VertexTangent");
	const EMaterialProperty Property = MaterialAttributesAggregate::AttributeIndexToMaterialProperty(AttributeIndex);

	// Texture coordinates default to a pass-through of the vertex texture coordinates, not to a zero value (see FMaterialAttributeDefinition::CompileDefaultValue)
	if ((Property >= MP_CustomizedUVs0) && (Property <= MP_LastCustomizedUVs))
	{
		return EmitTexCoord(Em, Property - MP_CustomizedUVs0);
	}

	switch (Property)
	{
		case MP_Normal:
			return bIsTangentSpaceNormal
				? Em.ConstantFloat3({ 0.0f, 0.f, 1.f })
				: EmitExternFromMaterialDecl(Em, NAME_VertexNormal);

		case MP_Tangent:
			return bIsTangentSpaceNormal
				? Em.ConstantFloat3({ 1.0f, 0.f, 0.f })
				: EmitExternFromMaterialDecl(Em, NAME_VertexTangent);

		case MP_ShadingModel:
			return Em.ConstantInt((MIR::TInteger)Em.GetMaterialInterface()->GetShadingModels().GetFirstShadingModel());

		case MP_Displacement:
			// Initialize with an out-of-range sentinel (-1) rather than the registered pin default (0.5), so an unconnected
			// pin is distinguishable from a legitimately authored value in [0,1] during usage detection.
			return Em.ConstantFloat(-1.0f);

		case MP_SubsurfaceColor:
			return Em.SubsurfaceColorDefault();

		default:
			return {};
	}
}

const MIR::FAggregate* DeclareMaterialAttributesAggregate(MIR::FEmitter& Em)
{
	const UMaterialAggregate* MaterialAttributes = MaterialAttributesAggregate::Get();
	checkf(!FindDeclaredMaterialAggregate(Em, MaterialAttributes), TEXT("The MaterialAttributes aggregate is already declared."));

	MIR::FValueRef Error;
	const MIR::FAggregate* Created = CreateMaterialAggregateDeclaration(Em, MaterialAttributes, &ConstructMaterialAttribute, Error);
	check(Created);

	const MIR::FAggregate* Declared = RecordMaterialAggregate(Em, MaterialAttributes, *Created);
	Em.ModuleUserData().GetOrSetNew<FMaterialAggregateDeclarations>().MaterialAttributes = Declared;
	return Declared;
}

static const MIR::FAggregate* GetMaterialAttributesAggregate(const MIR::FUserData& ModuleUserData)
{
	const FMaterialAggregateDeclarations* Declarations = ModuleUserData.Get<FMaterialAggregateDeclarations>();
	checkf(Declarations && Declarations->MaterialAttributes, TEXT("The MaterialAttributes aggregate must be declared with DeclareMaterialAttributesAggregate() before it is used."));
	return Declarations->MaterialAttributes;
}

const MIR::FAggregate* GetMaterialAttributesAggregate(MIR::FEmitter& Em)
{
	return GetMaterialAttributesAggregate(Em.ModuleUserData());
}

const MIR::FAggregate* GetMaterialAttributesAggregate(const MIR::FModule& Module)
{
	return GetMaterialAttributesAggregate(Module.UserData());
}

MIR::FType GetMaterialAttributesType(MIR::FEmitter& Em)
{
	return MIR::FType::MakeAggregate(GetMaterialAttributesAggregate(Em));
}

bool IsMaterialAttributes(MIR::FEmitter& Em, MIR::FType Type)
{
	return Type.AsAggregate() == GetMaterialAttributesAggregate(Em);
}

MIR::FValueRef EmitDefaultMaterialAttributes(MIR::FEmitter& Em)
{
	return Em.Aggregate(GetMaterialAttributesAggregate(Em));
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
static MIR::FValueRef TryEmitFeatureOwnedExternFromMaterialDecl(MIR::FEmitter& Em, FName Name)
{
	if (MIR::FValueRef Value = TryEmitBakeReplacement(Em, Name))
	{
		return Value;
	}

	const FMaterialExternalCodeDeclaration* Declaration = MaterialExternalCodeRegistry::Get().FindExternalCode(Name);
	if (Declaration && Declaration->GetReturnTypeValue() == MCT_TextureMeshPaint)
	{
		return VirtualTexture::EmitMeshPaintTexture(Em);
	}
	return {};
}

MIR::FValueRef EmitExternFromMaterialDecl(MIR::FEmitter& Em, FName ExternName, TConstArrayView<MIR::FValueRef> Arguments)
{
	if (Arguments.IsEmpty())
	{
		if (MIR::FValueRef Value = TryEmitFeatureOwnedExternFromMaterialDecl(Em, ExternName))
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
		FExternFromMaterialDecl(MIR::FEmitter& InEm, FName InName)
			: Name{ InName }
			, Declaration{ MaterialExternalCodeRegistry::Get().FindExternalCode(InName) }
		{
			if (Declaration)
			{
				ReturnType = TypeFromMaterialValue(InEm, Declaration->GetReturnTypeValue());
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
			if (!Declaration->Domains.IsEmpty() && Declaration->Domains.Find(Context.Module->GetMaterialDomain()) == INDEX_NONE)
			{
				FString ErrorMessage;
				ErrorMessage.Appendf(TEXT("External code '%s' (asset: %s) is only available in the following material domains: "), *Declaration->Name.ToString(), *Context.MaterialInterface->GetOutermost()->GetFName().ToString());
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
			if (Context.Module->GetFeatureLevel() < MinimumFeatureLevel)
			{
				FString FeatureLevelName;
				FString MinimumFeatureLevelName;
				GetFeatureLevelName(Context.Module->GetFeatureLevel(), FeatureLevelName);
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
					Context.Module->AddEnvironmentDefine(EnvironmentDefine.Name);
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
	const FExternFromMaterialDecl Definition(Em, ExternName);
	switch (Arguments.Num())
	{
		case 0: return Em.Extern(Definition);
		case 1: return Em.Extern(Definition, Arguments[0]);
		case 2: return Em.Extern(Definition, Arguments[0], Arguments[1]);
		case 3: return Em.Extern(Definition, Arguments[0], Arguments[1], Arguments[2]);
		case 4: return Em.Extern(Definition, Arguments[0], Arguments[1], Arguments[2], Arguments[3]);
		default:
			checkf(false, TEXT("Extern '%s' passed %d arguments, at most %d are supported."), *ExternName.ToString(), Arguments.Num(), MaxExternFromMaterialDeclArguments);
			return {};
	}
}

bool IsLightmassExport(const MIR::FEmitter& Em)
{
	const FMaterialShaderMapId* ShaderMapId = Em.GetShaderMapId();
	return ShaderMapId && EMaterialShaderMapUsage::IsLightmassExport(ShaderMapId->Usage);
}

bool IsMaterialExport(const MIR::FEmitter& Em)
{
	const FMaterialShaderMapId* ShaderMapId = Em.GetShaderMapId();
	return ShaderMapId && EMaterialShaderMapUsage::IsMaterialExport(ShaderMapId->Usage);
}

MIR::FValueRef TryEmitBakeReplacement(MIR::FEmitter& Em, FName Name)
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

	const bool bIsLightmassExport = IsLightmassExport(Em);
	if (!bIsLightmassExport && !IsMaterialExport(Em))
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
			case 1:		return Em.ConstantFloat(Constant->Value.X);
			case 2:		return Em.ConstantFloat2({ Constant->Value.X, Constant->Value.Y });
			case 3:		return Em.ConstantFloat3({ Constant->Value.X, Constant->Value.Y, Constant->Value.Z });
			default:	return Em.ConstantFloat4(Constant->Value);
		}
	}

	// A material bake renders the mesh flattened on its UV layout, so it looks at each texel along the vertex normal.
	static const FName NAME_CameraVector("CameraVector");
	static const FName NAME_ReflectionVector("ReflectionVector");
	if (!bIsLightmassExport && (Name == NAME_CameraVector || Name == NAME_ReflectionVector))
	{
		return EmitVertexNormal(Em);
	}
	return {};
}

// Material bakes pass the local position of the baked mesh in texture coordinates 6 and 7, see FHLSLMaterialTranslator::MaterialBakingWorldPosition.
static MIR::FValueRef EmitMaterialBakingWorldPosition(MIR::FEmitter& Em)
{
	MIR::FValueRef LocalPosition = Em.Vector3(EmitTexCoord(Em, 6), Em.Subscript(EmitTexCoord(Em, 7), 0));
	return Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Double3, TEXT("TransformLocalPositionTo<PREV>World(Parameters, $0)") }, LocalPosition);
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
	return Em.TextureUniform(Name, Texture, TypeFromMaterialValue(Em, MaterialType), SamplerType);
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
				.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::Pure,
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
				.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::PassthroughDifferentials | MIR::EExternFlags::Pure,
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
				.Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::Pure,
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
		return EmitExternFromMaterialDecl(Em, TEXT("PreSkinnedPosition"));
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
	// Lightmass has no positions and material bakes render the mesh flattened on its UV layout, so the latter read the
	// position of the baked mesh instead. Both ignore the requested offsets and origin, like the legacy translator.
	if (IsLightmassExport(Em) || IsMaterialExport(Em))
	{
		const bool bIsLWC = (WorldPositionShaderOffset == WPT_Default || WorldPositionShaderOffset == WPT_ExcludeAllShaderOffsets) && UE::MaterialTranslatorUtils::IsLWCEnabled();
		MIR::FValueRef BakedWorldPosition = IsLightmassExport(Em) ? Em.ConstantFloat3({ 0.0f, 0.0f, 0.0f }) : EmitMaterialBakingWorldPosition(Em);
		return Em.Cast(BakedWorldPosition, bIsLWC ? MIR::FType::MakeDoubleVector(3) : MIR::FType::MakeFloatVector(3));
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
	// Lightmass has no actor or object to read the position of.
	if (IsLightmassExport(Em))
	{
		const bool bIsLWC = Origin == EPositionOrigin::Absolute && UE::MaterialTranslatorUtils::IsLWCEnabled();
		return Em.ConstantZero(bIsLWC ? MIR::FType::MakeDoubleVector(3) : MIR::FType::MakeFloatVector(3));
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

	MIR::FValueRef Value = Em.Extern<FActorAndObjectPositionExtern>({ Mode, Origin == EPositionOrigin::Absolute });
	if (Origin == EPositionOrigin::Absolute && !UE::MaterialTranslatorUtils::IsLWCEnabled())
	{
		Value = Em.CastToFloatKind(Value);
	}
	return Value;
}

MIR::FValueRef EmitPixelNormalWS(MIR::FEmitter& Em)
{
	// The pixel normal of a material bake is derived from the UV layout the mesh is flattened on, so use the vertex normal instead.
	if (IsMaterialExport(Em))
	{
		return EmitVertexNormal(Em);
	}

	static const MIR::FExternInlineDeclaration Decl{ .Type = MIR::FType::MakeFloatVector(3), .Flags = MIR::EExternFlags::Inline | MIR::EExternFlags::ZeroDifferentials | MIR::EExternFlags::Pure, .CodeHLSL = TEXT("Parameters.WorldNormal"), .GraphProperties = MIR::EGraphProperties::ReadsPixelNormal, .PrecisionFlags = MIR::EPrecisionFlags::HalfRequested };
	return Em.Extern<MIR::FExternFromInlineDecl>(&Decl);
}

MIR::FValueRef EmitViewProperty(MIR::FEmitter& Em, EMaterialExposedViewProperty Property, bool bInvProperty)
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

	const MIR::FType PropertyType = TypeFromMaterialValue(Em, PropertyMeta.Type);
	MIR::FValueRef Result = Em.Extern<FViewPropertyExtern>({ &PropertyMeta, bInvProperty && bHasCustomInverseCode, PropertyType });

	// CastToNonLWCIfDisabled
	TOptional<MIR::FPrimitive> PrimitiveType = PropertyType.AsPrimitive();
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
	// Lightmass renders a single still frame.
	if (IsLightmassExport(Em))
	{
		return Em.ConstantFloat(0.0f);
	}

	MIR::FValueRef GameTime = Em.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float1, TEXT("View.<PREVFRAME>GameTime") });

	// Time needs precision proportional to the frame delta (~0.016s at 60 fps), which half loses after just a handful of
	// seconds of uptime.  See EPrecisionFlags::Unbounded for how this propagates and where it gets cancelled.
	GameTime->PrecisionFlags |= MIR::EPrecisionFlags::Unbounded;

	return GameTime;
}

MIR::FValueRef EmitRealTime(MIR::FEmitter& Em)
{
	// Same as game time, see EmitGameTime.
	if (IsLightmassExport(Em))
	{
		return Em.ConstantFloat(0.0f);
	}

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
	return EmitExternFromMaterialDecl(Em, NAME_VertexNormal);
}

MIR::FValueRef EmitVertexTangent(MIR::FEmitter& Em)
{
	static const FName NAME_VertexTangent("VertexTangent");
	return EmitExternFromMaterialDecl(Em, NAME_VertexTangent);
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
	const bool bIsUIDomain = (Em.IsCompatibilityMode() && SourceExpression)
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
