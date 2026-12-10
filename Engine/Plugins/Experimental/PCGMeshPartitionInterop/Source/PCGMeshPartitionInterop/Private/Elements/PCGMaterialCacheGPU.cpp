// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGMaterialCacheGPU.h"

#include "PCGContext.h"
#include "PCGModule.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGDataDescription.h"
#include "Compute/PCGKernelHelpers.h"
#include "Compute/PCGPinPropertiesGPU.h"
#include "Data/PCGMeshTerrainSectionData.h"
#include "Elements/PCGMaterialCacheCommon.h"
#include "Elements/PCGMaterialCacheProjectToSurface.h"
#include "Elements/PCGMaterialCacheSampler.h"
#include "Elements/PCGMaterialCacheUVToSurface.h"
#include "Graph/PCGGPUGraphCompilationContext.h"
#include "Utils/PCGLogErrors.h"
#include "ComputeFramework/ShaderParamTypeDefinition.h"
#include "MaterialCache/IMaterialCacheTagProvider.h"
#include "MaterialCache/MaterialCache.h"
#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheFieldParameters.h"
#include "MaterialCache/MaterialCacheVirtualTextureTag.h"
#include "EngineModule.h"
#include "GlobalRenderResources.h"
#include "RendererInterface.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIStaticStates.h"
#include "SceneUniformBuffer.h"
#include "ShaderCore.h"
#include "ShaderParameterMetadataBuilder.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMaterialCacheGPU)

#define LOCTEXT_NAMESPACE "PCGMaterialCacheGPU"

static constexpr int32 GPCGMaterialCacheGPUMaxAttributes = 16;
static constexpr int32 GPCGMaterialCacheGPUAttributesPerVector = 4;

static const TCHAR* GPCGMaterialCacheGPUCommonPath = TEXT("/PCGMeshPartitionInteropShaders/PCGMaterialCacheSampleCommon.ush");
static const TCHAR* GPCGMaterialCacheGPUSolvePath = TEXT("/PCGMeshPartitionInteropShaders/PCGMaterialCacheUVToSurfaceSolve.ush");
static const TCHAR* GPCGMaterialCacheGPUSamplePath = TEXT("/PCGMeshPartitionInteropShaders/PCGMaterialCacheSample.ush");
static const TCHAR* GPCGMaterialCacheGPUUVToSurfacePath = TEXT("/PCGMeshPartitionInteropShaders/PCGMaterialCacheUVToSurface.ush");
static const TCHAR* GPCGMaterialCacheGPUProjectPath = TEXT("/PCGMeshPartitionInteropShaders/PCGMaterialCacheProject.ush");
static const TCHAR* GPCGMaterialCacheGPUMaterialCommonPath = TEXT("/Engine/Private/MaterialCache/MaterialCacheMaterialCommon.ush");
static const TCHAR* GPCGMaterialCacheGPUFieldProjectionPath = TEXT("/Engine/Private/MaterialCache/MaterialCacheFieldProjection.ush");

static const FName GPCGMaterialCacheGPUHitAttribute = TEXT("MaterialCacheHit");
static const FName GPCGMaterialCacheGPUProjectedAttribute = TEXT("MaterialCacheProjected");

BEGIN_SHADER_PARAMETER_STRUCT(FPCGMaterialCacheGPUParameters, )
	SHADER_PARAMETER_SRV(StructuredBuffer<FMaterialCacheTagEntry>, TagBuffer)
	SHADER_PARAMETER_TEXTURE(Texture2D<uint4>, PageTable)
	SHADER_PARAMETER_SRV_ARRAY(Texture2D, PhysicalTextures, [MaterialCacheMaxRuntimeLayers])
	SHADER_PARAMETER_SAMPLER(SamplerState, PhysicalSampler)
	SHADER_PARAMETER(FUintVector4, PhysicalUniform)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, TagOffsets)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, MipLevels)
	SHADER_PARAMETER(uint32, SectionCount)
	SHADER_PARAMETER(int32, UVAttributeId)
	SHADER_PARAMETER(int32, SectionIndexAttributeId)
	SHADER_PARAMETER(int32, HitAttributeId)
	SHADER_PARAMETER_ARRAY(FIntVector4, OutputAttributeIds, [GPCGMaterialCacheGPUMaxAttributes / GPCGMaterialCacheGPUAttributesPerVector])
	SHADER_PARAMETER(int32, SeedCountAttributeId)
	SHADER_PARAMETER(FIntVector4, SeedAttributeIds)
	SHADER_PARAMETER(int32, SeedBoxMinAttributeId)
	SHADER_PARAMETER(int32, SeedBoxMaxAttributeId)
	SHADER_PARAMETER(uint32, MaxIterations)
	SHADER_PARAMETER(float, Tolerance)
	SHADER_PARAMETER(float, UVTolerance)
	SHADER_PARAMETER(float, StepSize)
	SHADER_PARAMETER(float, MaxStep)
	SHADER_PARAMETER(float, SeedRadius)
	SHADER_PARAMETER_STRUCT_INCLUDE(FMaterialCacheFieldParameters, Field)
END_SHADER_PARAMETER_STRUCT()

struct FPCGMaterialCacheGPUBinding
{
	/** HLSL type */
	const TCHAR* Type;

	/** Member name */
	const TCHAR* Name;
};

static const FPCGMaterialCacheGPUBinding GPCGMaterialCacheGPUBindings[] =
{
	{ TEXT("StructuredBuffer<FMaterialCacheTagEntry>"), TEXT("TagBuffer") },
	{ TEXT("Texture2D<uint4>"),                         TEXT("PageTable") },
	{ TEXT("SamplerState"),                             TEXT("PhysicalSampler") },
	{ TEXT("uint4"),                                    TEXT("PhysicalUniform") },
	{ TEXT("StructuredBuffer<uint>"),                   TEXT("TagOffsets") },
	{ TEXT("StructuredBuffer<float>"),                  TEXT("MipLevels") },
	{ TEXT("uint"),                                     TEXT("SectionCount") },
	{ TEXT("int"),                                      TEXT("UVAttributeId") },
	{ TEXT("int"),                                      TEXT("SectionIndexAttributeId") },
	{ TEXT("int"),                                      TEXT("HitAttributeId") },
	{ TEXT("int"),                                      TEXT("SeedCountAttributeId") },
	{ TEXT("int4"),                                     TEXT("SeedAttributeIds") },
	{ TEXT("int"),                                      TEXT("SeedBoxMinAttributeId") },
	{ TEXT("int"),                                      TEXT("SeedBoxMaxAttributeId") },
	{ TEXT("uint"),                                     TEXT("MaxIterations") },
	{ TEXT("float"),                                    TEXT("Tolerance") },
	{ TEXT("float"),                                    TEXT("UVTolerance") },
	{ TEXT("float"),                                    TEXT("StepSize") },
	{ TEXT("float"),                                    TEXT("MaxStep") },
	{ TEXT("float"),                                    TEXT("SeedRadius") },
};

