// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraDataInterface.h"

#include "NiagaraDataInterfaceCascadeEmitterParticles.generated.h"

/**
 * Reads the live particles of a CPU emitter in the same system instance, from either sim target. The particles are copied
 * after the CPU simulation, so GPU scripts see this frame's source, as Cascade's GPU emitters read CPU emitters from their
 * CPU-side spawn; CPU scripts see the previous frame's. Used for Cascade's Location Emitter when the source and the reading
 * emitter are on different sim targets, which the Particle Attribute Reader can't bridge.
 */
UCLASS(MinimalAPI, EditInlineNew, Category = "Cascade", CollapseCategories, meta = (DisplayName = "Cascade Emitter Particles"))
class UNiagaraDataInterfaceCascadeEmitterParticles : public UNiagaraDataInterface
{
	GENERATED_UCLASS_BODY()

	BEGIN_SHADER_PARAMETER_STRUCT(FShaderParameters, )
		SHADER_PARAMETER(uint32, NumParticles)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float4>, ParticleData)
	END_SHADER_PARAMETER_STRUCT()

public:
	/** The CPU emitter whose particles are read, by its unique Niagara emitter name. */
	UPROPERTY(EditAnywhere, Category = "Cascade Emitter Particles")
	FName SourceEmitter;

	virtual void PostInitProperties() override;

	virtual bool CanExecuteOnTarget(ENiagaraSimTarget Target) const override { return true; }
	virtual bool Equals(const UNiagaraDataInterface* Other) const override;

	virtual bool InitPerInstanceData(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance) override;
	virtual void DestroyPerInstanceData(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance) override;
	virtual int32 PerInstanceDataSize() const override;
	virtual bool HasPostSimulateTick() const override { return true; }
	virtual bool PerInstanceTickPostSimulate(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance, float DeltaSeconds) override;
	virtual void ProvidePerInstanceDataForRenderThread(void* DataForRenderThread, void* PerInstanceData, const FNiagaraSystemInstanceID& SystemInstance) override;

	virtual void GetEmitterDependencies(UNiagaraSystem* Asset, TArray<FVersionedNiagaraEmitter>& Dependencies) const override;
	virtual void GetEmitterReferencesByName(TArray<FString>& EmitterReferences) const override;
	virtual bool HasInternalAttributeReads(const UNiagaraEmitter* OwnerEmitter, const UNiagaraEmitter* Provider) const override;

	virtual void GetVMExternalFunction(const FVMExternalFunctionBindingInfo& BindingInfo, void* InstanceData, FVMExternalFunction& OutFunc) override;

#if WITH_EDITORONLY_DATA
	virtual bool AppendCompileHash(FNiagaraCompileHashVisitor* InVisitor) const override;
	virtual void GetParameterDefinitionHLSL(const FNiagaraDataInterfaceGPUParamInfo& ParamInfo, FString& OutHLSL) override;
	virtual bool GetFunctionHLSL(const FNiagaraDataInterfaceGPUParamInfo& ParamInfo, const FNiagaraDataInterfaceGeneratedFunction& FunctionInfo, int FunctionInstanceIndex, FString& OutHLSL) override;
#endif

	virtual void BuildShaderParameters(FNiagaraShaderParametersBuilder& ShaderParametersBuilder) const override;
	virtual void SetShaderParameters(const FNiagaraDataInterfaceSetShaderParametersContext& Context) const override;

protected:
#if WITH_EDITORONLY_DATA
	virtual void GetFunctionsInternal(TArray<FNiagaraFunctionSignature>& OutFunctions) const override;
#endif
	virtual bool CopyToInternal(UNiagaraDataInterface* Destination) const override;

private:
	void VMGetNumParticles(FVectorVMExternalFunctionContext& Context);
	void VMGetLiveParticle(FVectorVMExternalFunctionContext& Context);
	void VMGetParticle(FVectorVMExternalFunctionContext& Context);
};
