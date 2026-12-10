// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraEmitter.h"
#include "UObject/Object.h"

#include "NiagaraEditApiEmitters.generated.h"

struct FNiagaraEmitterHandle;

/** Identifies an exact version of a Niagara emitter. Read id from a get_versions record, or version_id from a settings object. */
USTRUCT(meta = (PythonType, ScriptName = "NiagaraEmitterVersionId"))
struct FNiagaraApiEmitterVersionId
{
	GENERATED_BODY()

	FNiagaraApiEmitterVersionId() = default;
	explicit FNiagaraApiEmitterVersionId(const FGuid& InValue) : Value(InValue) {}
	const FGuid& GetGuid() const { return Value; }

	bool operator==(const FNiagaraApiEmitterVersionId& Other) const { return Value == Other.Value; }
	friend uint32 GetTypeHash(const FNiagaraApiEmitterVersionId& Id) { return GetTypeHash(Id.Value); }

private:
	UPROPERTY(meta = (ScriptNoExport))
	FGuid Value;
};

template<>
struct TStructOpsTypeTraits<FNiagaraApiEmitterVersionId> : public TStructOpsTypeTraitsBase2<FNiagaraApiEmitterVersionId>
{
	enum { WithIdenticalViaEquality = true };
};

/** One version of an emitter asset, as it was when read. Pass id to get_asset_version_settings. */
USTRUCT(meta = (PythonType, ScriptName = "NiagaraEmitterVersionInfo"))
struct FNiagaraApiEmitterVersion
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FNiagaraApiEmitterVersionId Id;

	UPROPERTY(meta = (PythonReadOnly))
	int32 MajorVersion = 0;

	UPROPERTY(meta = (PythonReadOnly))
	int32 MinorVersion = 0;

	/** The version selected by default when adding this asset to a system. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bExposed = false;
};

/**
 * Settings of one standard emitter version, read and written live through get_ and set_ functions. A refused value raises and leaves the emitter unchanged.
 * Each set is its own undo step; wrap several in unreal.ScopedEditorTransaction to undo them together.
 * Every call raises once the version is deleted, or the emitter handle is removed or bound to another emitter. Acquire the settings again.
 */
UCLASS(Transient)
class UNiagaraEmitterVersionSettings : public UObject
{
	GENERATED_BODY()

public:
	/** Simulates particle positions relative to the emitter. */
	UFUNCTION(meta = (PythonCallable))
	bool GetLocalSpace() const;

	UFUNCTION(meta = (PythonCallable))
	void SetLocalSpace(bool Value);

	/** Non-deterministic random numbers, or deterministic numbers that do or do not depend on the emitter name. */
	UFUNCTION(meta = (PythonCallable))
	ENiagaraDeterminismMode GetDeterminismMode() const;

	UFUNCTION(meta = (PythonCallable))
	void SetDeterminismMode(ENiagaraDeterminismMode Value);

	/** Seed for deterministic random numbers. */
	UFUNCTION(meta = (PythonCallable))
	int32 GetRandomSeed() const;

	/** Raises while the determinism mode is disabled. */
	UFUNCTION(meta = (PythonCallable))
	void SetRandomSeed(int32 Value);

	/** Which scripts and interpolation run on a particle's first frame. */
	UFUNCTION(meta = (PythonCallable))
	ENiagaraInterpolatedSpawnMode GetInterpolatedSpawnMode() const;

	UFUNCTION(meta = (PythonCallable))
	void SetInterpolatedSpawnMode(ENiagaraInterpolatedSpawnMode Value);

	/** CPU or GPU simulation. */
	UFUNCTION(meta = (PythonCallable))
	ENiagaraSimTarget GetSimTarget() const;

	UFUNCTION(meta = (PythonCallable))
	void SetSimTarget(ENiagaraSimTarget Value);

	/** Whether the emitter can delay system activation or rendering. */
	UFUNCTION(meta = (PythonCallable))
	ENiagaraEmitterImportance GetImportance() const;