struct FPCGMaterialCacheGPUFieldBinding
{
	/** HLSL type */
	const TCHAR* Type;

	/** Member name */
	const TCHAR* Name;

	/** Define the field shaders read it through */
	const TCHAR* Define;
};

static const FPCGMaterialCacheGPUFieldBinding GPCGMaterialCacheGPUFieldBindings[] =
{
	{ TEXT("Texture3D<float4>"),       TEXT("FieldAtlas"),         TEXT("MATERIAL_CACHE_FIELD_ATLAS") },
	{ TEXT("StructuredBuffer<uint4>"), TEXT("FieldEntries"),       TEXT("MATERIAL_CACHE_FIELD_ENTRIES") },
	{ TEXT("StructuredBuffer<uint4>"), TEXT("FieldMomentsBlocks"), TEXT("MATERIAL_CACHE_FIELD_MOMENTS_BLOCKS") },
	{ TEXT("StructuredBuffer<uint4>"), TEXT("FieldMoments"),       TEXT("MATERIAL_CACHE_FIELD_MOMENTS") },
	{ TEXT("StructuredBuffer<uint>"),  TEXT("FieldOccupancyMips"), TEXT("MATERIAL_CACHE_FIELD_OCCUPANCY_MIPS") },
	{ TEXT("StructuredBuffer<uint4>"), TEXT("FieldLeafSlots"),     TEXT("MATERIAL_CACHE_FIELD_LEAF_SLOTS") },
	{ TEXT("float3"),                  TEXT("FieldInvAtlasSize"),  TEXT("MATERIAL_CACHE_FIELD_INV_ATLAS_SIZE") },
};

static const TCHAR* GetPCGMaterialCacheGPUSetter(int32 ComponentCount)
{
	switch (ComponentCount)
	{
	case 1:
		return TEXT("Out_SetFloat");
	case 2:
		return TEXT("Out_SetFloat2");
	case 3:
		return TEXT("Out_SetFloat3");
	default:
		return TEXT("Out_SetFloat4");
	}
}

static const TCHAR* GetPCGMaterialCacheGPUSwizzle(int32 ComponentCount)
{
	switch (ComponentCount)
	{
	case 1:
		return TEXT("x");
	case 2:
		return TEXT("xy");
	case 3:
		return TEXT("xyz");
	default:
		return TEXT("xyzw");
	}
}

static FString GetPCGMaterialCacheGPUAttributeName(const FMaterialCacheAttributeDecl& Declaration)
{
	return GetMaterialCacheAttributeDisplayName(Declaration);
}

static EPCGKernelAttributeType GetPCGMaterialCacheGPUAttributeType(const FMaterialCacheAttributeDecl& Declaration)
{
	switch (GetMaterialCacheAttributeComponentCount(Declaration.Attribute, false))
	{
	case 1:
		return EPCGKernelAttributeType::Float;
	case 2:
		return EPCGKernelAttributeType::Float2;
	case 3:
		return EPCGKernelAttributeType::Float3;
	default:
		return EPCGKernelAttributeType::Float4;
	}
}

static FString GetPCGMaterialCacheLayerSwizzle(const FMaterialCacheLayer& Layer, int32 AttributeIndex)
{
	const uint8 Offset         = GetMaterialCacheLayerAttributeSwizzleOffset(Layer, AttributeIndex, true);
	const uint8 ComponentCount = GetMaterialCacheLayerAttributeComponentCount(Layer, AttributeIndex, true);

	return FString(TEXT("xyzw")).Mid(Offset, ComponentCount);
}

static FString GetPCGMaterialCacheAttributeHLSL(const FMaterialCacheLayer& Layer, int32 LayerIndex, int32 AttributeIndex)
{
	const EMaterialCacheAttribute Attribute = Layer.Attributes[AttributeIndex].Attribute;

	// Special case
	if (Layer.bYCoCg)
	{
		return FString::Printf(TEXT("VirtualTextureUnpackBaseColorYCoCg(Layer%d.xyzw)"), LayerIndex);
	}

	// Identity layers have a fixed packing, the same the material unpacks
	switch (Layer.Identity)
	{
	case EMaterialCacheAttributeIdentity::BaseColorRoughness:
		return FString::Printf(TEXT("Layer%d.%s"), LayerIndex, Attribute == EMaterialCacheAttribute::BaseColor ? TEXT("xyz") : TEXT("w"));
	case EMaterialCacheAttributeIdentity::NormalSpecularOpacity:
		switch (Attribute)
		{
		case EMaterialCacheAttribute::Normal:
			return FString::Printf(TEXT("UnpackMaterialCacheTSNormal(Layer%d.xy)"), LayerIndex);
		case EMaterialCacheAttribute::Specular:
			return FString::Printf(TEXT("Layer%d.z"), LayerIndex);
		default:
			return FString::Printf(TEXT("Layer%d.w"), LayerIndex);
		}
	case EMaterialCacheAttributeIdentity::SpecularRoughnessMetallicOpacity:
		switch (Attribute)
		{
		case EMaterialCacheAttribute::Specular:
			return FString::Printf(TEXT("Layer%d.x"), LayerIndex);
		case EMaterialCacheAttribute::Roughness:
			return FString::Printf(TEXT("Layer%d.y"), LayerIndex);
		case EMaterialCacheAttribute::Metallic:
			return FString::Printf(TEXT("Layer%d.z"), LayerIndex);
		default:
			return FString::Printf(TEXT("Layer%d.w"), LayerIndex);
		}
	case EMaterialCacheAttributeIdentity::MetallicWorldPositionOffset:
		return FString::Printf(TEXT("Layer%d.%s"), LayerIndex, Attribute == EMaterialCacheAttribute::Metallic ? TEXT("x") : TEXT("yzw"));
	case EMaterialCacheAttributeIdentity::RoughnessMetallic:
		return FString::Printf(TEXT("Layer%d.%s"), LayerIndex, Attribute == EMaterialCacheAttribute::Roughness ? TEXT("x") : TEXT("y"));
	case EMaterialCacheAttributeIdentity::Displacement:
		return FString::Printf(TEXT("Layer%d.x"), LayerIndex);
	default:
		break;
	}

	const FString Value = FString::Printf(TEXT("Layer%d.%s"), LayerIndex, *GetPCGMaterialCacheLayerSwizzle(Layer, AttributeIndex));

	switch (Attribute)
	{
	case EMaterialCacheAttribute::Normal:
		return Layer.bWorldSpaceNormals
			? FString::Printf(TEXT("normalize(UnpackMaterialCacheWSShadingNormal(%s))"), *Value)
			: FString::Printf(TEXT("UnpackMaterialCacheTSNormal(%s)"), *Value);
	default:
		return Value;
	}
}

