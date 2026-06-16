// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Stateless/NiagaraStatelessEmitterTemplate.h"

#include "NiagaraStatelessEmitterTemplateAsset.generated.h"

class FComputeKernelResource;
class FComputeKernelShader;
struct FComputeKernelCompileResults;

/**
 * An asset-backed stateless emitter template that compiles a custom compute shader from the module list via FComputeKernelResource / DDC.
 */
UCLASS(Category = "Stateless", DisplayName = "Stateless Emitter Template Asset")
class NIAGARALIGHTWEIGHT_API UNiagaraStatelessEmitterTemplateAsset : public UNiagaraStatelessEmitterTemplate
{
	GENERATED_BODY()

public:
	//~Begin UObject Interface
	virtual void PostLoad() override;
	virtual void Serialize(FArchive& Ar) override;
	virtual void BeginDestroy() override;
#if WITH_EDITOR
	virtual void BeginCacheForCookedPlatformData(const ITargetPlatform* TargetPlatform) override;
	virtual bool IsCachedCookedPlatformDataLoaded(const ITargetPlatform* TargetPlatform) override;
	virtual void ClearCachedCookedPlatformData(const ITargetPlatform* TargetPlatform) override;
	virtual void ClearAllCachedCookedPlatformData() override;
#endif
	//~End UObject Interface

	virtual void InitModulesAndAttributes() override;

	virtual bool HasComputeShader() const override;
	virtual FRHIComputeShader* GetComputeShaderRHI() const override;
	virtual void DispatchCompute(
		FRHIComputeCommandList& RHICmdList,
		const FShaderParametersMetadata* ParametersMetadata,
		const void* ParametersData,
		FIntVector GroupCount) const override;

#if WITH_EDITOR
	// Compile messages from the most recent live kernel compile. Null if no resource exists.
	const FComputeKernelCompileResults* GetCompilationResults() const;

	bool IsKernelCompiling() const;
	TShaderRef<FComputeKernelShader> GetKernelShader() const;

	// Fires (game-thread) after the live kernel finishes compilation — success or failure.
	DECLARE_MULTICAST_DELEGATE(FOnKernelCompilationComplete);
	FOnKernelCompilationComplete& OnKernelCompilationComplete() { return OnKernelCompilationCompleteDelegate; }
#endif

private:
#if WITH_EDITOR
	FString GenerateHLSLSource() const;
	void SetupAndCacheResource(FComputeKernelResource& Resource, EShaderPlatform Platform, const ITargetPlatform* TargetPlatform);
	void RebuildLiveKernelResource();
#endif

	UPROPERTY(EditAnywhere, Category = "Shader")
	bool bBuildComputeShader = true;

	TUniquePtr<FComputeKernelResource> KernelResource;

#if WITH_EDITORONLY_DATA
	TMap<const ITargetPlatform*, TArray<TUniquePtr<FComputeKernelResource>>> CookedResources;
#endif

#if WITH_EDITOR
	FOnKernelCompilationComplete OnKernelCompilationCompleteDelegate;
#endif
};
