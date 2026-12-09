// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGContext.h"
#include "PCGElement.h"
#include "PCGSettings.h"
#include "Elements/PCGMeshAttribute.h"
#include "PCGMeshTerrainHelpers.h"

#include "RendererInterface.h"
#include "Containers/Array.h"

#include "PCGBakeMeshTerrainSectionMesh.generated.h"

class UPCGTextureData;
class UStaticMesh;

namespace UE::MeshPartition
{
class UPCGMeshTerrainSectionData;
class UPreviewMeshComponent;

namespace PCGBakeMeshTerrainSectionMesh
{
	/** Shared context for baking operations. */
	struct FBakeContext
	{
		/** Every static mesh of the section. Subsectioned sections split one surface over several meshes that share its local space and channel UV layout. */
		TArray<PCGMeshTerrainHelpers::FPinnedMesh> StaticMeshes;
#if WITH_EDITOR
		TObjectPtr<UPreviewMeshComponent> PreviewComponent;
#endif
		/** Pooled texture produced by the unwrap render command; wrapped as the output texture data on the game thread. */
		TRefCountPtr<IPooledRenderTarget> OutputTextureHandle;
		TObjectPtr<UPCGTextureData> OutputTextureData;
		bool bSourceMeshSelected = false;
		bool bEnqueuedRenderCommand = false;
		bool bPinnedLOD0 = false;
	};

	/** Result of BakeMeshTerrainSection. bComplete matches the element return convention: true = finished (OutputData null on failure), false = deferred, call again. */
	struct FBakeResult
	{
		bool bComplete = false;
		UPCGTextureData* OutputData = nullptr;
	};

	/** Bakes a mesh terrain section into a render target using UV unwrap. */
	FBakeResult BakeMeshTerrainSection(FPCGContext* Context, FBakeContext& BakeContext, const UPCGMeshTerrainSectionData* SectionData, const FPCGBakeMeshAttributesParams& BakeParams);

	/** Cleanup helper for pinned LOD state. */
	void CleanupPinnedLOD(FBakeContext& BakeContext);

	/** Add referenced objects for GC. */
	void AddReferencedObjects(FBakeContext& BakeContext, FReferenceCollector& Collector);
}

/** Renders a mesh terrain section into a texture by UV unwrap. */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGBakeMeshTerrainSectionMeshSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("BakeMeshTerrainSectionMesh")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Generic; }
#endif
	virtual FString GetAdditionalTitleInformation() const override;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (ShowOnlyInnerProperties, PCG_Overridable))
	FPCGBakeMeshAttributesParams BakeParams;
};

struct FPCGBakeMeshTerrainSectionMeshContext : public FPCGContext
{
public:
	virtual ~FPCGBakeMeshTerrainSectionMeshContext();

protected:
	virtual void AddExtraStructReferencedObjects(FReferenceCollector& Collector) override;

public:
	PCGBakeMeshTerrainSectionMesh::FBakeContext BakeContext;
};

class FPCGBakeMeshTerrainSectionMeshElement : public IPCGElementWithCustomContext<FPCGBakeMeshTerrainSectionMeshContext>
{
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }

protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};

} // namespace UE::MeshPartition