static FString PadPCGMaterialCacheAttributeHLSL(const FString& Value, EMaterialCacheAttribute Attribute)
{
	switch (GetMaterialCacheAttributeComponentCount(Attribute, false))
	{
	case 1:
		return FString::Printf(TEXT("float4(%s, 0.0f, 0.0f, 0.0f)"), *Value);
	case 2:
		return FString::Printf(TEXT("float4(%s, 0.0f, 0.0f)"), *Value);
	case 3:
		return FString::Printf(TEXT("float4(%s, 0.0f)"), *Value);
	default:
		return Value;
	}
}

static void GeneratePCGMaterialCacheSampleHLSL(const FMaterialCacheTagLayout& Layout, FString& OutHLSL, uint32& OutLayerMask)
{
	FString Fetches;
	FString Writes;
	int32   AttributeCount = 0;

	// Same order the sampler names its attributes in
	for (int32 LayerIndex = 0; LayerIndex < Layout.Layers.Num(); LayerIndex++)
	{
		const FMaterialCacheLayer& Layer = Layout.Layers[LayerIndex];
		bool bFetched = false;

		for (int32 AttributeIndex = 0; AttributeIndex < Layer.Attributes.Num(); AttributeIndex++)
		{
			const EMaterialCacheAttribute Attribute = Layer.Attributes[AttributeIndex].Attribute;
			if (IsMaterialCacheAttributeDerived(Attribute))
			{
				continue;
			}

			if (!bFetched)
			{
				Fetches += FString::Printf(TEXT("\tconst float4 Layer%d = PhysicalTextures_%d.SampleLevel(PhysicalSampler, PhysicalUV, 0.0f);\n"), LayerIndex, LayerIndex);
				OutLayerMask |= 1u << LayerIndex;
				bFetched = true;
			}

			Writes += FString::Printf(
				TEXT("\tOutValues[%d] = %s;\n"),
				AttributeCount++,
				*PadPCGMaterialCacheAttributeHLSL(GetPCGMaterialCacheAttributeHLSL(Layer, LayerIndex, AttributeIndex), Attribute)
			);
		}
	}

	OutHLSL += FString::Printf(TEXT("#define PCG_MATERIAL_CACHE_SAMPLE_ATTRIBUTE_COUNT %du\n\n"), AttributeCount);
	OutHLSL += TEXT("void ReadPCGMaterialCacheAttributes(float2 PhysicalUV, out float4 OutValues[PCG_MATERIAL_CACHE_SAMPLE_ATTRIBUTE_COUNT])\n{\n");
	OutHLSL += Fetches;
	OutHLSL += TEXT("\n");
	OutHLSL += Writes;
	OutHLSL += TEXT("}\n\n");
}

static bool GeneratePCGMaterialCacheSurfacePlaneHLSL(const FMaterialCacheTagLayout& Layout, FString& OutHLSL, uint32& OutLayerMask)
{
	FString Normal;
	FString Plane;
	int32   NormalLayer = INDEX_NONE;
	int32   PlaneLayer  = INDEX_NONE;

	for (int32 LayerIndex = 0; LayerIndex < Layout.Layers.Num(); LayerIndex++)
	{
		const FMaterialCacheLayer& Layer = Layout.Layers[LayerIndex];
		if (Layer.bYCoCg || Layer.Identity != EMaterialCacheAttributeIdentity::None)
		{
			continue;
		}

		for (int32 AttributeIndex = 0; AttributeIndex < Layer.Attributes.Num(); AttributeIndex++)
		{
			const FString Value = FString::Printf(TEXT("PhysicalTextures_%d.SampleLevel(PhysicalSampler, PhysicalUV, 0.0f).%s"), LayerIndex, *GetPCGMaterialCacheLayerSwizzle(Layer, AttributeIndex));

			switch (Layer.Attributes[AttributeIndex].Attribute)
			{
			case EMaterialCacheAttribute::Normal:
				// The plane is packed along the geometric normal
				if (Layer.bWorldSpaceNormals)
				{
					Normal      = FString::Printf(TEXT("UnpackMaterialCacheWSGeometricNormal(%s)"), *Value);
					NormalLayer = LayerIndex;
				}
				break;
			case EMaterialCacheAttribute::SurfaceDistance:
				Plane      = Value;
				PlaneLayer = LayerIndex;
				break;
			default:
				break;
			}
		}
	}

	// Nothing to project onto?
	if (Normal.IsEmpty() || Plane.IsEmpty())
	{
		return false;
	}

	OutLayerMask |= (1u << NormalLayer) | (1u << PlaneLayer);

	OutHLSL += FString::Printf(TEXT("float3 SamplePCGMaterialCacheGeometricNormal(float2 PhysicalUV)\n{\n\treturn %s;\n}\n\n"), *Normal);
	OutHLSL += FString::Printf(TEXT("float SamplePCGMaterialCachePackedPlane(float2 PhysicalUV)\n{\n\treturn %s;\n}\n\n"), *Plane);

	return true;
}

static FMaterialCacheTagLayout GetPCGMaterialCacheGPULayout(const TSoftObjectPtr<UMaterialCacheVirtualTextureTag>& Tag)
{
	// The layout the section textures are created with
	FMaterialCacheTagLayout Layout;
	if (UMaterialCacheVirtualTextureTag* TagHandle = Tag.LoadSynchronous())
	{
		Layout = TagHandle->GetRuntimeLayout();
	}

	if (Layout.Layers.IsEmpty())
	{
		PackMaterialCacheAttributeLayers(DefaultMaterialCacheAttributes, Layout.Layers);
	}

	return Layout;
}

static const TSoftObjectPtr<UMaterialCacheVirtualTextureTag>& GetPCGMaterialCacheGPUTag(const UE::MeshPartition::UPCGMaterialCacheGPUKernel* Kernel)
{
	using namespace UE::MeshPartition;

	switch (Kernel->GetKind())
	{
	case EPCGMaterialCacheGPUKernel::Sample:
		return CastChecked<UPCGMaterialCacheSamplerSettings>(Kernel->GetSettings())->Tag;
	case EPCGMaterialCacheGPUKernel::UVToSurface:
		return CastChecked<UPCGMaterialCacheUVToSurfaceSettings>(Kernel->GetSettings())->Tag;
	default:
		return CastChecked<UPCGMaterialCacheProjectToSurfaceSettings>(Kernel->GetSettings())->Tag;
	}
}

