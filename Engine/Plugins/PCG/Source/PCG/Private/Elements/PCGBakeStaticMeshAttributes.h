// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGContext.h"
#include "PCGSettings.h"
#include "Async/PCGAsyncLoadingContext.h"

#include "Engine/TextureRenderTarget2D.h"

#include "PCGBakeStaticMeshAttributes.generated.h"

class UPCGRenderTargetData;
class UStaticMesh;
class UTextureRenderTarget2D;

/** Mesh attribute to bake into the output texture. Mirrors PCGUnwrapMesh::EMeshAttribute. */
UENUM(BlueprintType)
enum class EPCGMeshAttribute : uint8
{
	/** RGB = local-space vertex position interpolated to the texel; alpha = 1 marks "covered". */
	LocalPosition = 0,

	/** Coverage mask. Writes 1 on every channel so the mask is readable from any RT format (R8, R16F, RGBA, ...). */
	Mask = 1,
};

/**
 * Renders a static mesh into a texture by UV unwrap. Each output texel receives the selected mesh attribute at the surface point its UV addresses,
 * producing a Render Target data downstream PCG nodes can sample. Nanite-only meshes use their LOD0 coarse fallback.
 */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGBakeStaticMeshAttributesSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("BakeStaticMeshAttributes")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Generic; }
#endif
	virtual FString GetAdditionalTitleInformation() const override;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override { return TArray<FPCGPinProperties>(); }
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface

public:
	/** Static mesh to bake. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	TSoftObjectPtr<UStaticMesh> StaticMesh;

	/** Output render target resolution in texels. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable, ClampMin = "1", ClampMax = "8192"))
	FIntPoint Resolution = FIntPoint(256, 256);

	/** Output render target pixel format. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	TEnumAsByte<ETextureRenderTargetFormat> Format = RTF_RGBA16f;

	/** Which per-texel attribute the pixel shader writes. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	EPCGMeshAttribute Attribute = EPCGMeshAttribute::LocalPosition;

	/** Number of texels of edge padding applied to UV islands after the bake. Does not apply to the Mask attribute. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable, ClampMin = "0", ClampMax = "16", EditCondition = "Attribute != EPCGMeshAttribute::Mask", EditConditionHides))
	int32 Padding = 1;

	/** Mesh UV channel to rasterize into the output texture. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, DisplayName = "UV Channel Index", meta = (PCG_Overridable, ClampMin = "0", ClampMax = "7"))
	int32 UVChannelIndex = 0;

	/** By default, mesh loading is asynchronous, can force it synchronous if needed. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Debug")
	bool bSynchronousLoad = false;
};

struct FPCGBakeStaticMeshAttributesContext : public FPCGContext, public IPCGAsyncLoadingContext
{
protected:
	virtual void AddExtraStructReferencedObjects(FReferenceCollector& Collector) override;

public:
	bool bEnqueuedRenderCommand = false;

	/** Loaded mesh held alive for the duration of the render command. */
	TObjectPtr<UStaticMesh> LoadedMesh;

	/** Render target the pass writes into. */
	TObjectPtr<UTextureRenderTarget2D> RenderTarget;

	/** PCG-typed view of the render target produced as the node's output. */
	TObjectPtr<UPCGRenderTargetData> OutputRenderTargetData;
};

class FPCGBakeStaticMeshAttributesElement : public IPCGElementWithCustomContext<FPCGBakeStaticMeshAttributesContext>
{
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }

protected:
	virtual bool PrepareDataInternal(FPCGContext* Context) const override;
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
