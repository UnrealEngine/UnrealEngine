// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Data/PCGSurfaceData.h"

#include "PCGCommon.h"

#include "RendererInterface.h"
#include "RHI.h"

#include "PCGTexture2DArrayData.generated.h"

class UPCGBasePointData;
class UPCGMetadata;
class UPCGPointArrayData;
class UPCGPointData;
class UTexture;
struct FPCGContext;
struct FPCGPoint;
struct IPooledRenderTarget;

USTRUCT()
struct FPCGDataTypeInfoTexture2DArray : public FPCGDataTypeInfoSurface
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO()
};

struct FPCGTexture2DArrayDataInitParams
{
	FTransform Transform = FTransform::Identity;
	EPCGTextureFilter Filter = EPCGTextureFilter::Bilinear;
};

UCLASS(MinimalAPI)
class UPCGTexture2DArrayData : public UPCGSurfaceData
{
	GENERATED_BODY()

public:
	// ~Begin UPCGData interface
	PCG_ASSIGN_TYPE_INFO(FPCGDataTypeInfoTexture2DArray);
	virtual bool IsCacheable() const { return Super::IsCacheable() && ResourceType != EPCGTextureResourceType::ExportedTexture; }
	virtual void ReleaseTransientResources(const TCHAR* InReason = nullptr) override { ExportedTextureHandle = nullptr; }
	// ~End UPCGData interface

	//~Begin UPCGSpatialData interface
	virtual FBox GetBounds() const override { return Bounds; }
	virtual FBox GetStrictBounds() const override { return Bounds; }
	virtual bool SamplePoint(const FTransform& InTransform, const FBox& InBounds, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const override { return false; }

protected:
	virtual UPCGSpatialData* CopyInternal(FPCGContext* Context) const override;
	//~End UPCGSpatialData interface

public:
	//~Begin UPCGSpatialDataWithPointCache interface
	PCG_API virtual const UPCGPointData* CreatePointData(FPCGContext* InContext) const override;
	PCG_API virtual const UPCGPointArrayData* CreatePointArrayData(FPCGContext* InContext, const FBox& InBounds) const override;
	//~End UPCGSpatialDataWithPointCache interface

	PCG_API bool Initialize(UTexture* InTexture, const FPCGTexture2DArrayDataInitParams& InTransform);
	PCG_API bool Initialize(TRefCountPtr<IPooledRenderTarget> InExportedTextureHandle, const FPCGTexture2DArrayDataInitParams& InTransform);
	UTexture* GetTexture() const { return Texture.Get(); }
	PCG_API FTextureRHIRef GetRHI() const;
	EPCGTextureResourceType GetResourceType() const { return ResourceType; }
	TRefCountPtr<IPooledRenderTarget> GetRefCountedTexture() const { return ExportedTextureHandle; }
	FIntPoint GetResolution() const { return Resolution; }
	uint16 GetArraySize() const { return ArraySize; }
	EPixelFormat GetFormat() const { return Format; }
	EPCGTextureFilter GetFilter() const { return Filter; }

protected:
	PCG_API bool InitializeInternal(const FPCGTexture2DArrayDataInitParams& InParams);
	PCG_API const UPCGBasePointData* CreateBasePointData(FPCGContext* InContext, TSubclassOf<UPCGBasePointData> InPointDataClass) const;
	PCG_API void CopyTexture2DArrayData(UPCGTexture2DArrayData* NewTextureData) const;

protected:
	UPROPERTY()
	TWeakObjectPtr<UTexture> Texture = nullptr;

	/** If initialized from an exported texture this holds a reference to the resource. */
	TRefCountPtr<IPooledRenderTarget> ExportedTextureHandle = nullptr;

	/** The type of underlying resource that this texture data represents. */
	UPROPERTY()
	EPCGTextureResourceType ResourceType = EPCGTextureResourceType::TextureObject;

	UPROPERTY()
	FIntPoint Resolution = FIntPoint::ZeroValue;

	UPROPERTY()
	uint16 ArraySize = 0;

	/** Format of the underlying texture resource. */
	UPROPERTY()
	TEnumAsByte<EPixelFormat> Format = EPixelFormat::PF_Unknown;

	/** Method used to determine the value for a sample based on the value of nearby texels. */
	UPROPERTY()
	EPCGTextureFilter Filter = EPCGTextureFilter::Bilinear;

	UPROPERTY()
	FBox Bounds = FBox(EForceInit::ForceInit);
};
