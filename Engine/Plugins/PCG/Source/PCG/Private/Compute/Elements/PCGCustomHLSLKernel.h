// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/PCGComputeKernel.h"

#include "Compute/PCGPinPropertiesGPU.h"

#include "PCGCustomHLSLKernel.generated.h"

class UPCGCustomHLSLSettings;

USTRUCT()
struct FPCGParsedAttributeFunction
{
	GENERATED_BODY()

public:
	FPCGParsedAttributeFunction() = default;
	FPCGParsedAttributeFunction(const FString& InPinLabel, const FString& InFunctionName, int64 InAttributeType, const FString& InAttributeName, int32 InMatchBeginning)
		: PinLabel(InPinLabel)
		, FunctionName(InFunctionName)
		, AttributeType(InAttributeType)
		, AttributeName(InAttributeName)
		, MatchBeginning(InMatchBeginning)
	{}

	UPROPERTY()
	FString PinLabel;

	UPROPERTY()
	FString FunctionName;

	UPROPERTY()
	int64 AttributeType = INDEX_NONE;

	UPROPERTY()
	FString AttributeName;

	UPROPERTY()
	int32 MatchBeginning = INDEX_NONE;
};

USTRUCT()
struct FPCGParsedCopyElementFunction
{
	GENERATED_BODY()

public:
	FPCGParsedCopyElementFunction() = default;
	FPCGParsedCopyElementFunction(const FString& InSourcePin, const FString& InTargetPin)
		: SourcePin(InSourcePin)
		, TargetPin(InTargetPin)
	{}

	UPROPERTY()
	FString SourcePin;

	UPROPERTY()
	FString TargetPin;
};

UCLASS()
class UPCGCustomHLSLKernel : public UPCGComputeKernel
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual void Initialize(const UPCGSettings* InSettings, bool bLogDescriptions) override;
#endif

	virtual const UPCGSettings* GetSettings() const override;
	virtual bool IsKernelValid(FPCGContext* InContext) const override;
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
	virtual bool PerformStaticValidation() override;
	bool ValidateShaderSource(TArray<FPCGKernelLogEntry>& OutLogEntries) const;
	bool AreAllOutputPinsWritten(TArray<FPCGKernelLogEntry>& OutLogEntries) const;

	/** Apply any code gen/transformations/expansions to the shader source. */
	virtual void ProcessShaderSource(const UPCGComputeGraph* InComputeGraph, FString& OutShaderSource, FString& OutShaderFunctions) const;
#endif

	/** Will the ThreadCountMultiplier value be applied when calculating the dispatch thread count. */
	bool IsThreadCountMultiplierInUse() const;
	bool AreAttributesValid(FPCGContext* InContext, FText* OutErrorText) const;

	const FPCGPinProperties* GetFirstPointInputPin() const;
	const FPCGPinPropertiesGPU* GetFirstPointOutputPin() const;

	int GetElementCountForInputPin(const FPCGPinProperties& InInputPinProps, const UPCGDataBinding* InBinding) const;

public:
#if WITH_EDITORONLY_DATA
	/** The name of the main function in the shader. Generated from the node title. */
	UPROPERTY()
	FString EntryPoint;
#endif

protected:
	/** Attribute functions parsed and cached from HLSL shader source. */
	UPROPERTY()
	TArray<FPCGParsedAttributeFunction> SourceParsedAttributeFunctions;

	/** Attribute functions parsed and cached from HLSL shader functions source. */
	UPROPERTY()
	TArray<FPCGParsedAttributeFunction> FunctionsParsedAttributeFunctions;

	/** CopyElementFrom functions parsed and cached from HLSL shader source. */
	UPROPERTY()
	TArray<FPCGParsedCopyElementFunction> SourceParsedCopyElementFunctions;

	/** CopyElementFrom functions parsed and cached from HLSL shader functions source. */
	UPROPERTY()
	TArray<FPCGParsedCopyElementFunction> FunctionsParsedCopyElementFunctions;
};
