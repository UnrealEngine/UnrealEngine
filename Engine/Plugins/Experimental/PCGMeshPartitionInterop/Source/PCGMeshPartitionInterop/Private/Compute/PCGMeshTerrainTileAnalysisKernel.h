// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compute/PCGComputeKernel.h"
#include "Compute/PCGPinPropertiesGPU.h"

#include "PCGMeshTerrainTileAnalysisKernel.generated.h"

namespace UE::MeshPartition
{
/** Bakes the positions of mesh terrain sections into a positions array and compacts the tiles that overlap the generation bounds into per-section lists on the GPU. */
UCLASS()
class UPCGMeshTerrainTileAnalysisKernel : public UPCGComputeKernel
{
	GENERATED_BODY()

public:
	virtual bool IsKernelDataValid(const UPCGDataBinding* InBinding, FPCGContext* InContext) const override;
	virtual TSharedPtr<const FPCGDataCollectionDesc> ComputeOutputBindingDataDesc(FName InOutputPinLabel, UPCGDataBinding* InBinding) const override;
	virtual int ComputeThreadCount(const UPCGDataBinding* InBinding) const override;
	virtual bool DoesOutputPinRequireZeroInitialization(FName InOutputPinLabel) const override;
	virtual void GetInputPins(TArray<FPCGPinProperties>& OutPins) const override;
	virtual void GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const override;

#if WITH_EDITOR
	virtual const TCHAR* GetSourceFilePath() const override { return TEXT("/PCGMeshPartitionInteropShaders/PCGMeshTerrainTileAnalysis.usf"); }
	virtual FString GetCookedSource(FPCGGPUCompilationContext& InOutContext) const override;
	virtual FString GetEntryPoint() const override { return TEXT("PCGMeshTerrainTileAnalysisCS"); }
	virtual UPCGComputeDataInterface* CreateOutputPinDataInterface(const PCGComputeHelpers::FCreateDataInterfaceParams& InParams) const override;
	virtual bool UploadInputPinDataToGPU(FName InPinLabel) const override;
	// Split graph to read back the tile count, which sizes the sampler output.
	virtual bool SplitGraphAtOutput() const override { return true; }
#endif
};
}
