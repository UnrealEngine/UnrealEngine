// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/PCGComputeKernel.h"

#include "Compute/PCGPinPropertiesGPU.h"

#include "PCGCustomHLSLKernel.generated.h"

class UPCGCustomHLSLSettings;

UCLASS()
class UPCGCustomHLSLKernel : public UPCGComputeKernel
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	/** Initialize kernel. Editor only as shader compilation only available in editor. */
	void Initialize(const UPCGCustomHLSLSettings* InSettings, bool bLogDescriptions);
#endif

	virtual const UPCGSettings* GetSettings() const override;
	virtual bool IsKernelValid(FPCGContext* InContext = nullptr, bool bQuiet = true) const override;
	virtual bool ComputeOutputBindingDataDesc(const UPCGComputeGraph* InGraph, FName InOutputPinLabel, const UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const override;
#if WITH_EDITOR
	virtual FString GetCookedSource(const UPCGComputeGraph* InComputeGraph) const override;
	virtual FString GetEntryPoint() const override { return EntryPoint; }
#endif
	virtual int ComputeThreadCount(const UPCGDataBinding* Binding) const override;
	virtual void GetDataLabels(FName InPinLabel, TArray<FString>& OutDataLabels) const override;
	virtual void GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const override;
	virtual uint32 GetThreadCountMultiplier() const override;
	virtual uint32 GetElementCountMultiplier(FName InOutputPinLabel) const override;
	virtual void GetInputPins(TArray<FPCGPinProperties>& OutPins) const override;
	virtual void GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const override;

protected:
#if WITH_EDITOR
	void InitEntryPoint();
#endif

	/** Will the ThreadCountMultiplier value be applied when calculating the dispatch thread count. */
	bool IsThreadCountMultiplierInUse() const;

	bool AreAttributesValid(FPCGContext* InContext, FText* OutErrorText) const;

	bool AreAllOutputPinsWritten(FText* OutErrorText) const;

	/** Apply any code gen or transformations or expansions to the shader source. */
	virtual bool ProcessShaderSource(FString* InOutSource, FText* OutErrorText = nullptr) const;

	const FPCGPinProperties* GetFirstPointInputPin() const;
	const FPCGPinPropertiesGPU* GetFirstPointOutputPin() const;

	int GetElementCountForInputPin(const FPCGPinProperties& InInputPinProps, const UPCGDataBinding* InBinding) const;

public:
	UPROPERTY()
	TObjectPtr<const UPCGCustomHLSLSettings> Settings;

#if WITH_EDITORONLY_DATA
	/** The name of the main function in the shader. Generated from the node title. */
	UPROPERTY()
	FString EntryPoint;
#endif
};