static const UE::MeshPartition::FPCGMaterialCacheResolution& GetPCGMaterialCacheGPUResolution(const UE::MeshPartition::UPCGMaterialCacheGPUKernel* Kernel)
{
	using namespace UE::MeshPartition;

	switch (Kernel->GetKind())
	{
	case EPCGMaterialCacheGPUKernel::Sample:
		return CastChecked<UPCGMaterialCacheSamplerSettings>(Kernel->GetSettings())->Resolution;
	case EPCGMaterialCacheGPUKernel::UVToSurface:
		return CastChecked<UPCGMaterialCacheUVToSurfaceSettings>(Kernel->GetSettings())->Resolution;
	default:
		return CastChecked<UPCGMaterialCacheProjectToSurfaceSettings>(Kernel->GetSettings())->Resolution;
	}
}

static int32 GetPCGMaterialCacheGPUUVAttributeId(FPCGContext* Context, UPCGDataBinding* Binding, const UE::MeshPartition::UPCGMaterialCacheGPUKernel* Kernel, const FPCGAttributePropertyInputSelector& Selector)
{
	// Missing? Every point misses instead of reading a zero UV
	const TSharedPtr<const FPCGDataCollectionDesc> InputDesc = Binding->GetCachedKernelPinDataDesc(Kernel, PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true);
	if (Selector.GetSelection() == EPCGAttributePropertySelection::Attribute && (!InputDesc || !InputDesc->ContainsAttributeOnAnyData(Selector.GetAttributeName())))
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("NoUVs", "Points have no UV attribute, every point misses."), Context);
		return INDEX_NONE;
	}

	return Binding->GetAttributeId(FPCGKernelAttributeKey(Selector, EPCGKernelAttributeType::Float2));
}

UE::MeshPartition::EPCGMaterialCacheGPUKernel UE::MeshPartition::UPCGMaterialCacheGPUKernel::GetKind() const
{
	if (GetSettings()->IsA<UPCGMaterialCacheSamplerSettings>())
	{
		return EPCGMaterialCacheGPUKernel::Sample;
	}

	return GetSettings()->IsA<UPCGMaterialCacheUVToSurfaceSettings>() ? EPCGMaterialCacheGPUKernel::UVToSurface : EPCGMaterialCacheGPUKernel::Project;
}

FMaterialCacheTagLayout UE::MeshPartition::UPCGMaterialCacheGPUKernel::GetLayout() const
{
	return GetPCGMaterialCacheGPULayout(GetPCGMaterialCacheGPUTag(this));
}

void UE::MeshPartition::UPCGMaterialCacheGPUKernel::GetSampledAttributes(TArray<FMaterialCacheAttributeDecl>& OutAttributes) const
{
	if (GetKind() != EPCGMaterialCacheGPUKernel::Sample)
	{
		return;
	}

	// Same order the generated read fills its values in
	for (const FMaterialCacheLayer& Layer : GetLayout().Layers)
	{
		for (const FMaterialCacheAttributeDecl& Declaration : Layer.Attributes)
		{
			if (!IsMaterialCacheAttributeDerived(Declaration.Attribute) && OutAttributes.Num() < GPCGMaterialCacheGPUMaxAttributes)
			{
				OutAttributes.Add(Declaration);
			}
		}
	}
}

uint32 UE::MeshPartition::UPCGMaterialCacheGPUKernel::GenerateSource(FString& OutSource) const
{
	const FMaterialCacheTagLayout Layout = GetLayout();

	OutSource = FString::Printf(TEXT("#include \"%s\"\n\n"), GPCGMaterialCacheGPUCommonPath);

	uint32 LayerMask = 0;

	switch (GetKind())
	{
	case EPCGMaterialCacheGPUKernel::UVToSurface:
		GeneratePCGMaterialCacheSurfacePlaneHLSL(Layout, OutSource, LayerMask);
		OutSource += FString::Printf(TEXT("#include \"%s\"\n"), GPCGMaterialCacheGPUSolvePath);
		OutSource += FString::Printf(TEXT("#include \"%s\"\n"), GPCGMaterialCacheGPUUVToSurfacePath);
		break;
	case EPCGMaterialCacheGPUKernel::Project:
		GeneratePCGMaterialCacheSurfacePlaneHLSL(Layout, OutSource, LayerMask);
		OutSource += FString::Printf(TEXT("#include \"%s\"\n"), GPCGMaterialCacheGPUProjectPath);
		break;
	default:
	{
		GeneratePCGMaterialCacheSampleHLSL(Layout, OutSource, LayerMask);

		TArray<FMaterialCacheAttributeDecl> Attributes;
		GetSampledAttributes(Attributes);

		// Each value lands in its attribute at its own width
		OutSource += TEXT("void WritePCGMaterialCacheGPUAttributes(uint DataIndex, uint ElementIndex, float4 Values[PCG_MATERIAL_CACHE_SAMPLE_ATTRIBUTE_COUNT])\n{\n");
		for (int32 AttributeIndex = 0; AttributeIndex < Attributes.Num(); AttributeIndex++)
		{
			const int32 ComponentCount = GetMaterialCacheAttributeComponentCount(Attributes[AttributeIndex].Attribute, false);

			OutSource += FString::Printf(
				TEXT("\t%s(DataIndex, ElementIndex, OutputAttributeIds[%d][%d], Values[%d].%s);\n"),
				GetPCGMaterialCacheGPUSetter(ComponentCount),
				AttributeIndex / GPCGMaterialCacheGPUAttributesPerVector,
				AttributeIndex % GPCGMaterialCacheGPUAttributesPerVector,
				AttributeIndex,
				GetPCGMaterialCacheGPUSwizzle(ComponentCount)
			);
		}
		OutSource += TEXT("}\n\n");

		OutSource += FString::Printf(TEXT("#include \"%s\"\n"), GPCGMaterialCacheGPUSamplePath);
		break;
	}
	}

	return LayerMask;
}

