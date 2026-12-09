// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM.h"
#include "Containers/ContainersFwd.h"
#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/PimplPtr.h"
#include "UObject/GCObject.h"
#include "NiagaraTypes.h"

//////////////////////////////////////////////////////////////////////////

enum class ENiagaraTypeRegistryFlags : uint32
{
	None					= 0,

	AllowUserVariable		= (1 << 0),
	AllowSystemVariable		= (1 << 1),
	AllowEmitterVariable	= (1 << 2),
	AllowParticleVariable	= (1 << 3),
	AllowAnyVariable		= (AllowUserVariable | AllowSystemVariable | AllowEmitterVariable | AllowParticleVariable),
	AllowNotUserVariable	= (AllowSystemVariable | AllowEmitterVariable | AllowParticleVariable),

	AllowParameter			= (1 << 4),
	AllowPayload			= (1 << 5),

	IsUserDefined			= (1 << 6),

};

ENUM_CLASS_FLAGS(ENiagaraTypeRegistryFlags)

/* Contains all types currently available for use in Niagara
* Used by UI to provide selection; new uniforms and variables
* may be instanced using the types provided here
*
* Every registered type owns a slot whose index is what FNiagaraTypeDefinitionHandle stores. Resolving a handle and
* registering an already known type are lock-free: published slot contents are never freed while the registry exists, so
* a reference returned by the registry stays readable even if the type is later invalidated or rebound. Such a reference
* keeps naming the object it named until GC destroys that object, then reads as an invalid type. A handle always resolves
* to the slot's current type, which only changes when GC destroys the type's object or the type is recreated at its path
* (a remount, a package reload). All changes go through a single writer lock.
*/
class FNiagaraTypeRegistry : public FGCObject
{
public:
	using FRegisteredTypesArray UE_DEPRECATED(6.0, "The registry no longer stores its types in an array of TUniquePtrs.") = TArray<TUniquePtr<FNiagaraTypeDefinition>>;

	static NIAGARA_API TArray<FNiagaraTypeDefinition> GetRegisteredTypes();
	static NIAGARA_API TArray<FNiagaraTypeDefinition> GetRegisteredUserVariableTypes();
	static NIAGARA_API TArray<FNiagaraTypeDefinition> GetRegisteredSystemVariableTypes();
	static NIAGARA_API TArray<FNiagaraTypeDefinition> GetRegisteredEmitterVariableTypes();
	static NIAGARA_API TArray<FNiagaraTypeDefinition> GetRegisteredParticleVariableTypes();
	static NIAGARA_API TArray<FNiagaraTypeDefinition> GetRegisteredParameterTypes();
	static NIAGARA_API TArray<FNiagaraTypeDefinition> GetRegisteredPayloadTypes();
	static NIAGARA_API TArray<FNiagaraTypeDefinition> GetUserDefinedTypes();
	static NIAGARA_API TArray<FNiagaraTypeDefinition> GetNumericTypes();
	static NIAGARA_API TArray<FNiagaraTypeDefinition> GetIndexTypes();

	static NIAGARA_API TOptional<FNiagaraTypeDefinition> GetRegisteredTypeByName(FName TypeName);

	static NIAGARA_API UNiagaraDataInterfaceBase* GetDefaultDataInterfaceByName(const FString& DIClassName);

	/** Removes every user-defined type from all category lists. The types stay registered, so existing handles stay valid. */
	AUTORTFM_OPEN static NIAGARA_API void ClearUserDefinedRegistry();

	UE_DEPRECATED(4.27, "This overload is deprecated, please use the Register function that takes registration flags instead.")
	static NIAGARA_API void Register(const FNiagaraTypeDefinition& NewType, bool bCanBeParameter, bool bCanBePayload, bool bIsUserDefined);

	static NIAGARA_API void ProcessRegistryQueue();

	static NIAGARA_API void Register(const FNiagaraTypeDefinition &NewType, ENiagaraTypeRegistryFlags Flags);

	static NIAGARA_API bool IsStaticPossible(const FNiagaraTypeDefinition& InSrc);

	static NIAGARA_API void RegisterStructConverter(const FNiagaraTypeDefinition& SourceType, const FNiagaraLwcStructConverter& StructConverter);

	static NIAGARA_API FNiagaraLwcStructConverter GetStructConverter(const FNiagaraTypeDefinition& SourceType);

	static NIAGARA_API FNiagaraTypeDefinition GetTypeForStruct(UScriptStruct* InStruct);

	/** Returns the registered definition of a core type. It carries its slot index, so handles built from it skip the lookup. */
	AUTORTFM_OPEN static NIAGARA_API const FNiagaraTypeDefinition& GetCoreType(ENiagaraCoreType CoreType);

