// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compute/DataInterfaces/PCGComputeDataInterface.h"
#include "Math/Matrix.h"

#include "PCGSurfaceSamplerDataInterface.generated.h"

class FPCGSurfaceSamplerDataInterfaceParameters;

namespace PCGSurfaceSamplerDataInterface
{
	/** Grid values resolved on the game thread and handed to the render proxy. */
	struct FShaderData
	{
		FMatrix44f WorldToLocal = FMatrix44f::Identity;
		FVector3f LocalBoundsMin = FVector3f::ZeroVector;
		FVector3f LocalBoundsMax = FVector3f::ZeroVector;
		FVector4f PreProjectionRotation = FVector4f(0.0f, 0.0f, 0.0f, 1.0f);
		FVector3f PreProjectionOrigin = FVector3f::ZeroVector;
		FVector3f PointExtents = FVector3f::ZeroVector;
		FVector3f BoundsMin = FVector3f::ZeroVector;
		FVector3f BoundsMax = FVector3f::ZeroVector;
		FVector2f GridOrigin = FVector2f::ZeroVector;
		FVector2f CellSize = FVector2f::ZeroVector;
		FVector2f InnerCellOffset = FVector2f::ZeroVector;
		FVector2f InnerCellSize = FVector2f::ZeroVector;
		FIntPoint CellMin = FIntPoint::ZeroValue;
		uint32 CellCountX = 0;
		float PreProjectionDisplacement = 0.0f;
		float Ratio = 0.0f;
		uint32 BoxCheckEnabled = 0;
		uint32 KeepZeroDensityPoints = 0;
		uint32 BoundsCheckEnabled = 0;
		uint32 NeedsLocalTransformation = 0;
	};
}

/** Data Interface to marshal the resolved SurfaceSampler grid to the GPU. */
UCLASS(ClassGroup = (Procedural))
class UPCGSurfaceSamplerDataInterface : public UPCGComputeDataInterface
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataInterface Interface
	TCHAR const* GetClassName() const override { return TEXT("PCGSurfaceSampler"); }
	void GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	void GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const override;
	void GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const override;
	UComputeDataProvider* CreateDataProvider() const override;
	//~ End UComputeDataInterface Interface
};

UCLASS()
class UPCGSurfaceSamplerDataProvider : public UPCGComputeDataProvider
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataProvider Interface
	virtual FComputeDataProviderRenderProxy* GetRenderProxy() override;
	virtual void Reset() override;
	//~ End UComputeDataProvider Interface

	//~ Begin UPCGComputeDataProvider Interface
	virtual bool PrepareForExecute_GameThread(UPCGDataBinding* InBinding) override;
	//~ End UPCGComputeDataProvider Interface

private:
	PCGSurfaceSamplerDataInterface::FShaderData Data;
};

class FPCGSurfaceSamplerDataProviderProxy : public FComputeDataProviderRenderProxy
{
public:
	explicit FPCGSurfaceSamplerDataProviderProxy(PCGSurfaceSamplerDataInterface::FShaderData InData)
		: Data(MoveTemp(InData))
	{}

	//~ Begin FComputeDataProviderRenderProxy Interface
	bool IsValid(FValidationData const& InValidationData) const override;
	void GatherDispatchData(FDispatchData const& InDispatchData) override;
	//~ End FComputeDataProviderRenderProxy Interface

protected:
	using FParameters = FPCGSurfaceSamplerDataInterfaceParameters;

	PCGSurfaceSamplerDataInterface::FShaderData Data;
};