TSharedPtr<const FPCGDataCollectionDesc> UE::MeshPartition::UPCGMaterialCacheGPUKernel::ComputeOutputBindingDataDesc(FName InOutputPinLabel, UPCGDataBinding* InBinding) const
{
	check(InBinding);

	const FPCGKernelPin InputKernelPin(GetKernelIndex(), PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true);
	const TSharedPtr<const FPCGDataCollectionDesc> InputDesc = InBinding->ComputeKernelPinDataDesc(InputKernelPin);
	if (!InputDesc || GetKind() == EPCGMaterialCacheGPUKernel::UVToSurface)
	{
		return InputDesc;
	}

	TSharedPtr<FPCGDataCollectionDesc> OutputDesc = FPCGDataCollectionDesc::MakeSharedFrom(InputDesc);

	// Sampled attributes and the hit flag join every input data
	if (GetKind() == EPCGMaterialCacheGPUKernel::Sample)
	{
		OutputDesc->AddAttributeToAllData(FPCGKernelAttributeKey(GPCGMaterialCacheGPUHitAttribute, EPCGKernelAttributeType::Bool), InBinding);

		TArray<FMaterialCacheAttributeDecl> Attributes;
		GetSampledAttributes(Attributes);

		for (const FMaterialCacheAttributeDecl& Declaration : Attributes)
		{
			OutputDesc->AddAttributeToAllData(FPCGKernelAttributeKey(FName(*GetPCGMaterialCacheGPUAttributeName(Declaration)), GetPCGMaterialCacheGPUAttributeType(Declaration)), InBinding);
		}

		return OutputDesc;
	}

	// Projection writes all of its keys
	TArray<FPCGKernelAttributeKey> Keys;
	GetKernelAttributeKeys(Keys);

	for (const FPCGKernelAttributeKey& Key : Keys)
	{
		OutputDesc->AddAttributeToAllData(Key, InBinding);
	}

	return OutputDesc;
}

int UE::MeshPartition::UPCGMaterialCacheGPUKernel::ComputeThreadCount(const UPCGDataBinding* InBinding) const
{
	const TSharedPtr<const FPCGDataCollectionDesc> OutputDesc = InBinding->GetCachedKernelPinDataDesc(this, PCGPinConstants::DefaultOutputLabel, /*bIsInput=*/false);

	return OutputDesc ? OutputDesc->ComputeTotalElementCount() : 0;
}

void UE::MeshPartition::UPCGMaterialCacheGPUKernel::GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const
{
	if (!GetSettings())
	{
		return;
	}

	switch (GetKind())
	{
	case EPCGMaterialCacheGPUKernel::Sample:
	{
		const UPCGMaterialCacheSamplerSettings* Settings = CastChecked<UPCGMaterialCacheSamplerSettings>(GetSettings());

		OutKeys.AddUnique(FPCGKernelAttributeKey(Settings->UVAttribute, EPCGKernelAttributeType::Float2));
		OutKeys.AddUnique(FPCGKernelAttributeKey(Settings->SectionIndexAttribute, EPCGKernelAttributeType::Int));
		OutKeys.AddUnique(FPCGKernelAttributeKey(GPCGMaterialCacheGPUHitAttribute, EPCGKernelAttributeType::Bool));

		TArray<FMaterialCacheAttributeDecl> Attributes;
		GetSampledAttributes(Attributes);

		for (const FMaterialCacheAttributeDecl& Declaration : Attributes)
		{
			OutKeys.AddUnique(FPCGKernelAttributeKey(FName(*GetPCGMaterialCacheGPUAttributeName(Declaration)), GetPCGMaterialCacheGPUAttributeType(Declaration)));
		}
		break;
	}
	case EPCGMaterialCacheGPUKernel::UVToSurface:
	{
		const UPCGMaterialCacheUVToSurfaceSettings* Settings = CastChecked<UPCGMaterialCacheUVToSurfaceSettings>(GetSettings());

		OutKeys.AddUnique(FPCGKernelAttributeKey(Settings->UVAttribute, EPCGKernelAttributeType::Float2));
		OutKeys.AddUnique(FPCGKernelAttributeKey(Settings->SectionIndexAttribute, EPCGKernelAttributeType::Int));
		OutKeys.AddUnique(FPCGKernelAttributeKey(PCGMaterialCacheConstants::SeedCountAttribute, EPCGKernelAttributeType::Int));
		OutKeys.AddUnique(FPCGKernelAttributeKey(PCGMaterialCacheConstants::SeedBoxMinAttribute, EPCGKernelAttributeType::Float3));
		OutKeys.AddUnique(FPCGKernelAttributeKey(PCGMaterialCacheConstants::SeedBoxMaxAttribute, EPCGKernelAttributeType::Float3));

		for (const FName& SeedAttribute : PCGMaterialCacheConstants::SeedAttributes)
		{
			OutKeys.AddUnique(FPCGKernelAttributeKey(SeedAttribute, EPCGKernelAttributeType::Float3));
		}
		break;
	}
	default:
		OutKeys.AddUnique(FPCGKernelAttributeKey(PCGMaterialCacheConstants::UVAttribute, EPCGKernelAttributeType::Float2));
		OutKeys.AddUnique(FPCGKernelAttributeKey(PCGMaterialCacheConstants::SectionIndexAttribute, EPCGKernelAttributeType::Int));
		OutKeys.AddUnique(FPCGKernelAttributeKey(GPCGMaterialCacheGPUProjectedAttribute, EPCGKernelAttributeType::Bool));
		break;
	}
}

void UE::MeshPartition::UPCGMaterialCacheGPUKernel::GetInputPins(TArray<FPCGPinProperties>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point);
	OutPins.Emplace(PCGMaterialCacheConstants::SectionLabel, FPCGDataTypeInfoMeshTerrainSection::AsId());
}

void UE::MeshPartition::UPCGMaterialCacheGPUKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point);
}

#if WITH_EDITOR
FString UE::MeshPartition::UPCGMaterialCacheGPUKernel::GetCookedSource(FPCGGPUCompilationContext& InOutContext) const
{
	FString Source;
	GenerateSource(Source);

	return Source;
}

void UE::MeshPartition::UPCGMaterialCacheGPUKernel::CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	Super::CreateAdditionalInputDataInterfaces(InOutContext, InObjectOuter, OutDataInterfaces);

	FString Unused;

	TObjectPtr<UPCGMaterialCacheGPUDataInterface> NodeDataInterface = InOutContext.NewObject_AnyThread<UPCGMaterialCacheGPUDataInterface>(InObjectOuter);
	NodeDataInterface->SetProducerKernel(this);
	NodeDataInterface->LayerMask = GenerateSource(Unused);

	OutDataInterfaces.Add(NodeDataInterface);
}

bool UE::MeshPartition::UPCGMaterialCacheGPUKernel::UploadInputPinDataToGPU(FName InPinLabel) const
{
	// Sections only resolve tags on the game thread
	return InPinLabel != PCGMaterialCacheConstants::SectionLabel;
}
#endif // WITH_EDITOR

void UE::MeshPartition::UPCGMaterialCacheGPUDataInterface::GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const
{
	OutFunctions.AddDefaulted_GetRef()
		.SetName(TEXT("PCGMaterialCache_ReadSectionCount"))
		.AddReturnType(EShaderFundamentalType::Uint);
}

