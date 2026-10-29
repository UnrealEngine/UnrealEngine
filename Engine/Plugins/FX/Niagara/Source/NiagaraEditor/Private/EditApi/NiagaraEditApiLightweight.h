// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "NiagaraEditApiLightweightTypes.h"

#include "NiagaraEditApiLightweight.generated.h"

class UNiagaraStatelessEmitter;
class UNiagaraStatelessModule;
class UNiagaraSystem;

/**
* Editor-only authoring operations for lightweight (stateless) emitters.
*
* Emitters and modules are passed as objects, and their plain properties are read and written by reflection. What is
* here is what reflection cannot do safely: registering an emitter handle, and writing distributions, whose authored
* and runtime values are separate fields that must be updated together.
*
* Navigation is reflection too, so there are no getters here for it: a system's EmitterHandles gives each handle's
* Name, EmitterMode and StatelessEmitter, and an emitter's Modules gives its modules.
*
* Modules are not added or removed: the emitter template owns a fixed module class list and the emitter instantiates
* one of each, so authoring is enable plus configure.
*
* Mutating calls return a failure reason, empty on success.
*/
UCLASS(meta = (PythonType))
class UNiagaraEditApiLightweight : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	* Adds a new lightweight emitter handle, templated on NiagaraStatelessEmitterDefault with one spawn info and a
	* default sprite renderer. Returns the name it was given, which is the requested one made unique.
	*/
	UFUNCTION(meta = (PythonCallable))
	static FName CreateLightweightEmitter(UNiagaraSystem* System, FName RequestedName, FString& OutError);

	/** Copies a handle, preserving its mode, and returns the new handle's name. SourceSystem and TargetSystem may be the same system. */
	UFUNCTION(meta = (PythonCallable))
	static FName CopyEmitterHandle(UNiagaraSystem* SourceSystem, FGuid SourceEmitterHandleId, UNiagaraSystem* TargetSystem, FName RequestedName, FString& OutError);

	/** Whether this module may be switched off. Most stock modules are mandatory, and it is a C++ query rather than a property. */
	UFUNCTION(meta = (PythonCallable))
	static bool CanDisableModule(const UNiagaraStatelessModule* Module);

	/** Fails when the module reports it cannot be disabled, rather than writing a flag the emitter build ignores. */
	UFUNCTION(meta = (PythonCallable))
	static FString SetModuleEnabled(UNiagaraStatelessModule* Module, bool bEnabled);

	/** Distribution property paths on this module. Dotted where a module nests them, e.g. Parameter0.XChannelDistribution. */
	UFUNCTION(meta = (PythonCallable))
	static TArray<FName> GetDistributionPaths(const UNiagaraStatelessModule* Module);

	UFUNCTION(meta = (PythonCallable))
	static FNiagaraEditApiEmitterLoop GetEmitterLoop(const UNiagaraStatelessEmitter* Emitter);

	/** Loop duration and delay are distributions, so they are written here rather than by assigning EmitterState. */
	UFUNCTION(meta = (PythonCallable))
	static FString SetEmitterLoop(UNiagaraStatelessEmitter* Emitter, const FNiagaraEditApiEmitterLoop& Loop);

	UFUNCTION(meta = (PythonCallable))
	static TArray<FNiagaraEditApiSpawnInfo> GetSpawnInfos(const UNiagaraStatelessEmitter* Emitter);

	/** Returns the new entry, whose SourceId addresses it in later calls. */
	UFUNCTION(meta = (PythonCallable))
	static FNiagaraEditApiSpawnInfo AddSpawnInfo(UNiagaraStatelessEmitter* Emitter, ENiagaraStatelessSpawnInfoType Type, FString& OutError);

	/** Addresses by SpawnInfo.SourceId when valid, otherwise by SpawnInfo.Index. */
	UFUNCTION(meta = (PythonCallable))
	static FString SetSpawnInfo(UNiagaraStatelessEmitter* Emitter, const FNiagaraEditApiSpawnInfo& SpawnInfo);

	UFUNCTION(meta = (PythonCallable))
	static FString RemoveSpawnInfo(UNiagaraStatelessEmitter* Emitter, FGuid SourceId, int32 Index);

	UFUNCTION(meta = (PythonCallable))
	static FNiagaraEditApiDistributionInfo GetDistribution(const UNiagaraStatelessModule* Module, FName PropertyPath);

	/** Value holds one entry of NumChannels, or a single float to broadcast to every channel. */
	UFUNCTION(meta = (PythonCallable))
	static FString SetDistributionConstant(UNiagaraStatelessModule* Module, FName PropertyPath, const TArray<float>& Value);

	/** Min and Max each hold one entry of NumChannels, or a single float to broadcast to every channel. */
	UFUNCTION(meta = (PythonCallable))
	static FString SetDistributionRange(UNiagaraStatelessModule* Module, FName PropertyPath, const TArray<float>& Min, const TArray<float>& Max);

	/**
	* The only way to write a distribution flagged bIsInteger; the float setters reject those.
	*
	* A float holds whole numbers exactly only to 16777216, so a larger value passed as a float has already been
	* rounded by the time any setter sees it. These take int32 and so cover the full range.
	*/
	UFUNCTION(meta = (PythonCallable))
	static FString SetIntDistributionConstant(UNiagaraStatelessModule* Module, FName PropertyPath, int32 Value);

	/** Equal bounds give a constant. */
	UFUNCTION(meta = (PythonCallable))
	static FString SetIntDistributionRange(UNiagaraStatelessModule* Module, FName PropertyPath, int32 Min, int32 Max);

	/**
	* User parameters this emitter's distributions bind but its owning system does not have, which is what a copy
	* between systems leaves behind. Such an emitter compiles clean and renders nothing, so the names are reported
	* rather than the parameters being created: what they should default to is the caller's decision.
	*/
	UFUNCTION(meta = (PythonCallable))
	static TArray<FName> GetUnresolvedBindings(const UNiagaraStatelessEmitter* Emitter);

	/**
	* A lookup table indexed per particle, interleaved as entry * NumChannels + channel.
	*
	* Index by UniqueID with InterpolationMode None for a discrete palette, or by ParticlesNormalizedAge with Linear
	* for a ramp. Pass NAME_None to keep the current lookup. Array mode owns the time range, so there is nothing to set.
	*/
	UFUNCTION(meta = (PythonCallable))
	static FString SetDistributionArray(UNiagaraStatelessModule* Module, FName PropertyPath, const TArray<float>& Values, FName LookupValue, ENiagaraDistributionAddressMode AddressMode, ENiagaraDistributionInterpolationMode InterpolationMode);

	/**
	* A curve over the particle's life, from Times paired with Values.
	*
	* Pass one value per time for a single curve applied to every channel, or NumChannels values per time, interleaved
	* as in SetDistributionArray, for a curve per channel. Keys are linear, so the curve passes through the values
	* given rather than overshooting them as an auto tangent would.
	*/
	UFUNCTION(meta = (PythonCallable))
	static FString SetDistributionCurve(UNiagaraStatelessModule* Module, FName PropertyPath, const TArray<float>& Times, const TArray<float>& Values, FName LookupValue);

	/**
	* Why SetDistributionBinding would refuse this binding, empty if it would take it. Changes nothing.
	*
	* The setter asks this same question, so a caller validating a set of edits before applying any of them gets the
	* same answer here that it will get on commit.
	*/
	UFUNCTION(meta = (PythonCallable))
	static FString CanBindDistribution(const UNiagaraStatelessModule* Module, FName PropertyPath, FName Binding);

	/** Binding must name a User parameter that exists on the owning system and matches the distribution's type. */
	UFUNCTION(meta = (PythonCallable))
	static FString SetDistributionBinding(UNiagaraStatelessModule* Module, FName PropertyPath, FName Binding);
};
