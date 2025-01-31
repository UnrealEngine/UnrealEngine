// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGContext.h"
#include "PCGSettings.h"

#include "RendererInterface.h"

#include "PCGGenerateGrassMaps.generated.h"

class UPCGTextureData;
class ALandscapeProxy;
class FLandscapeGrassWeightExporter;
class ULandscapeComponent;
class ULandscapeGrassType;
struct IPooledRenderTarget;

UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGGenerateGrassMapsSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("GenerateGrassMaps")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGGenerateGrassMapsElement", "NodeTitle", "Generate Grass Maps"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGGenerateGrassMapsElement", "NodeTooltip", "Generates landscape grass maps on the GPU."); }
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::GPU; }
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual bool IsInputPinRequiredByExecution(const UPCGPin* InPin) const override { return true; }
	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface
};

struct FPCGGenerateGrassMapsContext : public FPCGContext
{
public:
	~FPCGGenerateGrassMapsContext();

	FLandscapeGrassWeightExporter* LandscapeGrassWeightExporter = nullptr;

	/** Output texture data objects. */
	TArray<TObjectPtr<UPCGTextureData>> TextureDatas;

	/** Exported result texture array. */
	TRefCountPtr<IPooledRenderTarget> GrassMapHandle = nullptr;

	TArray<TWeakObjectPtr<ULandscapeGrassType>> GrassTypes;

	TWeakObjectPtr<ALandscapeProxy> LandscapeProxy = nullptr;
	TArray<TWeakObjectPtr<ULandscapeComponent>> LandscapeComponents;

	/** World-space bounds containing all of the landscape components given to the grass weight exporter. */
	FBox GrassMapBounds = FBox(EForceInit::ForceInit);

	/** Extent (side length) of each landscape component. */
	double LandscapeComponentExtent = 0.0;

	/** True when we have filtered all of the incoming landscape components down to the ones which overlap the given bounds. */
	bool bLandscapeComponentsFiltered = false;

	/** True when the landscape components are ready for rendering. */
	bool bReadyToRender = false;

	/** True when grass map generation has been scheduled on the render thread. */
	bool bGenerationScheduled = false;

protected:
	virtual void AddExtraStructReferencedObjects(FReferenceCollector& Collector) override;
};

class FPCGGenerateGrassMapsElement : public IPCGElement
{
public:
	virtual void GetDependenciesCrc(const FPCGDataCollection& InInput, const UPCGSettings* InSettings, UPCGComponent* InComponent, FPCGCrc& OutCrc) const override;
	/** FLandscapeGrassWeightExporter expects to exist in scope only on the game thread. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const { return true; }

protected:
	virtual FPCGContext* CreateContext() override;
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
