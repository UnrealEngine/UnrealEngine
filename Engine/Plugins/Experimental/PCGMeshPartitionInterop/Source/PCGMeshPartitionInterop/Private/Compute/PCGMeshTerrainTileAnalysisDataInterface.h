// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compute/DataInterfaces/PCGComputeDataInterface.h"
#include "PCGMeshTerrainHelpers.h"
#include "Compute/PCGMeshTerrainSamplerCommon.h"

#include "Containers/Array.h"
#include "RenderGraphResources.h"
#include "Templates/RefCounting.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "PCGMeshTerrainTileAnalysisDataInterface.generated.h"

class AActor;
class UPCGSettings;
class UStaticMesh;
struct FPCGContext;
struct FPCGDataCollectionDesc;
struct FStaticMeshLODResources;
struct IPooledRenderTarget;

namespace PCGUnwrapMesh
{
	struct FUnwrapMeshBuffers;
}

namespace UE::MeshPartition
{
class FPCGMeshTerrainTileAnalysisDataInterfaceParameters;
class UPreviewMeshComponent;

namespace PCGMeshTerrainTileAnalysis
{
	/** Meshes to unwrap for one section. */
	struct FSectionSource
	{
		/** Every static mesh of the section. */
		TArray<PCGMeshTerrainHelpers::FPinnedMesh> StaticMeshes;

		/** LOD0 of each entry in StaticMeshes. */
		TArray<TRefCountPtr<const FStaticMeshLODResources>> LODResources;

#if WITH_EDITOR
		/** Preview sections without a static mesh are unwrapped from their preview component's buffers. */
		TObjectPtr<UPreviewMeshComponent> PreviewComponent;

		/** Filled on the render thread from the preview scene proxy. Holds the proxy's buffers by reference count, since the proxy can be destroyed before the compute graph draws the unwrap. */
		TSharedPtr<PCGUnwrapMesh::FUnwrapMeshBuffers, ESPMode::ThreadSafe> PreviewMeshBuffers;
#endif

		/** Set once the static meshes or preview component to unwrap have been resolved, so later polls only wait for them to be ready. */
		bool bSourceMeshSelected = false;

		/** Set while the LODs of StaticMeshes are forced resident so LOD0 stays loaded for the unwrap. The previous flag values are restored on release. */
		bool bPinnedLOD0 = false;

		/** Set once preparation has finished, whether or not a source was found. */
		bool bComplete = false;
	};
}

/** Output data interface of the tile analysis Positions pin. It unwraps each section's meshes directly into the section's slice of the exported positions array, which the analysis kernel only reads. */
UCLASS()
class UPCGMeshTerrainTileAnalysisDataInterface : public UPCGExportableDataInterface
{
	GENERATED_BODY()

public:
	virtual const TCHAR* GetClassName() const override;
	virtual void GetSupportedOutputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	virtual void GetShaderParameters(const TCHAR* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const override;
	virtual void GetHLSL(FString& OutHLSL, const FString& InDataInterfaceName) const override;
	virtual UComputeDataProvider* CreateDataProvider() const override;
};

/** Resolves the sampler layout and the meshes of each section to unwrap on the game thread. The unwraps themselves are drawn into the compute graph's render graph by the proxy. */
UCLASS()
class UPCGMeshTerrainTileAnalysisDataProvider : public UPCGExportableDataProvider
{
	GENERATED_BODY()

public:
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	virtual bool PerformPreExecuteReadbacks_GameThread(UPCGDataBinding* InBinding) override;
	virtual FComputeDataProviderRenderProxy* GetRenderProxy() override;
	virtual void Reset() override;
	virtual void ReleaseTransientResources(const TCHAR* InReason = nullptr) override;
	virtual void BeginDestroy() override;

private:
	friend class FPCGMeshTerrainTileAnalysisDataProviderProxy;

	/** Advances the preparation of one section's mesh sources. Returns false while it should be polled again. */
	static bool PrepareSectionSource(const FPCGContext* InContext, const UPCGSettings* InSettings, AActor* InActor, PCGMeshTerrainTileAnalysis::FSectionSource& InOutSource);

	PCGMeshTerrainSampler::FSamplerLayout Layout;

	/** One per section of the layout. */
	TArray<PCGMeshTerrainTileAnalysis::FSectionSource> Sources;

	// Preparation is polled until it completes.
	bool bHasLayout = false;

	/** Set once every section has finished preparation. */
	bool bComplete = false;
};

class FPCGMeshTerrainTileAnalysisDataProviderProxy : public FComputeDataProviderRenderProxy
{
public:
	explicit FPCGMeshTerrainTileAnalysisDataProviderProxy(UPCGMeshTerrainTileAnalysisDataProvider& Provider);

	virtual bool IsValid(const FValidationData& InValidationData) const override;
	virtual void AllocateResources(FRDGBuilder& GraphBuilder, const FAllocationData& InAllocationData) override;
	virtual void GatherDispatchData(const FDispatchData& InDispatchData) override;

private:
	using FParameters = FPCGMeshTerrainTileAnalysisDataInterfaceParameters;

	/** Hands the positions array back to the game thread as the Positions pin data. */
	void ExportPositions(TRefCountPtr<IPooledRenderTarget> ExportedPositions) const;

	PCGMeshTerrainSampler::FSamplerLayout Layout;
	/** One list per section of the layout, empty when the section has no static mesh source. */
	TArray<TArray<TRefCountPtr<const FStaticMeshLODResources>>> LODResources;
#if WITH_EDITOR
	/** One per section of the layout, null when the section has no preview source. */
	TArray<TSharedPtr<const PCGUnwrapMesh::FUnwrapMeshBuffers, ESPMode::ThreadSafe>> PreviewMeshBuffers;
#endif
	FRDGTextureRef PositionsRDG = nullptr;
	FRDGBufferSRVRef SectionsSRV = nullptr;

	EPCGExportMode ExportMode = EPCGExportMode::NoExport;
	TSharedPtr<const FPCGDataCollectionDesc> PinDesc;
	FName OutputPinLabel;
	FName OutputPinLabelAlias;
	/** Generation count of the data provider when the proxy was created. Exports from a stale execution are dropped. */
	uint64 OriginatingGenerationCount = 0;
	/** Do not access from the render thread. */
	TWeakObjectPtr<UPCGMeshTerrainTileAnalysisDataProvider> DataProviderWeakPtr_GT;
};
}
