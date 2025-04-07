// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/DataInterfaces/PCGComputeDataInterface.h"
#include "ComputeFramework/ComputeDataProvider.h"

#include "RenderResource.h"
#include "VT/RuntimeVirtualTextureEnum.h"

#include "PCGLandscapeDataInterface.generated.h"

class ALandscape;
class FPCGLandscapeDataInterfaceParameters;
class FPCGLandscapeTextureResource;
class URuntimeVirtualTexture;

enum class EPCGVirtualTextureBaseColorUnpackType : int32
{
	/** No unpacking is required. */
	None = 0,
	/** Base color is manually packed as SRGB. */
	SRGBUnpack,
	/** Base color is manually packed as YCoCg. */
	YCoCgUnpack,
};

/** Manages the textures created from landscape height data. */
class FPCGLandscapeResource
{
public:
	struct FResourceKey
	{
		TWeakObjectPtr<const ALandscape> Source = nullptr;
		TArray<FIntPoint> CapturedRegions;
		FIntPoint MinCaptureRegion = FIntPoint(ForceInitToZero);
		FIntPoint MaxCaptureRegion = FIntPoint(ForceInitToZero);
	};

	FPCGLandscapeResource() = default;
	FPCGLandscapeResource(const FResourceKey& InKey);
	~FPCGLandscapeResource();

	FPCGLandscapeTextureResource* LandscapeTexture = nullptr;
	FVector3f LandscapeLWCTile = FVector3f::ZeroVector;
	FMatrix ActorToWorldTransform = FMatrix::Identity;
	FMatrix WorldToActorTransform = FMatrix::Identity;
	FVector4 UvScaleBias = FVector4(1.0f, 1.0f, 0.0f, 0.0f);
	FIntPoint CellCount = FIntPoint(ForceInitToZero);

private:
	FResourceKey ResourceKey;
};

/** Data Interface allowing sampling of a Landscape. */
UCLASS(ClassGroup = (Procedural))
class UPCGLandscapeDataInterface : public UPCGComputeDataInterface
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataInterface Interface
	TCHAR const* GetClassName() const override { return TEXT("PCGLandscape"); }
	void GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	void GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const override;
	TCHAR const* GetShaderVirtualPath() const override;
	void GetShaderHash(FString& InOutKey) const override;
	void GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const override;
	UComputeDataProvider* CreateDataProvider() const override;
	//~ End UComputeDataInterface Interface

private:
	static TCHAR const* TemplateFilePath;
};

/** Compute Framework Data Provider for reading a landscape. */
UCLASS()
class UPCGLandscapeDataProvider : public UComputeDataProvider
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataProvider Interface
	virtual void Initialize(const UComputeDataInterface* InDataInterface, UObject* InBinding, uint64 InInputMask, uint64 InOutputMask) override;
	FComputeDataProviderRenderProxy* GetRenderProxy() override;
	virtual void Reset() override;
	//~ End UComputeDataProvider Interface

private:
	void InitFromLandscape(ALandscape* InLandscape, const FBox& Bounds);
	void InitializeRuntimeVirtualTextures(ALandscape* InLandscape);
	void InitializeFromLandscapeCollision(ALandscape* InLandscape, const FBox& Bounds);

private:
	UPROPERTY()
	TObjectPtr<const URuntimeVirtualTexture> BaseColorVirtualTexture = nullptr;

	UPROPERTY()
	TObjectPtr<const URuntimeVirtualTexture> HeightVirtualTexture = nullptr;

	UPROPERTY()
	TObjectPtr<const URuntimeVirtualTexture> NormalVirtualTexture = nullptr;

	TSharedPtr<FPCGLandscapeResource> Resource;
	bool bCanSampleVirtualTextures = false;
	bool bBaseColorSRGB = false;
	EPCGVirtualTextureBaseColorUnpackType BaseColorVirtualTextureUnpackType = EPCGVirtualTextureBaseColorUnpackType::None;
	ERuntimeVirtualTextureMaterialType NormalVirtualTextureMode = ERuntimeVirtualTextureMaterialType::Count;
	FVector2D LandscapeGridSize = FVector2D(1.0f, 1.0f);
};