	UFUNCTION(meta = (PythonCallable))
	void SetImportance(ENiagaraEmitterImportance Value);

	/** Dynamic, fixed or programmable emitter bounds. */
	UFUNCTION(meta = (PythonCallable))
	ENiagaraEmitterCalculateBoundMode GetCalculateBoundsMode() const;

	/** Raises when the owning system fixes its bounds or always renders, which overrides emitter bounds. */
	UFUNCTION(meta = (PythonCallable))
	void SetCalculateBoundsMode(ENiagaraEmitterCalculateBoundMode Value);

	/** Bounding box used when emitter bounds are fixed. */
	UFUNCTION(meta = (PythonCallable))
	FBox GetFixedBounds() const;

	/** Raises unless the bounds mode is fixed and the box is valid, finite and ordered. */
	UFUNCTION(meta = (PythonCallable))
	void SetFixedBounds(const FBox& Value);

	/** Whether particles carry stable per-particle ids. */
	UFUNCTION(meta = (PythonCallable, ScriptName = "GetRequiresPersistentIds"))
	bool GetRequiresPersistentIDs() const;

	UFUNCTION(meta = (PythonCallable, ScriptName = "SetRequiresPersistentIds"))
	void SetRequiresPersistentIDs(bool Value);

	/** Platforms and quality levels the emitter runs on. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraPlatformSet GetPlatforms() const;

	UFUNCTION(meta = (PythonCallable))
	void SetPlatforms(const FNiagaraPlatformSet& Value);

	/** Scalability overrides for this version. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraEmitterScalabilityOverrides GetScalabilityOverrides() const;

	UFUNCTION(meta = (PythonCallable))
	void SetScalabilityOverrides(const FNiagaraEmitterScalabilityOverrides& Value);

	/** Maximum GPU particle spawns per frame. Zero uses the engine limit. */
	UFUNCTION(meta = (PythonCallable))
	int32 GetMaxGPUParticlesSpawnPerFrame() const;

	/** Raises unless the sim target is GPU and the value is not negative. */
	UFUNCTION(meta = (PythonCallable))
	void SetMaxGPUParticlesSpawnPerFrame(int32 Value);

	/** How particle capacity is allocated. */
	UFUNCTION(meta = (PythonCallable))
	EParticleAllocationMode GetAllocationMode() const;

	UFUNCTION(meta = (PythonCallable))
	void SetAllocationMode(EParticleAllocationMode Value);

	/** Initial particle allocation for a manual estimate or fixed count. */
	UFUNCTION(meta = (PythonCallable))
	int32 GetPreAllocationCount() const;

	/** Raises unless the allocation mode is manual estimate or fixed count and the value is not negative. */
	UFUNCTION(meta = (PythonCallable))
	void SetPreAllocationCount(int32 Value);

	/** Emitters this one runs after. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraDataInterfaceEmitterBinding> GetEmitterDependencies() const;

	/** Raises when a dependency bound by name is not an emitter of the owning system. */
	UFUNCTION(meta = (PythonCallable))
	void SetEmitterDependencies(const TArray<FNiagaraDataInterfaceEmitterBinding>& Value);

	/** Particle attributes kept when the system trims unused attributes. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FString> GetAttributesToPreserve() const;

	/** Names are not checked against the particle attributes, as in the emitter properties panel. */
	UFUNCTION(meta = (PythonCallable))
	void SetAttributesToPreserve(const TArray<FString>& Value);

	/** Editor view shown when this emitter is added to a system. */
	UFUNCTION(meta = (PythonCallable))
	ENiagaraEmitterDefaultSummaryState GetAddEmitterDefaultViewState() const;

	UFUNCTION(meta = (PythonCallable))
	void SetAddEmitterDefaultViewState(ENiagaraEmitterDefaultSummaryState Value);

private:
	friend class UNiagaraEditApiEmitters;

