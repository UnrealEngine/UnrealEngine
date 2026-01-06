// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGContext.h"
#include "PCGSettings.h"

#include "RendererInterface.h"

#include "PCGGenerateLandscapeTextures.generated.h"

class ALandscapeProxy;
class FLandscapeGrassWeightExporter;
class ULandscapeComponent;
class ULandscapeGrassType;
class UPCGTextureData;
class UPCGTexture2DArrayData;
class UTexture;
struct IPooledRenderTarget;

UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGGenerateLandscapeTexturesSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	UPCGGenerateLandscapeTexturesSettings();

	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("GenerateLandscapeTextures")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGGenerateLandscapeTexturesElement", "NodeTitle", "Generate Landscape Textures"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGGenerateLandscapeTexturesElement", "NodeTooltip", "Generates landscape height texture and grass maps on the GPU."); }
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::GPU; }
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
#endif
	virtual FString GetAdditionalTitleInformation() const override;
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfigureInfo) override;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual bool IsInputPinRequiredByExecution(const UPCGPin* InPin) const override { return true; }
	virtual FPCGElementPtr CreateElement() const override;
#if WITH_EDITOR
	virtual EPCGChangeType GetChangeTypeForProperty(const FName& InPropertyName) const override;
#endif
	//~End UPCGSettings interface

public:
	/** Select which grass types to generate. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (EditCondition = "!bOverrideFromInput"))
	TArray<FString> SelectedGrassTypes;

	/** Override grass types from input. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	bool bOverrideFromInput = false;

	/** Input attribute to pull grass type strings from. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (EditCondition = "bOverrideFromInput", PCG_DiscardPropertySelection, PCG_DiscardExtraSelection))
	FPCGAttributePropertyInputSelector GrassTypesAttribute;

	/** If toggled, will only generate grass types which are not selected. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	bool bExcludeSelectedGrassTypes = true;

	/** Skip CPU readback of emitted textures during initialization of the texture datas. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	bool bSkipReadbackToCPU = false;

	/** Generate a landscape height texture. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	bool bGenerateHeightMap = false;

	/** Output a single texture 2D array data rather than a texture 2D data for each slice. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	bool bOutputTextureArray = false;
};

struct FPCGGenerateLandscapeTexturesContext : public FPCGContext
{
public:
	~FPCGGenerateLandscapeTexturesContext();

	FLandscapeGrassWeightExporter* LandscapeGrassWeightExporter = nullptr;

	/** Output height texture data. */
	TObjectPtr<UPCGTextureData> HeightTextureData;

	/** Output grass map texture data, either a texture array data or multiple texture datas, depending on settings. */
	TArray<TObjectPtr<UPCGTextureData>> GrassMapTextureDatas;
	TObjectPtr<UPCGTexture2DArrayData> GrassMapTextureArrayData;
	bool bCreatedOutputGrassTextures = false;

	/** Exported result textures. */
	TRefCountPtr<IPooledRenderTarget> HeightHandle = nullptr;
	TRefCountPtr<IPooledRenderTarget> GrassMapHandle = nullptr;

	/** List of the grass types selected for generation. We have to hold their texture index as well, since
	 * this array could be sparse, but the actual texture array we produce will always have all the grass types.
	 */
	TArray<TTuple<TWeakObjectPtr<ULandscapeGrassType>, /*TextureIndex=*/int32>> SelectedGrassTypes;

	TArray<TObjectPtr<ULandscapeGrassType>> GlobalGrassTypes;
	
	/** Helper for building index map from global height map / grass map indices to the tile & channel in the data from the grass map exporter. */
	struct FGrassIndexMapping
	{
		void Init(int32 InNumComponents, int32 InNumGlobalGrassTypes)
		{
			NumGlobalGrassTypes = InNumGlobalGrassTypes;
			GrassChannelIndexMap.SetNumUninitialized(InNumComponents * InNumGlobalGrassTypes);
			FMemory::Memset(GrassChannelIndexMap.GetData(), -1, GrassChannelIndexMap.Num() * GrassChannelIndexMap.GetTypeSize());

			HeightTileIndexMap.SetNumZeroed(InNumComponents);
		}

		int32 GetNumGlobalGrassTypes() const { return NumGlobalGrassTypes; }

		void SetHeightEntry(int32 InComponentIndex, int32 InFirstExportTileIndex);
		void SetGrassMapEntry(int32 InComponentIndex, int32 InGlobalGrassMapIndex, int32 InFirstExportTileIndex, int32 InComponentGrassTypeIndex);

		FRDGBufferRef CreateHeightIndexMapBuffer(FRDGBuilder& GraphBuilder) const;
		FRDGBufferRef CreateGrassIndexMapBuffer(FRDGBuilder& GraphBuilder) const;

	private:
		// For each component, global tile index containing height data. Height data always packed into first 2 channels of tile so don't need to track channel index.
		TArray<int32> HeightTileIndexMap;

		// For each component, for each possible global grass map index, store the global channel index in the export data.
		// To get export tile index, divide this value by 4.
		TArray<int32> GrassChannelIndexMap;

		int32 NumGlobalGrassTypes = -1;
	};

	FGrassIndexMapping IndexMapping;

	TWeakObjectPtr<ALandscapeProxy> FirstLandscapeProxy = nullptr;
	TArray<TWeakObjectPtr<ULandscapeComponent>> LandscapeComponents;

	/** World-space bounds containing all of the landscape components given to the grass weight exporter. */
	FBox TotalLandscapeComponentBounds = FBox(EForceInit::ForceInit);

	/** Extent (side length) of each landscape component. */
	double LandscapeComponentExtent = 0.0;

	/** True when we have filtered all of the incoming landscape components down to the ones which overlap the given bounds. */
	bool bLandscapeComponentsFiltered = false;

	/** True when the landscape components are ready for rendering. */
	bool bReadyToRender = false;

	/** Textures that we wait to be streamed before generating the grass maps. */
	TArray<TObjectPtr<UTexture>> TexturesToStream;

	/** True when streaming has been requested on landscape textures. */
	bool bTextureStreamingRequested = false;

	/** True when grass map generation has been scheduled on the render thread. */
	bool bGenerationScheduled = false;

	double TexelSizeWorld = 0.0;

	FTransform OutputTextureTransform;

protected:
	virtual void AddExtraStructReferencedObjects(FReferenceCollector& Collector) override;

	// Deprecated section
public:
	UE_DEPRECATED(5.8, "No longer used")
	int32 NumGrassTypes = 0;
	UE_DEPRECATED(5.8, "Renamed to FirstLandscapeProxy")
	TWeakObjectPtr<ALandscapeProxy> LandscapeProxy = nullptr;
};

class FPCGGenerateLandscapeTexturesElement : public IPCGElement
{
public:
	virtual void GetDependenciesCrc(const FPCGGetDependenciesCrcParams& InParams, FPCGCrc& OutCrc) const override;
	/** FLandscapeGrassWeightExporter expects to exist in scope only on the game thread. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const { return true; }

protected:
	virtual FPCGContext* CreateContext() override;
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