void UE::MeshPartition::UPCGMaterialCacheGPUDataInterface::GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const
{
	InOutBuilder.AddNestedStruct<FPCGMaterialCacheGPUParameters>(UID);
}

void UE::MeshPartition::UPCGMaterialCacheGPUDataInterface::GetShaderHash(FString& InOutKey) const
{
	// Included sources are not part of the generated source hash
	GetShaderFileHashPlatformInvariant(GPCGMaterialCacheGPUCommonPath).AppendString(InOutKey);
	GetShaderFileHashPlatformInvariant(GPCGMaterialCacheGPUSolvePath).AppendString(InOutKey);
	GetShaderFileHashPlatformInvariant(GPCGMaterialCacheGPUSamplePath).AppendString(InOutKey);
	GetShaderFileHashPlatformInvariant(GPCGMaterialCacheGPUUVToSurfacePath).AppendString(InOutKey);
	GetShaderFileHashPlatformInvariant(GPCGMaterialCacheGPUProjectPath).AppendString(InOutKey);
	GetShaderFileHashPlatformInvariant(GPCGMaterialCacheGPUMaterialCommonPath).AppendString(InOutKey);
	GetShaderFileHashPlatformInvariant(GPCGMaterialCacheGPUFieldProjectionPath).AppendString(InOutKey);

	// Scene only, the view is never bound
	InOutKey += FString::Printf(TEXT("_SceneOnly_%08x_%08x"), LayerMask, TShaderParameterStructTypeInfo<FSceneUniformParameters>::GetStructMetadata()->GetLayoutHash());
}

void UE::MeshPartition::UPCGMaterialCacheGPUDataInterface::GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const
{
	// Field reads go through our bindings, not the scene
	for (const FPCGMaterialCacheGPUFieldBinding& Binding : GPCGMaterialCacheGPUFieldBindings)
	{
		OutHLSL += FString::Printf(TEXT("%s %s_%s;\n#define %s %s_%s\n"), Binding.Type, *InDataInterfaceName, Binding.Name, Binding.Define, *InDataInterfaceName, Binding.Name);
	}

	OutHLSL += FString::Printf(TEXT("#define MATERIAL_CACHE_FIELD_ATLAS_SAMPLER %s_PhysicalSampler\n"), *InDataInterfaceName);
	OutHLSL += TEXT("#define NUM_VIRTUALTEXTURE_SAMPLES 1\n");
	OutHLSL += FString::Printf(TEXT("#include \"%s\"\n"), GPCGMaterialCacheGPUMaterialCommonPath);
	OutHLSL += FString::Printf(TEXT("#include \"%s\"\n\n"), GPCGMaterialCacheGPUFieldProjectionPath);

	// Prefixed as the compute graph names the members, aliased to what the kernels read
	for (const FPCGMaterialCacheGPUBinding& Binding : GPCGMaterialCacheGPUBindings)
	{
		OutHLSL += FString::Printf(TEXT("%s %s_%s;\n#define %s %s_%s\n"), Binding.Type, *InDataInterfaceName, Binding.Name, Binding.Name, *InDataInterfaceName, Binding.Name);
	}

	OutHLSL += FString::Printf(
		TEXT("int4 %s_OutputAttributeIds[%d];\n#define OutputAttributeIds %s_OutputAttributeIds\n"),
		*InDataInterfaceName,
		GPCGMaterialCacheGPUMaxAttributes / GPCGMaterialCacheGPUAttributesPerVector,
		*InDataInterfaceName
	);

	// Only the layers the kernel reads
	for (uint32 LayerIndex = 0; LayerIndex < MaterialCacheMaxRuntimeLayers; LayerIndex++)
	{
		if (LayerMask & (1u << LayerIndex))
		{
			OutHLSL += FString::Printf(TEXT("Texture2D %s_PhysicalTextures_%u;\n#define PhysicalTextures_%u %s_PhysicalTextures_%u\n"), *InDataInterfaceName, LayerIndex, LayerIndex, *InDataInterfaceName, LayerIndex);
		}
	}

	OutHLSL += FString::Printf(TEXT("\nuint PCGMaterialCache_ReadSectionCount_%s()\n{\n\treturn SectionCount;\n}\n\n"), *InDataInterfaceName);
}

void UE::MeshPartition::UPCGMaterialCacheGPUDataInterface::GetUniformBuffers(TSet<const FShaderParametersMetadata*>& OutUniformBuffers) const
{
	// Declared for the shared headers, never read on the paths the kernels run
	OutUniformBuffers.Add(TShaderParameterStructTypeInfo<FSceneUniformParameters>::GetStructMetadata());
}

UComputeDataProvider* UE::MeshPartition::UPCGMaterialCacheGPUDataInterface::CreateDataProvider() const
{
	return NewObject<UPCGMaterialCacheGPUDataProvider>();
}

