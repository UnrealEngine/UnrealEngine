// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "OptimusComputeDataInterface.h"
#include "ComputeFramework/ComputeDataProvider.h"
#include "RenderGraphFwd.h"
#include "DeformerGraphDataInterfaceSkeletonWithQuats.generated.h"

class FSkeletalMeshObject;
class FSkeletonWithQuatsDataInterfaceParameters;
class USkinnedMeshComponent;

/** Compute Framework Data Interface for skeletal data. */
UCLASS(Category = ComputeFramework)
class MLDEFORMERFRAMEWORK_API UDeformerGraphSkeletonWithWeightedQuatsDataInterface
	: public UOptimusComputeDataInterface
{
	GENERATED_BODY()

public:
	//~ Begin UOptimusComputeDataInterface Interface
	FString GetDisplayName() const override;
	TArray<FOptimusCDIPinDefinition> GetPinDefinitions() const override;
	TSubclassOf<UActorComponent> GetRequiredComponentClass() const override;
	//~ End UOptimusComputeDataInterface Interface
	
	//~ Begin UComputeDataInterface Interface
	TCHAR const* GetClassName() const override { return TEXT("MLDeformer_SkeletonWithQuats"); }
	void GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	void GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const override;
	void GetPermutations(FComputeKernelPermutationVector& OutPermutationVector) const override;
	TCHAR const* GetShaderVirtualPath() const override;
	void GetShaderHash(FString& InOutKey) const override;
	void GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const override;
	UComputeDataProvider* CreateDataProvider(TObjectPtr<UObject> InBinding, uint64 InInputMask, uint64 InOutputMask) const override;
	//~ End UComputeDataInterface Interface

private:
	static TCHAR const* TemplateFilePath;
};

/** Compute Framework Data Provider for reading skeletal mesh. */
UCLASS(BlueprintType, EditInlineNew, Category = ComputeFramework)
class MLDEFORMERFRAMEWORK_API UDeformerGraphSkeletonWithWeightedQuatsDataProvider
	: public UComputeDataProvider
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Binding)
	TObjectPtr<USkinnedMeshComponent> SkinnedMesh = nullptr;

	//~ Begin UComputeDataProvider Interface
	FComputeDataProviderRenderProxy* GetRenderProxy() override;
	//~ End UComputeDataProvider Interface
};

namespace UE::MLDeformer
{
	class MLDEFORMERFRAMEWORK_API FDeformerGraphSkeletonWithWeightedQuatsDataProviderProxy
		: public FComputeDataProviderRenderProxy
	{
	public:
		FDeformerGraphSkeletonWithWeightedQuatsDataProviderProxy(USkinnedMeshComponent* SkinnedMeshComponent);

		//~ Begin FComputeDataProviderRenderProxy Interface
		bool IsValid(FValidationData const& InValidationData) const override;
		void GatherPermutations(FPermutationData& InOutPermutationData) const override;
		void GatherDispatchData(FDispatchData const& InDispatchData) override;
		void AllocateResources(FRDGBuilder& GraphBuilder) override;
		//~ End FComputeDataProviderRenderProxy Interface

	private:
		using FParameters = FSkeletonWithQuatsDataInterfaceParameters;
		void CacheRefToLocalQuats(TArray<FQuat4f>& OutRefToLocalQuats) const;

		FSkeletalMeshObject* SkeletalMeshObject = nullptr;
		uint32 BoneRevisionNumber = 0;
		TArray<TArray<FQuat4f> > PerSectionRefToLocalQuats;
		TArray<FRDGBufferSRVRef> PerSectionRefToLocalQuatsSRVs;
	};
}	// namespace UE::MLDeformer
