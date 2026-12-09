// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGAssetExporter.h"
#include "PCGAssetExporterUtils.h"
#include "PCGContext.h"
#include "PCGSettings.h"
#include "Helpers/PCGTextureHelpers.h"

#include "PCGSaveTextureToAsset.generated.h"

class UTexture2D;

/** Save the input texture to a UTexture2D asset. Output format is auto-detected from the input texture (BGRA8, RGBA16F, or RGBA32F). Outputs a soft object path attribute for the saved texture. Editor only. */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGSaveTextureToAssetSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("SaveTextureToAsset")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGSaveTextureToAssetElement", "NodeTitle", "Save Texture to Asset"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGSaveTextureToAssetElement", "NodeTooltip", "Save the input texture to a UTexture2D asset. Output format is auto-detected from the input texture (BGRA8, RGBA16F, or RGBA32F). Note: This node is editor only."); }
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::InputOutput; }
#endif

	// UPCGAssetExporter::Export hard-fails outside the editor.
	virtual bool IsEditorOnlySettings() const override { return true; }
	virtual EPCGNodeCapabilities GetNodeCapabilities() const override { return EPCGNodeCapabilities::WritesAssets | EPCGNodeCapabilities::EditorOnly; }

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
#if WITH_EDITOR
	virtual bool IsGPUFriendly(const FPCGPreConfiguredSettingsInfo* PreconfiguredInfo = nullptr) const override { return true; }
#endif
	//~End UPCGSettings interface

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Data, meta = (ShowOnlyInnerProperties, PCG_Overridable))
	FPCGAssetExporterParameters ExporterParams;
};

struct FPCGSaveTextureToAssetContext : public FPCGAssetExportContext
{
protected:
	virtual void AddExtraStructReferencedObjects(FReferenceCollector& Collector) override;

public:
	/** Readback of the input texture (a batch of one). */
	PCGTextureHelpers::FReadbackBatch Readback;
	TObjectPtr<UTexture2D> ExportedTexture = nullptr;
};

class FPCGSaveTextureToAssetElement : public IPCGElementWithCustomContext<FPCGSaveTextureToAssetContext>
{
public:
	/** Creating asset and initializing texture resource must occur on main thread. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }

protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
	virtual bool SupportsGPUResidentData(FPCGContext* InContext) const override { return true; }

	static bool ExecuteExportInternal(FPCGContext* InContext);
};
