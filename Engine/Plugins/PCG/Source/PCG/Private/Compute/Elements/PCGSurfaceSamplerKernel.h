// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compute/PCGComputeKernel.h"
#include "Compute/PCGPinPropertiesGPU.h"

#include "Math/Box.h"
#include "Math/Matrix.h"

#include "PCGSurfaceSamplerKernel.generated.h"

class UPCGSpatialData;

namespace PCGSurfaceSampler
{
	struct FSurfaceSamplerData;
}

/** Generates one thread per grid cell of the surface sampler grid, projects the cell sample onto the surface, and writes a point per surviving cell. */
UCLASS()
class UPCGSurfaceSamplerKernel : public UPCGComputeKernel
{
	GENERATED_BODY()

public:
	struct FBoundingShape
	{
		/** Resolves volume data and intersections. Returns a shape with invalid bounds for unsupported input. */
		static FBoundingShape Create(const UPCGSpatialData* InSpatialData);

		/** World-space AABB for grid sizing and clipping. */
		FBox WorldClipBounds = FBox(ForceInit);

		/** Box extents in local space for containment testing when bCheckBoxContainment is true. */
		FBox BoxLocalBounds = FBox(ForceInit);

		/** Transforms world positions into BoxLocalBounds space. */
		FMatrix WorldToBox = FMatrix::Identity;

		/** Whether containment requires a local box check in addition to the world AABB check. */
		bool bCheckBoxContainment = false;
	};

	//~Begin UPCGComputeKernel interface
	virtual bool IsKernelDataValid(const UPCGDataBinding* InBinding, FPCGContext* InContext) const override;
	virtual TSharedPtr<const FPCGDataCollectionDesc> ComputeOutputBindingDataDesc(FName InOutputPinLabel, UPCGDataBinding* InBinding) const override;
	virtual int ComputeThreadCount(const UPCGDataBinding* InBinding) const override;
#if WITH_EDITOR
	virtual const TCHAR* GetSourceFilePath() const override { return TEXT("/Plugin/PCG/Private/Elements/PCGSurfaceSampler.usf"); }
	virtual FString GetEntryPoint() const override { return TEXT("PCGSurfaceSamplerCS"); }
	virtual void CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const override;
#endif
	virtual void GetInputPins(TArray<FPCGPinProperties>& OutPins) const override;
	virtual void GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const override;
	//~End UPCGComputeKernel interface

	/** Builds the sampling grid and bounds. Returns false if sampling cannot proceed. OutBoundingShape has invalid bounds when sampling is unbounded. */
	bool BuildSamplerData(const UPCGDataBinding* InBinding, PCGSurfaceSampler::FSurfaceSamplerData& OutSamplerData, FBoundingShape& OutBoundingShape) const;

protected:
#if WITH_EDITOR
	virtual bool PerformStaticValidation() override;
#endif
};
