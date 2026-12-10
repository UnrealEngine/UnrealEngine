// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraDataInterface.h"

#include "NiagaraDataInterfaceCascadeEvents.generated.h"

/** The kind of Cascade event, which a receiver may filter on as Cascade's EventGeneratorType does. Any matches every kind. */
UENUM()
enum class ECascadeEventType : uint8
{
	Any,
	Spawn,
	Death,
	Burst,
};

/**
 * Carries Cascade particle events between emitters of one system instance, including into GPU emitters, which Niagara events cannot.
 * A generator writes events from a CPU particle script; a receiver spawns into the emitter that uses it, one frame later, as Cascade's
 * GPU emitters did, and its spawn script reads the event that spawned each particle.
 */
UCLASS(MinimalAPI, EditInlineNew, Category = "Cascade", CollapseCategories, meta = (DisplayName = "Cascade Events"))
class UNiagaraDataInterfaceCascadeEvents : public UNiagaraDataInterface
{
	GENERATED_UCLASS_BODY()

	BEGIN_SHADER_PARAMETER_STRUCT(FShaderParameters, )
		SHADER_PARAMETER(uint32, NumEvents)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float4>, EventData)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SpawnEnds)
	END_SHADER_PARAMETER_STRUCT()

public:
	/** The spawn group of particles spawned from events; other particles read no event. */
	static constexpr int32 EventSpawnGroup = 0x43455650;

	/** The spawn group of the owning emitter's bursts, which GeneratedBurstEvents counts apart from its other spawning. */
	static constexpr int32 BurstSpawnGroup = 0x43454250;

	/** Events written by WriteEvent: one for each name, to every receiver of the name and type in the system instance. */
	UPROPERTY(EditAnywhere, Category = "Cascade Events")
	TArray<FName> GeneratedEvents;

	/** The kind of the events WriteEvent sends. */
	UPROPERTY(EditAnywhere, Category = "Cascade Events")
	ECascadeEventType GeneratedEventType = ECascadeEventType::Any;

	/** Of GeneratedEvents, only every Nth of a name is sent, counting every event WriteEvent is asked for, as Cascade's Frequency. Unlisted names send every one. */
	UPROPERTY(EditAnywhere, Category = "Cascade Events")
	TMap<FName, int32> EventFrequencies;

	/**
	 * Burst events, sent after each frame the owning emitter spawns, as Cascade's burst events: one for its rate spawning and one for its
	 * bursts (spawn group BurstSpawnGroup), at the system position.
	 */
	UPROPERTY(EditAnywhere, Category = "Cascade Events")
	TArray<FName> GeneratedBurstEvents;

	/** Of GeneratedBurstEvents, only every Nth of a name is sent, counting every spawning pass. Unlisted names send every one. */
	UPROPERTY(EditAnywhere, Category = "Cascade Events")
	TMap<FName, int32> BurstEventFrequencies;

	/** Spawn into the emitter using this interface from ReceivedEvent. */
	UPROPERTY(EditAnywhere, Category = "Cascade Events")
	bool bReceiveEvents = false;

	/** The event a receiver spawns from. Cascade allows None as a name. */
	UPROPERTY(EditAnywhere, Category = "Cascade Events", meta = (EditCondition = "bReceiveEvents"))
	FName ReceivedEvent;

	/** The kind of event a receiver spawns from; Any spawns from every kind of ReceivedEvent. */
	UPROPERTY(EditAnywhere, Category = "Cascade Events", meta = (EditCondition = "bReceiveEvents"))
	ECascadeEventType ReceivedEventType = ECascadeEventType::Any;

	/** Particles spawned per received event, rounded from a uniform value in [SpawnCountMin, SpawnCountMax] as Cascade does. */
	UPROPERTY(EditAnywhere, Category = "Cascade Events", meta = (EditCondition = "bReceiveEvents"))
	float SpawnCountMin = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Cascade Events", meta = (EditCondition = "bReceiveEvents"))
	float SpawnCountMax = 1.0f;

	/** A receiver kills every particle of its emitter when ReceivedEvent arrives, instead of spawning, as Cascade's Kill Particles receiver. */
	UPROPERTY(EditAnywhere, Category = "Cascade Events", meta = (EditCondition = "bReceiveEvents"))
	bool bKillOnEvent = false;

	/** With bKillOnEvent, the emitter also spawns nothing more once the event has arrived, until the system resets. */
	UPROPERTY(EditAnywhere, Category = "Cascade Events", meta = (EditCondition = "bReceiveEvents && bKillOnEvent"))
	bool bStopSpawningOnKill = false;

	/** Events a receiver keeps per frame; later ones are dropped with a warning. */
	UPROPERTY(EditAnywhere, Category = "Cascade Events", meta = (ClampMin = "1"))
	int32 MaxEventsPerFrame = 4096;

	virtual void PostInitProperties() override;

	virtual bool CanExecuteOnTarget(ENiagaraSimTarget Target) const override { return true; }
	virtual bool Equals(const UNiagaraDataInterface* Other) const override;

	virtual bool InitPerInstanceData(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance) override;
	virtual void DestroyPerInstanceData(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance) override;
	virtual int32 PerInstanceDataSize() const override;
	virtual bool HasPreSimulateTick() const override { return true; }
	virtual bool PerInstanceTick(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance, float DeltaSeconds) override;
	virtual bool HasPostSimulateTick() const override { return GeneratedBurstEvents.Num() > 0; }
	virtual bool PerInstanceTickPostSimulate(void* PerInstanceData, FNiagaraSystemInstance* SystemInstance, float DeltaSeconds) override;
	virtual void ProvidePerInstanceDataForRenderThread(void* DataForRenderThread, void* PerInstanceData, const FNiagaraSystemInstanceID& SystemInstance) override;

	virtual void GetVMExternalFunction(const FVMExternalFunctionBindingInfo& BindingInfo, void* InstanceData, FVMExternalFunction& OutFunc) override;

#if WITH_EDITORONLY_DATA
	virtual bool AppendCompileHash(FNiagaraCompileHashVisitor* InVisitor) const override;	virtual void GetParameterDefinitionHLSL(const FNiagaraDataInterfaceGPUParamInfo& ParamInfo, FString& OutHLSL) override;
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
	void VMWriteEvent(FVectorVMExternalFunctionContext& Context);
	void VMGetEventSpawn(FVectorVMExternalFunctionContext& Context);
	void VMGetEventKill(FVectorVMExternalFunctionContext& Context);
};