bool UE::MeshPartition::UPCGMaterialCacheGPUDataProvider::PrepareForExecute_GameThread(UPCGDataBinding* InBinding)
{
	const UPCGMaterialCacheGPUKernel* Kernel = CastChecked<UPCGMaterialCacheGPUKernel>(GetProducerKernel());

	// Section data is stripped from the GPU inputs, the context still holds it in Sections In Cell order
	TArray<FPCGMaterialCacheSection> Sections;
	TSet<const UPCGData*>            SeenSections;

	const TSharedPtr<FPCGContextHandle> ContextHandle = InBinding->GetContextHandle().Pin();
	FPCGContext*                        Context       = ContextHandle ? ContextHandle->GetContext() : nullptr;
	if (Context)
	{
		for (const FPCGTaggedData& Input : Context->InputData.TaggedData)
		{
			const UPCGMeshTerrainSectionData* SectionData = Cast<UPCGMeshTerrainSectionData>(Input.Data);
			if (SectionData && !SeenSections.Contains(SectionData))
			{
				SeenSections.Add(SectionData);
				Sections.Add(GetPCGMaterialCacheSection(SectionData->GetSectionActor()));
			}
		}
	}

	// Unresolved sections stay invalid slots, the kernel then misses
	FPCGMaterialCacheTag ResolvedTag;
	ResolvePCGMaterialCacheTag(nullptr, Sections, GetPCGMaterialCacheGPUTag(Kernel).LoadSynchronous(), GetPCGMaterialCacheGPUResolution(Kernel), ResolvedTag);

	TagGuid    = ResolvedTag.Layout.Guid;
	LayerCount = ResolvedTag.Layout.Layers.Num();
	TagOffsets = MoveTemp(ResolvedTag.TagOffsets);
	MipLevels  = MoveTemp(ResolvedTag.MipLevels);

	switch (Kernel->GetKind())
	{
	case EPCGMaterialCacheGPUKernel::Sample:
	{
		const UPCGMaterialCacheSamplerSettings* Settings = CastChecked<UPCGMaterialCacheSamplerSettings>(Kernel->GetSettings());

		UVAttributeId           = GetPCGMaterialCacheGPUUVAttributeId(Context, InBinding, Kernel, Settings->UVAttribute);
		SectionIndexAttributeId = InBinding->GetAttributeId(FPCGKernelAttributeKey(Settings->SectionIndexAttribute, EPCGKernelAttributeType::Int));
		HitAttributeId          = InBinding->GetAttributeId(FPCGKernelAttributeKey(GPCGMaterialCacheGPUHitAttribute, EPCGKernelAttributeType::Bool));

		TArray<FMaterialCacheAttributeDecl> Attributes;
		Kernel->GetSampledAttributes(Attributes);

		for (const FMaterialCacheAttributeDecl& Declaration : Attributes)
		{
			OutputAttributeIds.Add(InBinding->GetAttributeId(FPCGKernelAttributeKey(FName(*GetPCGMaterialCacheGPUAttributeName(Declaration)), GetPCGMaterialCacheGPUAttributeType(Declaration))));
		}
		break;
	}
	case EPCGMaterialCacheGPUKernel::UVToSurface:
	{
		const UPCGMaterialCacheUVToSurfaceSettings* Settings = CastChecked<UPCGMaterialCacheUVToSurfaceSettings>(Kernel->GetSettings());

		UVAttributeId           = GetPCGMaterialCacheGPUUVAttributeId(Context, InBinding, Kernel, Settings->UVAttribute);
		SectionIndexAttributeId = InBinding->GetAttributeId(FPCGKernelAttributeKey(Settings->SectionIndexAttribute, EPCGKernelAttributeType::Int));
		MaxIterations           = static_cast<uint32>(Settings->MaxIterations);
		Tolerance               = Settings->Tolerance;
		UVTolerance             = Settings->UVTolerance;
		StepSize                = Settings->StepSize;
		MaxStep                 = Settings->MaxStep;
		SeedRadius              = Settings->SeedRadius;

		// Seeded points solve from their seeds, the rest from where they are
		const TSharedPtr<const FPCGDataCollectionDesc> InputDesc = InBinding->GetCachedKernelPinDataDesc(Kernel, PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true);
		if (InputDesc && InputDesc->ContainsAttributeOnAnyData(PCGMaterialCacheConstants::SeedCountAttribute))
		{
			SeedCountAttributeId  = InBinding->GetAttributeId(FPCGKernelAttributeKey(PCGMaterialCacheConstants::SeedCountAttribute, EPCGKernelAttributeType::Int));
			SeedBoxMinAttributeId = InBinding->GetAttributeId(FPCGKernelAttributeKey(PCGMaterialCacheConstants::SeedBoxMinAttribute, EPCGKernelAttributeType::Float3));
			SeedBoxMaxAttributeId = InBinding->GetAttributeId(FPCGKernelAttributeKey(PCGMaterialCacheConstants::SeedBoxMaxAttribute, EPCGKernelAttributeType::Float3));

			for (int32 SeedIndex = 0; SeedIndex < PCGMaterialCacheConstants::MaxSeeds; SeedIndex++)
			{
				SeedAttributeIds[SeedIndex] = InBinding->GetAttributeId(FPCGKernelAttributeKey(PCGMaterialCacheConstants::SeedAttributes[SeedIndex], EPCGKernelAttributeType::Float3));
			}
		}
		break;
	}
	default:
	{
		const UPCGMaterialCacheProjectToSurfaceSettings* Settings = CastChecked<UPCGMaterialCacheProjectToSurfaceSettings>(Kernel->GetSettings());

		UVAttributeId           = InBinding->GetAttributeId(FPCGKernelAttributeKey(PCGMaterialCacheConstants::UVAttribute, EPCGKernelAttributeType::Float2));
		SectionIndexAttributeId = InBinding->GetAttributeId(FPCGKernelAttributeKey(PCGMaterialCacheConstants::SectionIndexAttribute, EPCGKernelAttributeType::Int));
		HitAttributeId          = InBinding->GetAttributeId(FPCGKernelAttributeKey(GPCGMaterialCacheGPUProjectedAttribute, EPCGKernelAttributeType::Bool));
		MaxIterations           = static_cast<uint32>(Settings->MaxIterations);
		Tolerance               = Settings->Tolerance;
		break;
	}
	}

	return true;
}

FComputeDataProviderRenderProxy* UE::MeshPartition::UPCGMaterialCacheGPUDataProvider::GetRenderProxy()
{
	return new FPCGMaterialCacheGPUDataProviderProxy(*this);
}

void UE::MeshPartition::UPCGMaterialCacheGPUDataProvider::Reset()
{
	TagGuid                 = FGuid();
	LayerCount              = 0;
	UVAttributeId           = INDEX_NONE;
	SectionIndexAttributeId = INDEX_NONE;
	HitAttributeId          = INDEX_NONE;
	SeedCountAttributeId    = INDEX_NONE;
	SeedAttributeIds        = FIntVector4(INDEX_NONE);
	SeedBoxMinAttributeId   = INDEX_NONE;
	SeedBoxMaxAttributeId   = INDEX_NONE;

	TagOffsets.Reset();
	MipLevels.Reset();
	OutputAttributeIds.Reset();

	Super::Reset();
}

UE::MeshPartition::FPCGMaterialCacheGPUDataProviderProxy::FPCGMaterialCacheGPUDataProviderProxy(const UPCGMaterialCacheGPUDataProvider& InProvider)
	: TagGuid(InProvider.TagGuid)
	, LayerCount(InProvider.LayerCount)
	, TagOffsets(InProvider.TagOffsets)
	, MipLevels(InProvider.MipLevels)
	, UVAttributeId(InProvider.UVAttributeId)
	, SectionIndexAttributeId(InProvider.SectionIndexAttributeId)
	, HitAttributeId(InProvider.HitAttributeId)
	, OutputAttributeIds(InProvider.OutputAttributeIds)
	, SeedCountAttributeId(InProvider.SeedCountAttributeId)
	, SeedAttributeIds(InProvider.SeedAttributeIds)
	, SeedBoxMinAttributeId(InProvider.SeedBoxMinAttributeId)
	, SeedBoxMaxAttributeId(InProvider.SeedBoxMaxAttributeId)
	, MaxIterations(InProvider.MaxIterations)
	, Tolerance(InProvider.Tolerance)
	, UVTolerance(InProvider.UVTolerance)
	, StepSize(InProvider.StepSize)
	, MaxStep(InProvider.MaxStep)
	, SeedRadius(InProvider.SeedRadius)
{
}