class FPCGLandscapeDataProviderProxy : public FComputeDataProviderRenderProxy
{
public:
	FPCGLandscapeDataProviderProxy(TSharedPtr<const FPCGLandscapeResource> InResource,
		const URuntimeVirtualTexture* InBaseColorVirtualTexture,
		const URuntimeVirtualTexture* InHeightVirtualTexture,
		const URuntimeVirtualTexture* InNormalVirtualTexture,
		bool bBaseColorSRGB,
		EPCGVirtualTextureBaseColorUnpackType BaseColorVirtualTextureUnpackType,
		ERuntimeVirtualTextureMaterialType NormalVirtualTextureMode,
		FVector2D InWorldGridSize);

	//~ Begin FComputeDataProviderRenderProxy Interface
	bool IsValid(FValidationData const& InValidationData) const override;
	void GatherDispatchData(FDispatchData const& InDispatchData) override;
	void AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData) override;
	//~ End FComputeDataProviderRenderProxy Interface

protected:
	using FParameters = FPCGLandscapeDataInterfaceParameters;

	enum class ENormalUnpackType : int32
	{
		None = 0,
		BC3BC3,
		BC5BC1,
		B5G6R5
	};

	struct FVirtualTextureLayer
	{
		void Initialize(const URuntimeVirtualTexture* VirtualTexture, uint32 LayerIndex, bool bSRGB);
		void Reset();
		bool IsValid() const;
	
		FShaderResourceViewRHIRef TextureSRV;
		FUintVector4 TextureUniforms = FUintVector4(0, 0, 0, 0);
	};
	
	struct FVirtualTexturePageTable
	{
		void Initialize(const URuntimeVirtualTexture* VirtualTexture, uint32 PageTableIndex, bool bIncludeWorldToUv, bool bIncludeHeightUnpack);
		void Reset();
		bool IsValid() const;
	
		FTextureRHIRef PageTableRef;
		FTextureRHIRef PageTableIndirectionRef;
		bool bIsAdaptive = false;
		FUintVector4 PageTableUniforms[2];
		FVector4 WorldToUvParameters[4];
	};

	/** Sets all shader parameters. */
	void SetShaderParameters(FParameters& OutShaderParameters);

	/** Set shader parameters for each texture. */
	bool SetBaseColorVirtualTextureParameters(FParameters& OutShaderParameters) const;
	bool SetHeightVirtualTextureParameters(FParameters& OutShaderParameters) const;
	bool SetNormalVirtualTextureParameters(FParameters& OutShaderParameters) const;
	bool SetCollisionHeightTextureParameters(FParameters& OutShaderParameters) const;
	
	/** Set default values for shader parameters. Fallback in case the textures were invalid. */
	static void SetBaseColorVirtualTextureParameters_Default(FParameters& OutShaderParameters);
	static void SetHeightVirtualTextureParameters_Default(FParameters& OutShaderParameters);
	static void SetNormalVirtualTextureParameters_Default(FParameters& OutShaderParameters);
	static void SetCollisionHeightTextureParameters_Defaults(FParameters& OutShaderParameters);

protected:
	TSharedPtr<const FPCGLandscapeResource> Resource;

	FVirtualTexturePageTable BaseColorVirtualPage;
	FVirtualTextureLayer BaseColorVirtualLayer;
	EPCGVirtualTextureBaseColorUnpackType BaseColorVirtualTextureUnpackType = EPCGVirtualTextureBaseColorUnpackType::None;
	
	FVirtualTexturePageTable HeightVirtualPage;
	FVirtualTextureLayer HeightVirtualLayer;
	
	FVirtualTexturePageTable NormalVirtualPage;
	FVirtualTextureLayer NormalVirtualLayer0;
	FVirtualTextureLayer NormalVirtualLayer1;
	ENormalUnpackType NormalUnpackMode;

	FVector2D LandscapeGridSize = FVector2D(1.0f, 1.0f);
};
