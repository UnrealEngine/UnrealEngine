// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraEditApiLightweightTypes.h"
#include "UObject/Object.h"

#include "NiagaraEditApiLightweight.generated.h"

class UNiagaraStatelessEmitter;
class UNiagaraStatelessModule;
class UNiagaraSystem;

/**
* Authoring for lightweight (stateless) emitters: the edits a plain property write cannot make safely.
*
* A lightweight emitter is the handle's StatelessEmitter. It has a fixed set of modules, switched on or off, whose plain
* settings are properties; spawn entries, addressed by NiagaraEditApiLightweightSpawnInfoId; and distributions, addressed by
* NiagaraEditApiLightweightDistributionRef, whose authored and runtime values change together.
*
* A failure raises and leaves the asset unchanged. A write is one undo step, titled as the stack titles the same edit.
*/
UCLASS()
class UNiagaraEditApiLightweight : public UObject
{
	GENERATED_BODY()

public:
	/** Uniquely named, with the default template, one spawn entry and a sprite renderer. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraEmitterHandle AddLightweightEmitter(UNiagaraSystem* System, bool bShouldTransact = true);

	/**
	 * Keeps the handle's mode and gives the copy a unique name. The systems may be the same. From another system, the copy calls the target's
	 * own copies of the source's scratch pads, and brings the User parameters it references; one the target has under the same name with
	 * another type is added under a unique name, which the copy then references.
	 */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraEmitterHandle CopyEmitterHandle(UNiagaraSystem* SourceSystem, const FNiagaraEmitterHandle& SourceEmitterHandle, UNiagaraSystem* TargetSystem, bool bShouldTransact = true);

	/** One module per class the template lists, enabled or not. */
	UFUNCTION(meta = (PythonCallable))
	TArray<UNiagaraStatelessModule*> GetModules(const UNiagaraStatelessEmitter* Emitter) const;

	/** False for a mandatory module, which SetModuleEnabled and RemoveModule refuse. */
	UFUNCTION(meta = (PythonCallable))
	bool CanDisableModule(const UNiagaraStatelessModule* Module) const;

	/** Keeps the module's settings. The current value records nothing. */
	UFUNCTION(meta = (PythonCallable))
	void SetModuleEnabled(UNiagaraStatelessModule* Module, bool bEnabled, bool bShouldTransact = true);

	/** The stack's delete: resets the settings to their defaults and disables the module. */
	UFUNCTION(meta = (PythonCallable))
	void RemoveModule(UNiagaraStatelessModule* Module, bool bShouldTransact = true);

	/** A detached copy to edit for SetEmitterState; editing the struct read off the emitter's property writes through to it, outside any transaction. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraEmitterStateData GetEmitterState(const UNiagaraStatelessEmitter* Emitter) const;

	/** Refused if a range's runtime Min or Max disagrees with its authored ChannelConstantsAndRanges. */
	UFUNCTION(meta = (PythonCallable))
	void SetEmitterState(UNiagaraStatelessEmitter* Emitter, const FNiagaraEmitterStateData& State, bool bShouldTransact = true);

	/** In stack order. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraEditApiLightweightSpawnInfoId> GetSpawnInfos(UNiagaraStatelessEmitter* Emitter) const;

	UFUNCTION(meta = (PythonCallable))
	FNiagaraStatelessSpawnInfo GetSpawnInfo(const UNiagaraStatelessEmitter* Emitter, const FNiagaraEditApiLightweightSpawnInfoId& SpawnInfo) const;

	/** Appends InitialValue under a new id. Refused under the same checks as SetSpawnInfo. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraEditApiLightweightSpawnInfoId CreateSpawnInfo(UNiagaraStatelessEmitter* Emitter, const FNiagaraStatelessSpawnInfo& InitialValue, bool bShouldTransact = true);

	/** Never creates an entry. Refused if a range's runtime Min or Max disagrees with its authored ChannelConstantsAndRanges. */
	UFUNCTION(meta = (PythonCallable))
	void SetSpawnInfo(UNiagaraStatelessEmitter* Emitter, const FNiagaraEditApiLightweightSpawnInfoId& SpawnInfo, const FNiagaraStatelessSpawnInfo& Value, bool bShouldTransact = true);

	UFUNCTION(meta = (PythonCallable))
	void RemoveSpawnInfo(UNiagaraStatelessEmitter* Emitter, const FNiagaraEditApiLightweightSpawnInfoId& SpawnInfo, bool bShouldTransact = true);

	/** Object is a lightweight module, or a lightweight emitter for its state distributions. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraEditApiLightweightDistributionRef> GetDistributions(UObject* Object) const;

	UFUNCTION(meta = (PythonCallable))
	FNiagaraEditApiDistributionInfo GetDistribution(const FNiagaraEditApiLightweightDistributionRef& Distribution) const;

	/** Value holds NumChannels floats, or one for every channel. */
	UFUNCTION(meta = (PythonCallable))
	void SetDistributionConstant(const FNiagaraEditApiLightweightDistributionRef& Distribution, const TArray<float>& Value, bool bShouldTransact = true);

	/** Min and Max each hold NumChannels floats, or one for every channel. */
	UFUNCTION(meta = (PythonCallable))
	void SetDistributionRange(const FNiagaraEditApiLightweightDistributionRef& Distribution, const TArray<float>& Min, const TArray<float>& Max, bool bShouldTransact = true);

	/** For integer distributions, which the float setters refuse. */
	UFUNCTION(meta = (PythonCallable))
	void SetIntDistributionConstant(const FNiagaraEditApiLightweightDistributionRef& Distribution, int32 Value, bool bShouldTransact = true);

	/** Equal bounds give a constant. */
	UFUNCTION(meta = (PythonCallable))
	void SetIntDistributionRange(const FNiagaraEditApiLightweightDistributionRef& Distribution, int32 Min, int32 Max, bool bShouldTransact = true);

	/**
	* A per-particle lookup table, Values interleaved as entry * NumChannels + channel. NAME_None keeps the current LookupValue.
	* UniqueID with no interpolation gives a discrete palette; ParticlesNormalizedAge with Linear gives a ramp.
	*/
	UFUNCTION(meta = (PythonCallable))
	void SetDistributionArray(const FNiagaraEditApiLightweightDistributionRef& Distribution, const TArray<float>& Values, FName LookupValue, ENiagaraDistributionAddressMode AddressMode, ENiagaraDistributionInterpolationMode InterpolationMode, bool bShouldTransact = true);

	/** Linear keys over the particle's life: one value per time for every channel, or NumChannels per time, interleaved as in SetDistributionArray. */
	UFUNCTION(meta = (PythonCallable))
	void SetDistributionCurve(const FNiagaraEditApiLightweightDistributionRef& Distribution, const TArray<float>& Times, const TArray<float>& Values, FName LookupValue, bool bShouldTransact = true);

	/** The setter's own check, without the edit. Raises only for a bad Distribution. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraEditApiLightweightBindingCheck CanBindDistribution(const FNiagaraEditApiLightweightDistributionRef& Distribution, const FNiagaraApiVariableDescriptor& UserParameter) const;

	/** UserParameter must exist on the owning system with the distribution's type. */
	UFUNCTION(meta = (PythonCallable))
	void SetDistributionBinding(const FNiagaraEditApiLightweightDistributionRef& Distribution, const FNiagaraApiVariableDescriptor& UserParameter, bool bShouldTransact = true);

	/** User parameters the emitter binds that its system lacks, as a copy between systems leaves. They compile clean but render nothing. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraApiVariableDescriptor> GetUnresolvedBindings(const UNiagaraStatelessEmitter* Emitter) const;
};