bool UE::MeshPartition::FPCGMaterialCacheGPUDataProviderProxy::IsValid(FValidationData const& InValidationData) const
{
	return InValidationData.ParameterStructSize == sizeof(FParameters);
}

void UE::MeshPartition::FPCGMaterialCacheGPUDataProviderProxy::AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData)
{
	// Never empty, a buffer needs an element
	if (TagOffsets.IsEmpty())
	{
		TagOffsets.Add(MATERIAL_CACHE_FIELD_INVALID_TAG);
		MipLevels.Add(0.0f);
	}

	TagOffsetsSRV = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("PCGMaterialCacheGPU.TagOffsets"), TagOffsets));
	MipLevelsSRV  = GraphBuilder.CreateSRV(CreateStructuredBuffer(GraphBuilder, TEXT("PCGMaterialCacheGPU.MipLevels"), MipLevels));
}

void UE::MeshPartition::FPCGMaterialCacheGPUDataProviderProxy::GatherDispatchData(FDispatchData const& InDispatchData)
{
	IMaterialCacheTagProvider*         TagProvider = GetRendererModule().GetMaterialCacheTagProvider();
	const FMaterialCacheTagBindingData Binding     = TagProvider->GetBindingData(TagGuid);
	const bool                         bBound      = Binding.TagBufferSRV && Binding.PageTableSRV;

	const TStridedView<FParameters> ParameterArray = MakeStridedParameterView<FParameters>(InDispatchData);

	for (int32 InvocationIndex = 0; InvocationIndex < ParameterArray.Num(); InvocationIndex++)
	{
		FParameters& Parameters = ParameterArray[InvocationIndex];

		// Bind the tag the same way a material samples it
		Parameters.TagBuffer       = bBound ? Binding.TagBufferSRV : GEmptyStructuredBufferWithUAV->ShaderResourceViewRHI.GetReference();
		Parameters.PageTable       = bBound ? Binding.PageTableSRV : GBlackUintTexture->TextureRHI.GetReference();
		Parameters.PhysicalSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		Parameters.PhysicalUniform = bBound ? TagProvider->GetUniformData(TagGuid).PackedTableUniform : FUintVector4(0, 0, 0, 0);

		for (uint32 LayerIndex = 0; LayerIndex < MaterialCacheMaxRuntimeLayers; LayerIndex++)
		{
			const bool bLayerBound = bBound && static_cast<int32>(LayerIndex) < FMath::Min(LayerCount, Binding.PhysicalTextureSRVs.Num());
			Parameters.PhysicalTextures[LayerIndex] = bLayerBound ? Binding.PhysicalTextureSRVs[LayerIndex] : GBlackTextureWithSRV->ShaderResourceViewRHI.GetReference();
		}

		Parameters.TagOffsets              = TagOffsetsSRV;
		Parameters.MipLevels               = MipLevelsSRV;
		Parameters.SectionCount            = TagOffsets.Num();
		Parameters.UVAttributeId           = UVAttributeId;
		Parameters.SectionIndexAttributeId = SectionIndexAttributeId;
		Parameters.HitAttributeId          = HitAttributeId;
		Parameters.SeedCountAttributeId    = SeedCountAttributeId;
		Parameters.SeedAttributeIds        = SeedAttributeIds;
		Parameters.SeedBoxMinAttributeId   = SeedBoxMinAttributeId;
		Parameters.SeedBoxMaxAttributeId   = SeedBoxMaxAttributeId;
		Parameters.MaxIterations           = MaxIterations;
		Parameters.Tolerance               = Tolerance;
		Parameters.UVTolerance             = UVTolerance;
		Parameters.StepSize                = StepSize;
		Parameters.MaxStep                 = MaxStep;
		Parameters.SeedRadius              = SeedRadius;

		for (int32 VectorIndex = 0; VectorIndex < GPCGMaterialCacheGPUMaxAttributes / GPCGMaterialCacheGPUAttributesPerVector; VectorIndex++)
		{
			FIntVector4 Ids(INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE);
			for (int32 ComponentIndex = 0; ComponentIndex < GPCGMaterialCacheGPUAttributesPerVector; ComponentIndex++)
			{
				const int32 AttributeIndex = VectorIndex * GPCGMaterialCacheGPUAttributesPerVector + ComponentIndex;
				Ids[ComponentIndex] = OutputAttributeIds.IsValidIndex(AttributeIndex) ? OutputAttributeIds[AttributeIndex] : INDEX_NONE;
			}

			Parameters.OutputAttributeIds[VectorIndex] = Ids;
		}

		GetMaterialCacheFieldParameters(Parameters.Field);
	}
}

bool UE::MeshPartition::FPCGMaterialCacheGPUOnlyElement::ExecuteInternal(FPCGContext* InContext) const
{
	PCGLog::LogErrorOnGraph(LOCTEXT("GPUOnly", "This node only runs on the GPU, points are passed through unchanged."), InContext);

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		FPCGTaggedData& Output = InContext->OutputData.TaggedData.Add_GetRef(Input);
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
	}

	return true;
}

TArray<FPCGPinProperties> UE::MeshPartition::GetPCGMaterialCacheGPUInputPinProperties()
{
	TArray<FPCGPinProperties> PinProperties;

	FPCGPinProperties& PointPin = PinProperties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point);
	PointPin.SetRequiredPin();

	FPCGPinProperties& SectionPin = PinProperties.Emplace_GetRef(PCGMaterialCacheConstants::SectionLabel, FPCGDataTypeInfoMeshTerrainSection::AsId());
	SectionPin.SetRequiredPin();

	return PinProperties;
}

#if WITH_EDITOR
void UE::MeshPartition::CreatePCGMaterialCacheGPUKernel(
	FPCGGPUCompilationContext& InOutContext,
	UObject* InObjectOuter,
	const UPCGSettings* Settings,
	const UPCGNode* Node,
	TArray<UPCGComputeKernel*>& OutKernels,
	TArray<FPCGKernelEdge>& OutEdges
)
{
	PCGKernelHelpers::FCreateKernelParams CreateParams(InObjectOuter, Settings, Node);
	CreateParams.NodeInputPinsToWire = { PCGPinConstants::DefaultInputLabel, PCGMaterialCacheConstants::SectionLabel };

	PCGKernelHelpers::CreateKernel<UPCGMaterialCacheGPUKernel>(InOutContext, CreateParams, OutKernels, OutEdges);
}
#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
