// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IOptimusDeformerGeometryReadbackProvider.h"
#include "IOptimusOutputBufferWriter.h"
#include "OptimusComputeDataInterface.h"
#include "ComputeFramework/ComputeDataProvider.h"

#if WITH_EDITORONLY_DATA
#include "Containers/Queue.h"
#endif // WITH_EDITORONLY_DATA

#include "OptimusDataInterfaceSkinnedMeshWrite.generated.h"

class FRDGBuffer;
class FRDGBufferUAV;
class FSkeletalMeshObject;
class FSkinedMeshWriteDataInterfaceParameters;
class USkinnedMeshComponent;

/** Compute Framework Data Interface for writing skinned mesh. */
UCLASS(Category = ComputeFramework)
class OPTIMUSCORE_API UOptimusSkinnedMeshWriteDataInterface :
	public UOptimusComputeDataInterface,
	public IOptimusOutputBufferWriter
{
	GENERATED_BODY()

public:
	//~ Begin UOptimusComputeDataInterface Interface
	FString GetDisplayName() const override;
	FName GetCategory() const override;
	TArray<FOptimusCDIPinDefinition> GetPinDefinitions() const override;
	TSubclassOf<UActorComponent> GetRequiredComponentClass() const override;
	//~ End UOptimusComputeDataInterface Interface
	
	//~ Begin UComputeDataInterface Interface
	TCHAR const* GetClassName() const override { return TEXT("SkinnedMeshWrite"); }
	bool CanSupportUnifiedDispatch() const override { return true; }
	void GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	void GetSupportedOutputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	void GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const override;
	TCHAR const* GetShaderVirtualPath() const override;
	void GetShaderHash(FString& InOutKey) const override;
	void GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const override;
	UComputeDataProvider* CreateDataProvider(TObjectPtr<UObject> InBinding, uint64 InInputMask, uint64 InOutputMask) const override;
	bool GetRequiresReadback() const override { return true; }
	//~ End UComputeDataInterface Interface

	//~ Begin IOptimusOutputBufferWriter Interface
	EMeshDeformerOutputBuffer GetOutputBuffer(int32 InBoundOutputFunctionIndex) const override;
	//~ End IOptimusOutputBufferWriter Interface 
private:
	static TCHAR const* TemplateFilePath;
};



/** Compute Framework Data Provider for writing skinned mesh. */
UCLASS(BlueprintType, editinlinenew, Category = ComputeFramework)
class UOptimusSkinnedMeshWriteDataProvider :
	public UComputeDataProvider,
	public IOptimusDeformerGeometryReadbackProvider
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Binding)
	TObjectPtr<USkinnedMeshComponent> SkinnedMesh = nullptr;

	uint64 OutputMask = 0;

	//~ Begin UComputeDataProvider Interface
	FComputeDataProviderRenderProxy* GetRenderProxy() override;
	//~ End UComputeDataProvider Interface
	
	
	//~ Begin IOptimusDeformerGeometryReadbackProvider Interface
	bool RequestReadbackDeformerGeometry(TFunction<void(const FMeshDescription&)> InOnReadbackCompleted_AnyThread) override;
	void Abort_RenderThread() override;
	//~ End IOptimusDeformerGeometryReadbackProvider Interface
	
	
private:
	// Served as persistent storage for the provider proxy, should not be used by the data provider itself
	int32 LastLodIndexCachedByRenderProxy = 0;

#if WITH_EDITORONLY_DATA
	/** Readback requests for the current frame */
	TArray<TFunction<void(const FMeshDescription&)>> OnGeometryReadbackCompletedCallbacks;

	void SetupGeometryReadbackIfNeeded(class FOptimusSkinnedMeshWriteDataProviderProxy* Proxy);
	void ProcessCompletedGeometryReadback_RenderThread();
	
	struct FBufferReadback
	{
		bool bShouldReadback = false;
		TArray<uint8> ReadbackData;
		FComputeDataProviderRenderProxy::FReadbackCallback OnReadbackCompleted_RenderThread;
	};
	
	struct FGeometryReadback
	{
		uint64 FrameNumber = 0;
		TArray<TFunction<void(const FMeshDescription&)>> GeometryReadbackCallbacks;
		
		int32 LodIndex = 0;
		
		FBufferReadback Position;
		FBufferReadback Tangent;
		FBufferReadback Color;
	};
	
	// Served as persistent storage for the proxy, render thread only
	TQueue<TSharedPtr<FGeometryReadback>> GeometryReadbacks_RenderThread;

	FGraphEventRef LastReadbackProcessingTask_RenderThread;
#endif // WITH_EDITORONLY_DATA
};

class FOptimusSkinnedMeshWriteDataProviderProxy : public FComputeDataProviderRenderProxy
{
public:
	//~ Begin FComputeDataProviderRenderProxy Interface
	bool IsValid(FValidationData const& InValidationData) const override;
	void AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData) override;
	void GatherDispatchData(FDispatchData const& InDispatchData) override;
	void GetReadbackData(TArray<FReadbackData>& OutReadbackData) const override;
	//~ End FComputeDataProviderRenderProxy Interface

	FSkeletalMeshObject* SkeletalMeshObject = nullptr;
	uint64 OutputMask = 0;
	int32* LastLodIndexPtr = nullptr;

#if WITH_EDITORONLY_DATA
	TFunction<
		void(
			TArray<FReadbackData>&,
			FSkeletalMeshObject*,
			FRDGBuffer*,
			FRDGBuffer*,
			FRDGBuffer*
		)> RequestGeometryReadback_RenderThread;
#endif // WITH_EDITORONLY_DATA
	
private:
	using FParameters = FSkinedMeshWriteDataInterfaceParameters;

	FRDGBuffer* PositionBuffer = nullptr;
	FRDGBufferUAV* PositionBufferUAV = nullptr;
	FRDGBuffer* TangentBuffer = nullptr;
	FRDGBufferUAV* TangentBufferUAV = nullptr;
	FRDGBuffer* ColorBuffer = nullptr;
	FRDGBufferUAV* ColorBufferUAV = nullptr;
};