	/** The version these settings read and write. Pass it to get_asset_version_settings to select the same version of the asset. */
	UPROPERTY(Transient, meta = (PythonReadOnly))
	FNiagaraApiEmitterVersionId VersionId;

	TWeakObjectPtr<UNiagaraSystem> System;
	TWeakObjectPtr<UNiagaraEmitter> Emitter;
	FGuid HandleId;

	/** Null once the version is deleted, or the system's handle is removed or bound to another emitter or version. */
	FVersionedNiagaraEmitterData* FindData() const;

	/** FindData, raising a script error when it is null. */
	FVersionedNiagaraEmitterData* Resolve() const;

	/** Writes the member of Properties called PropertyName to the version, raising a script error when the value is refused. */
	void Write(FName PropertyName, const FVersionedNiagaraEmitterData& Properties);
};

/** Selects version-specific settings on standard Niagara emitters. */
UCLASS()
class UNiagaraEditApiEmitters : public UObject
{
	GENERATED_BODY()

public:
	/** Settings of the version a system's emitter currently uses. Raises for a lightweight emitter, which has no versions. */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraEmitterVersionSettings* GetVersionSettings(UNiagaraSystem* System, const FNiagaraEmitterHandle& EmitterHandle) const;

	/** Settings of one version of a standalone emitter asset. Pass the id of a record returned by get_versions(emitter). */
	UFUNCTION(meta = (PythonCallable))
	UNiagaraEmitterVersionSettings* GetAssetVersionSettings(UNiagaraEmitter* Emitter, const FNiagaraApiEmitterVersionId& VersionId) const;

	/** Every version of a standalone emitter asset, lowest first. */
	UFUNCTION(meta = (PythonCallable))
	TArray<FNiagaraApiEmitterVersion> GetVersions(UNiagaraEmitter* Emitter) const;

	/** Turns on versioning for a standalone emitter asset, whose data becomes version 1.0. Raises when it is already on. */
	UFUNCTION(meta = (PythonCallable))
	void EnableVersioning(UNiagaraEmitter* Emitter, bool bShouldTransact = true);

	/** Adds version Major.Minor to a standalone emitter asset with versioning on and returns its id; the exposed version stays as it is. Raises for 1.0, a major version below 1 or a version it has. */
	UFUNCTION(meta = (PythonCallable))
	FNiagaraApiEmitterVersionId AddVersion(UNiagaraEmitter* Emitter, int32 MajorVersion, int32 MinorVersion, bool bShouldTransact = true);

	/** Makes a version of a standalone emitter asset the one new users get. Raises for an unknown version or the exposed one. */
	UFUNCTION(meta = (PythonCallable))
	void ExposeVersion(UNiagaraEmitter* Emitter, const FNiagaraApiEmitterVersionId& VersionId, bool bShouldTransact = true);

	/** Deletes a version of a standalone emitter asset and its data. Raises for the exposed version or 1.0. */
	UFUNCTION(meta = (PythonCallable))
	void DeleteVersion(UNiagaraEmitter* Emitter, const FNiagaraApiEmitterVersionId& VersionId, bool bShouldTransact = true);

	/**
	 * Has a version of a standalone emitter asset inherit from Parent, as the emitter's Parent menu does, and merges the parent's changes in. An unset ParentVersionId uses the parent's
	 * exposed version. Raises when Parent is not an emitter asset, is the emitter or inherits from it, or the merge fails.
	 */
	UFUNCTION(meta = (PythonCallable))
	void SetParent(UNiagaraEmitter* Emitter, const FNiagaraApiEmitterVersionId& VersionId, UNiagaraEmitter* Parent, const FNiagaraApiEmitterVersionId& ParentVersionId, bool bShouldTransact = true);

	/** Stops a version of a standalone emitter asset inheriting, keeping what it inherited as its own. Raises when it has no parent. */
	UFUNCTION(meta = (PythonCallable))
	void RemoveParent(UNiagaraEmitter* Emitter, const FNiagaraApiEmitterVersionId& VersionId, bool bShouldTransact = true);
};
