// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IOptimusComputeKernelDataInterface.h"
#include "OptimusComponentSource.h"
#include "OptimusComputeDataInterface.h"
#include "OptimusConstant.h"
#include "OptimusDataType.h"
#include "OptimusExpressionEvaluator.h"
#include "ComputeFramework/ComputeDataProvider.h"

#include "OptimusDataInterfaceCustomComputeKernel.generated.h"

class UOptimusNode_CustomComputeKernel;
class UOptimusComponentSource;
class UOptimusComponentSourceBinding;
class FCustomComputeKernelDataInterfaceParameters;

UCLASS(Category = ComputeFramework)
class OPTIMUSCORE_API UOptimusCustomComputeKernelDataInterface :
	public UComputeDataInterface,
	public IOptimusComputeKernelDataInterface
{
	GENERATED_BODY()

public:	
	//~ Begin UComputeDataInterface Interface
	TCHAR const* GetClassName() const override { return TEXT("CustomComputeKernelData"); }
	bool IsExecutionInterface() const override { return true; }
	bool CanSupportUnifiedDispatch() const override { return true; }

	void GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	void GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const override;
	const TCHAR* GetShaderVirtualPath() const override;
	void GetShaderHash(FString& InOutKey) const override;
	void GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const override;
	UComputeDataProvider* CreateDataProvider(TObjectPtr<UObject> InBinding, uint64 InInputMask, uint64 InOutputMask) const override;
	//~ End UComputeDataInterface Interface

	//~ Begin IOptimusComputeKernelDataInterface Interface
	void SetExecutionDomain(const FString& InExecutionDomain) override;
	void SetComponentBinding(const UOptimusComponentSourceBinding* InBinding) override;
	const FString& GetExecutionDomain() const override;
	const TCHAR* GetReadNumThreadsFunctionName() const override;
	const TCHAR* GetReadNumThreadsPerInvocationFunctionName() const override;
	const TCHAR* GetReadThreadIndexOffsetFunctionName() const override;
	//~ End IOptimusComputeKernelDataInterface Interface
	
	UPROPERTY()
	TWeakObjectPtr<const UOptimusComponentSourceBinding> ComponentSourceBinding;
	
	UPROPERTY()
	FString NumThreadsExpression;

	UPROPERTY()
	FOptimusConstantIdentifier ExecutionDomainConstantIdentifier_DEPRECATED;
	
protected:	
	static const TCHAR* TemplateFilePath;
	
	static const TCHAR* ReadNumThreadsFunctionName;
	static const TCHAR* ReadNumThreadsPerInvocationFunctionName;
	static const TCHAR* ReadThreadIndexOffsetFunctionName;
};

/** Compute Framework Data Provider for each custom compute kernel. */
UCLASS()
class UOptimusCustomComputeKernelDataProvider :
	public UComputeDataProvider
{
	GENERATED_BODY()

public:
	void InitFromDataInterface(const UOptimusCustomComputeKernelDataInterface* InDataInterface, const UObject* InBinding);
	
	//~ Begin UComputeDataProvider Interface
	FComputeDataProviderRenderProxy* GetRenderProxy() override;
	//~ End UComputeDataProvider Interface

protected:
	TWeakObjectPtr<const UActorComponent> WeakComponent = nullptr;
	TWeakObjectPtr<const UOptimusComponentSource> WeakComponentSource = nullptr;
	TVariant<Optimus::Expression::FExpressionObject, Optimus::Expression::FParseError> ParseResult;
};

class FOptimusCustomComputeKernelDataProviderProxy : public FComputeDataProviderRenderProxy
{
public:
	FOptimusCustomComputeKernelDataProviderProxy(
		TArray<int32>&& InInvocationThreadCounts
		);

	//~ Begin FComputeDataProviderRenderProxy Interface
	bool IsValid(FValidationData const& InValidationData) const override;
	int32 GetDispatchThreadCount(TArray<FIntVector>& InOutThreadCounts) const override;
	void GatherDispatchData(FDispatchData const& InDispatchData) override;
	//~ End FComputeDataProviderRenderProxy Interface
	
private:
	TArray<int32> InvocationThreadCounts;
	int32 TotalThreadCount = 0; 
	using FParameters = FCustomComputeKernelDataInterfaceParameters;
};