	/**
	 * Returns true if Predicate accepts the struct, enum or class of a registered type. Unmounted types count, since compiles in
	 * flight can still use them. Editor code uses this to decide whether a change to an object must wait for compiles. Call
	 * on the game thread, outside GC.
	 */
	static NIAGARA_API bool AnyRegisteredTypeObject(TFunctionRef<bool(const UObject&)> Predicate);
	static NIAGARA_API bool IsRegisteredTypeObject(const UObject* Object);

	/**
	 * Returns true if the next GC will rebind or invalidate a slot: a registered type's references were replaced (a force
	 * delete, a consolidation or a package reload) or its object was marked as garbage. Call on the game thread, outside GC.
	 */
	static NIAGARA_API bool HasTypeChangesPendingGC();

	/**
	 * Unmounts every type whose package is under one of the paths: the registry releases its reference and the type lists
	 * and name lookups skip it, but handles keep resolving to it until GC destroys the object, so an operation in flight
	 * sees a consistent type. The slot keeps its index, so a type recreated at the same path (a remounted plugin) gets the
	 * same index back, and remounting the plugin restores a type whose object is still alive.
	 * Only a plugin content mount (OnNewPluginContentMounted) of the same path ends an unmount: registering the same object
	 * again doesn't re-root it, so a re-registration during an unload can't keep the plugin alive. Pass only plugin mounted
	 * asset paths that are being unmounted; any other path leaves its types unrooted and unlisted until GC destroys them.
	 */
	static NIAGARA_API void InvalidateTypesByPath(const FString& AssetPath);
	AUTORTFM_OPEN static NIAGARA_API void InvalidateTypesByPaths(TConstArrayView<FString> AssetPaths);

	/** LazySingleton interface */
	static NIAGARA_API FNiagaraTypeRegistry& Get();
	static void Init();
	static void TearDown();

	/** FGCObject interface */
	NIAGARA_API virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	NIAGARA_API virtual FString GetReferencerName() const override;

	template<typename TAction>
	UE_DEPRECATED(6.0, "Use GetRegisteredTypes instead.")
	static void ForEachRegisteredType(TAction Func)
	{
		ForEachRegisteredTypeInternal([&Func](const FNiagaraTypeDefinition& TypeDef) -> bool
		{
			return Func(TypeDef);
		});
	}

	/** While any instance exists, plugin unmounts are queued and their types are unmounted when the last instance is destroyed. */
	class FSuspendPluginUnmounting
	{
	public:
		UE_NONCOPYABLE(FSuspendPluginUnmounting);

		// An abort skips the destructor, so the abort handler resumes instead
		UE_NODISCARD_CTOR FSuspendPluginUnmounting()
		{
			SuspendPluginUnmount();
			AutoRTFM::PushOnAbortHandler(this, []
			{
				ResumePluginUnmount();
			});
		}

		// The resume runs in the open, so inside a transaction it waits for the commit: an abort brings this back to life
		// when it was made outside, or runs the abort handler when it was made inside, and either way resumes once.
		// Outside a transaction it resumes at once.
		~FSuspendPluginUnmounting()
		{
			AutoRTFM::OnCommit([]
			{
				ResumePluginUnmount();
			});
		}
	};

private:
	class FImpl;

	friend class FLazySingleton;
	friend struct FNiagaraTypeDefinitionHandle;

	NIAGARA_API FNiagaraTypeRegistry();
	NIAGARA_API virtual ~FNiagaraTypeRegistry();

	AUTORTFM_OPEN static NIAGARA_API void SuspendPluginUnmount();
	AUTORTFM_OPEN static NIAGARA_API void ResumePluginUnmount();

	/** Returns the slot index for the type, registering it if it's new. Returns INDEX_NONE for an invalid type. */
	AUTORTFM_OPEN static NIAGARA_API int32 RegisterTypeInternal(const FNiagaraTypeDefinition& NewType);

	/** Returns the type in the slot, or an invalid type for INDEX_NONE, an unknown index or an invalidated slot. */
	AUTORTFM_OPEN static NIAGARA_API const FNiagaraTypeDefinition& GetRegisteredType(int32 TypeIndex);

	/** Calls Func for every valid registered type in slot order until it returns false. */
	static NIAGARA_API void ForEachRegisteredTypeInternal(TFunctionRef<bool(const FNiagaraTypeDefinition&)> Func);

	/** The index cached on a type definition is only a hint, read and written with relaxed atomics because definitions are shared across threads. */
	static int32 LoadCachedIndex(const FNiagaraTypeDefinition& Type);
	static void StoreCachedIndex(const FNiagaraTypeDefinition& Type, int32 Index);

	TPimplPtr<FImpl> Impl;
};

class UE_DEPRECATED(6.0, "Resolving a type handle no longer takes a lock, so the per-thread proxy does nothing.") FNiagaraTypeRegistryTLSProxy final
{
public:
	FNiagaraTypeRegistryTLSProxy() = default;
	~FNiagaraTypeRegistryTLSProxy() = default;
};
