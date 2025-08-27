// Copyright Epic Games, Inc. All Rights Reserved.

#include "Data/Registry/PCGDataType.h"

#include "PCGData.h"
#include "PCGParamData.h"
#include "PCGSettings.h"
#include "Compute/Data/PCGProxyForGPUData.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGLandscapeData.h"
#include "Data/PCGLandscapeSplineData.h"
#include "Data/PCGPolygon2DData.h"
#include "Data/PCGRenderTargetData.h"
#include "Data/PCGPrimitiveData.h"
#include "Data/PCGSpatialData.h"
#include "Data/PCGSplineData.h"
#include "Data/PCGStaticMeshResourceData.h"
#include "Data/PCGTextureData.h"
#include "Data/PCGVirtualTextureData.h"
#include "Data/PCGVolumeData.h"
#include "Helpers/PCGSubgraphHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGDataType)

PCG_DEFINE_TYPE_INFO(FPCGDataTypeInfo, UPCGData)
PCG_DEFINE_TYPE_INFO_WITHOUT_CLASS(FPCGDataTypeInfoOther)

FPCGDataTypeBaseId::FPCGDataTypeBaseId(const UScriptStruct* InStruct)
	: Struct(InStruct && InStruct->IsChildOf(FPCGDataTypeInfo::StaticStruct()) ? InStruct : nullptr)
{
}

bool FPCGDataTypeBaseId::IsValid() const
{
	return Struct != nullptr;
}

bool FPCGDataTypeBaseId::IsChildOf(const FPCGDataTypeBaseId& Other) const
{
	return Struct && Struct->IsChildOf(Other.Struct);
}

FString FPCGDataTypeBaseId::ToString() const
{
	if (!IsValid())
	{
		return TEXT("None");
	}
	else if (Struct == FPCGDataTypeInfo::StaticStruct())
	{
		return TEXT("Any");
	}
	else
	{
		// Strip `PCGDataTypeInfo` of the name
		static const FString Prefix = FPCGDataTypeInfo::StaticStruct()->GetName();
		FString Result = Struct->GetName();
		Result.RemoveFromStart(Prefix);
		return Result;
	}
}

bool FPCGDataTypeInfo::SupportsConversion(const FPCGDataTypeIdentifier& Other) const
{
	// Any/Spatial/Composite can convert to concrete
	if (Other == EPCGDataType::Concrete)
	{
		const EPCGDataType ThisType = GetAssociatedLegacyType();
		return ThisType == EPCGDataType::Any || ThisType == EPCGDataType::Spatial || ThisType == EPCGDataType::Composite;
	}
	else
	{
		return false;
	}
}

UPCGNode* FPCGDataTypeInfo::AddConversionNode(const FPCGDataTypeIdentifier& Other, UPCGGraph* InGraph, UPCGPin* InUpstreamPin, UPCGPin* InDownstreamPin) const
{
	if (const TSubclassOf<UPCGSettings> SettingsClass = GetDefaultConversionSettings(Other))
	{
		return FPCGSubgraphHelpers::SpawnNodeAndConnect(InGraph, InUpstreamPin, InDownstreamPin, SettingsClass);
	}
	else
	{
		return nullptr;
	}
}

TSubclassOf<UPCGSettings> FPCGDataTypeInfo::GetDefaultConversionSettings(const FPCGDataTypeIdentifier& Other) const
{
	return nullptr;
}

#if WITH_EDITOR
FText FPCGDataTypeInfo::GetTooltip() const
{
	return FText{};
}

bool FPCGDataTypeInfo::Hidden() const
{
	return false;
}
#endif //WITH_EDITOR

FPCGDataTypeBaseId FPCGDataTypeBaseId::MakeFromLegacyType(EPCGDataType DataType)
{
	switch (DataType)
	{
	case EPCGDataType::Any:
		return Construct<FPCGDataTypeInfo>();
	case EPCGDataType::Point:
		return Construct<FPCGDataTypeInfoPoint>();
	case EPCGDataType::Spline:
		return Construct<FPCGDataTypeInfoSpline>();
	case EPCGDataType::LandscapeSpline:
		return Construct<FPCGDataTypeInfoLandscapeSpline>();
	case EPCGDataType::PolyLine:
		return Construct<FPCGDataTypeInfoPolyline>();
	case EPCGDataType::Polygon2D:
		return Construct<FPCGDataTypeInfoPolygon2D>();
	case EPCGDataType::Landscape:
		return Construct<FPCGDataTypeInfoLandscape>();
	case EPCGDataType::Texture:
		return Construct<FPCGDataTypeInfoTexture>();
	case EPCGDataType::RenderTarget:
		return Construct<FPCGDataTypeInfoRenderTarget>();
	case EPCGDataType::VirtualTexture:
		return Construct<FPCGDataTypeInfoVirtualTexture>();
	case EPCGDataType::BaseTexture:
		return Construct<FPCGDataTypeInfoBaseTexture>();
	case EPCGDataType::Surface:
		return Construct<FPCGDataTypeInfoSurface>();
	case EPCGDataType::Volume:
		return Construct<FPCGDataTypeInfoVolume>();
	case EPCGDataType::Primitive:
		return Construct<FPCGDataTypeInfoPrimitive>();
	case EPCGDataType::DynamicMesh:
		return Construct<FPCGDataTypeInfoDynamicMesh>();
	case EPCGDataType::StaticMeshResource:
		return Construct<FPCGDataTypeInfoStaticMeshResource>();
	case EPCGDataType::Concrete:
		return Construct<FPCGDataTypeInfoConcrete>();
	case EPCGDataType::Composite:
		return Construct<FPCGDataTypeInfoComposite>();
	case EPCGDataType::Spatial:
		return Construct<FPCGDataTypeInfoSpatial>();
	case EPCGDataType::ProxyForGPU:
		return Construct<FPCGDataTypeInfoProxyForGPU>();
	case EPCGDataType::Param:
		return Construct<FPCGDataTypeInfoParam>();
	case EPCGDataType::Settings:
		return Construct<FPCGDataTypeInfoSettings>();
	case EPCGDataType::Other:
		return Construct<FPCGDataTypeInfoOther>();
	case EPCGDataType::None: // fall-through
	default:
		return FPCGDataTypeBaseId{};
	}
}

EPCGDataType FPCGDataTypeBaseId::AsLegacyType() const
{
#define PCG_DATA_TYPE_TEST(TestStruct) if (Struct == TestStruct::StaticStruct()) { return TestStruct::GetStaticAssociatedLegacyType(); }
		
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfo)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoSpatial)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoConcrete)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoPoint)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoComposite)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoParam)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoSpline)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoLandscapeSpline)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoPolyline)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoPolygon2D)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoLandscape)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoTexture)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoRenderTarget)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoVirtualTexture)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoBaseTexture)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoSurface)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoVolume)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoPrimitive)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoDynamicMesh)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoStaticMeshResource)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoConcrete)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoComposite)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoSpatial)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoProxyForGPU)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoParam)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoSettings)
	PCG_DATA_TYPE_TEST(FPCGDataTypeInfoOther)
		
#undef PCG_DATA_TYPE_TEST

	return EPCGDataType::None;
}
