// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/DerivedFrom.h"
#include "UObject/Class.h"
#include "UObject/ObjectKey.h"
#include "Misc/NotNull.h"
#include "Misc/TVariant.h"
#include "Templates/SharedPointer.h"
#include "MassCoreConcepts.h"
#include "Mass/EntityRelations.h"
#include "Mass/ModuleUnloadTypes.h"
#include "Mass/ExternalSubsystemTraits.h"
#include "MassSystem.h"

#include <type_traits>

#define UE_API MASSCORE_API


// Deliberately only forward-declared: this header never needs the complete type. The USubsystem-constrained
// back-compat templates below evaluate their constraints only when instantiated with a concrete (complete) T,
// which transitively completes USubsystem at those call sites.
class USubsystem;
struct FMassEntityManager;

namespace UE::Mass
{
	using namespace Relations;
	struct FRelationData;
	struct FModuleUnloadContext;

	/** Handle for identifying and managing types in the type manager */
	struct FTypeHandle
	{
		FTypeHandle() = default;
		FTypeHandle(const FTypeHandle&) = default;

		bool operator==(const FTypeHandle&) const = default;

		bool IsValid() const;

		const UClass* GetClass() const
		{
			return Cast<const UClass>(TypeKey.ResolveObjectPtr());
		}

		const UScriptStruct* GetScriptStruct() const
		{
			return Cast<UScriptStruct>(TypeKey.ResolveObjectPtr());
		}

		friend inline uint32 GetTypeHash(const FTypeHandle& InHandle)
		{
			return GetTypeHash(InHandle.TypeKey);
		}

		FName GetFName() const
		{
			const UStruct* RepresentedType = TypeKey.ResolveObjectPtr();
			return GetFNameSafe(RepresentedType);
		}

		FString ToString() const
		{
			const UStruct* RepresentedType = TypeKey.ResolveObjectPtr();
			return GetNameSafe(RepresentedType);
		}

	private:
		friend struct FTypeManager;
		UE_API explicit FTypeHandle(TObjectKey<const UStruct> InTypeKey);

		TObjectKey<const UStruct> TypeKey;
	};

	/** Placeholder to be used when no traits have been specified nor the type is known */
	struct FEmptyTypeTraits
	{
	};

	/** Traits of USubsystem-based types */
	struct FSystemTypeTraits
	{
		FSystemTypeTraits() = default;

		/** Factory function for creating traits specific to a given subsystem type */
		template <typename T>
		static FSystemTypeTraits Make()
		{
			FSystemTypeTraits Traits;
			Traits.bGameThreadOnly = TMassExternalSubsystemTraits<T>::GameThreadOnly;
			Traits.bThreadSafeWrite = TMassExternalSubsystemTraits<T>::ThreadSafeWrite;

			Traits.SubsystemClass = T::StaticClass();
			// Register the FMassSystem wrapper if TMassExternalSubsystemTraits<T> defines FSystem
			if constexpr (requires { typename TMassExternalSubsystemTraits<T>::FSystem; })
			{
				Traits.SystemStruct = TMassExternalSubsystemTraits<T>::FSystem::StaticStruct();
			}

			return Traits;
		}

		UE_API static FSystemTypeTraits Make(TNotNull<UClass*> SubsystemClass);

		/** Whether the subsystem must  be run on the Game Thread */
		bool bGameThreadOnly = true;
		/** Whether the subsystem supports thread-safe write operations */
		bool bThreadSafeWrite = false;
		/** The FMassSystem-derived UScriptStruct representing this subsystem in FMassSystemBitSet */
		const UScriptStruct* SystemStruct = nullptr;
		/** The original USubsystem-derived UClass this wrapper represents */
		const UClass* SubsystemClass = nullptr;
	};

	using FSubsystemTypeTraits UE_DEPRECATED(5.8, "Renamed to FSystemTypeTraits.") = FSystemTypeTraits;

	/** Traits of Shared Fragment types */
	struct FSharedFragmentTypeTraits
	{
		FSharedFragmentTypeTraits() = default;

		/** Factory function for creating traits specific to a given shared fragment type */
		template<CSharedFragment T>
		static FSharedFragmentTypeTraits Make()
		{
			FSharedFragmentTypeTraits Traits;
			Traits.bGameThreadOnly = TMassSharedFragmentTraits<T>::GameThreadOnly;
			return MoveTemp(Traits);
		}

		/** Whether the shared fragment has to be used only on the Game Thread */
		bool bGameThreadOnly = true;
	};

	/**
	 * Wrapper for metadata and traits about specific types. The type is used by the TypeManager
	 * to uniformly store information for all types.
	 */
	struct FTypeInfo
	{
		using FTypeTraits = TVariant<FEmptyTypeTraits
			, FSystemTypeTraits
			, FSharedFragmentTypeTraits
			, FRelationTypeTraits>;

		FName TypeName;
		FTypeTraits Traits;

		/** Fetches stored data as FSystemTypeTraits, if applicable, or null otherwise */
		const FSystemTypeTraits* GetAsSystemTraits() const;

		/** Fetches stored data as FSharedFragmentTypeTraits, if applicable, or null otherwise */
		const FSharedFragmentTypeTraits* GetAsSharedFragmentTraits() const;

		/** Fetches stored data as FRelationTypeTraits, if applicable, or null otherwise */
		const FRelationTypeTraits* GetAsRelationTraits() const;

		/** Fetches stored data as FRelationTypeTraits. Will complain if stored data is not of FRelationTypeTraits type */
		const FRelationTypeTraits& GetAsRelationTraitsChecked() const;
	};

	struct FTypeManager : TSharedFromThis<FTypeManager>
	{
		DECLARE_MULTICAST_DELEGATE_OneParam(FOnRegisterBuiltInTypes, FTypeManager& /*Instance*/);

		/**
		 * Move-only, ref-counted handle for a static type registration. The static registry tracks
		 * how many handles reference each type - the entry is only removed when the last handle
		 * for that type is destroyed. Already-initialized FTypeManager instances are unaffected.
		 */
		struct FStaticTypeRegistrationHandle
		{
			FStaticTypeRegistrationHandle() = default;
			UE_API ~FStaticTypeRegistrationHandle();

			UE_API FStaticTypeRegistrationHandle(FStaticTypeRegistrationHandle&& InOther);
			UE_API FStaticTypeRegistrationHandle& operator=(FStaticTypeRegistrationHandle&& InOther);

			FStaticTypeRegistrationHandle(const FStaticTypeRegistrationHandle&) = delete;
			FStaticTypeRegistrationHandle& operator=(const FStaticTypeRegistrationHandle&) = delete;

			bool IsValid() const;

		private:
			friend struct FTypeManager;
			TObjectKey<const UStruct> RegisteredType;
		};

		UE_API explicit FTypeManager(FMassEntityManager& InEntityManager);
		UE_API ~FTypeManager();

		void RegisterBuiltInTypes();

		/**
		 * @return whether the type manager instance has any types registered at all.
		 */
		bool IsEmpty() const;

		/** Register traits for given subsystem type */
		UE_API FTypeHandle RegisterType(TNotNull<const UStruct*> InType, FSystemTypeTraits&&);
		/** Register traits for given shared fragments type */
		UE_API FTypeHandle RegisterType(TNotNull<const UStruct*> InType, FSharedFragmentTypeTraits&&);
		/** Register traits for given relation type */
		UE_API FTypeHandle RegisterType(FRelationTypeTraits&&);

		/** Registration helper for shared fragments */
		template<CSharedFragment T>
		FTypeHandle RegisterType();

		/** Registration helper for systems. T can be the USubsystem-derived class itself or its FMassSystem wrapper struct. */
		template<CSystem T>
		FTypeHandle RegisterType();

		/** Back-compat flavor for subsystem types that have no FMassSystem wrapper declared. */
		template<typename T> requires (UE::CDerivedFrom<std::remove_reference_t<T>, USubsystem> && !CSystem<T>)
		UE_DEPRECATED(5.9, "Wrapper-less subsystem types are deprecated. Declare a FMassSystem wrapper for the subsystem with "
			"UE_DECLARE_MASS_SUBSYSTEM_WRAPPER + UE_DEFINE_MASS_SUBSYSTEM_WRAPPER. See MassSystem.h.")
		FTypeHandle RegisterType();

		/**
		 * @return stored traits for the type represented by TypeHandle, or null if the type is unknown
		 */
		const FTypeInfo* GetTypeInfo(FTypeHandle TypeHandle) const;

		/**
		 * @return stored traits for the type represented by TypeKey, or null if the type is unknown
		 */
		const FTypeInfo* GetTypeInfo(TObjectKey<const UStruct> TypeKey) const;

		const FRelationTypeTraits& GetRelationTypeChecked(const FTypeHandle TypeHandle) const;
		const FRelationTypeTraits& GetRelationTypeChecked(const TNotNull<const UScriptStruct*> RelationOrElementType) const;
		UE_API FTypeHandle GetRelationTypeHandle(const TNotNull<const UScriptStruct*> RelationOrElementType) const;
		UE_API bool IsValidRelationType(const TNotNull<const UScriptStruct*> RelationOrElementType) const;

		/** Alias for the iterator type that can be used to iterate all of stored type traits information */
		using FTypeInfoConstIterator = TMap<FTypeHandle, FTypeInfo>::TConstIterator;

		/**
		 * Alias for the iterator type that can be used to iterate over stored subsystem types.
		 * Note that this iterator will only point to types, not type trait data. Contents of this iterator
		 * need to be used with GetTypeInfo to get actual traits data.
		 */
		using FSubsystemTypeConstIterator = TSet<FTypeHandle>::TConstIterator;

		FTypeInfoConstIterator MakeIterator() const;
		FSubsystemTypeConstIterator MakeSubsystemIterator() const;

		FMassEntityManager& GetEntityManager();

		static FTypeHandle MakeTypeHandle(TNotNull<const UStruct*> InTypeKey);

		/**
		 * Broadcasts as part of FTypeManager::RegisterBuiltInTypes call, giving a chance to the external code to
		 * register additional types that are supposed to be available from the very start.
		 */
		UE_API static FOnRegisterBuiltInTypes OnRegisterBuiltInTypes;

		//---------------------------------------------------------------------
		// Static type registration
		// Types registered here are copied into every FTypeManager instance
		// during RegisterBuiltInTypes(). Use for types whose lifetime spans
		// multiple entity managers (engine subsystems, game instance subsystems).
		// RegisterBuiltInTypes is one-shot per manager: after a module unload
		// sweeps a type out of a live manager, a reload's re-registration
		// reaches only managers created afterwards - live managers are not
		// re-drained.
		//---------------------------------------------------------------------

		/**
		 * Register a type statically with an RAII handle. Destroying the returned handle removes
		 * the type from the static registry (future TypeManager instances won't see it).
		 */
		UE_API static FStaticTypeRegistrationHandle RegisterStaticType(TNotNull<const UStruct*> InType, FSystemTypeTraits&& TypeTraits);
		UE_API static FStaticTypeRegistrationHandle RegisterStaticType(TNotNull<const UStruct*> InType, FSharedFragmentTypeTraits&& TypeTraits);

		/** RAII static registration for system types. T can be the USubsystem-derived class itself or its FMassSystem wrapper struct. */
		template<CSystem T>
		static FStaticTypeRegistrationHandle RegisterStaticType();

		/** Back-compat flavor for subsystem types that have no FMassSystem wrapper declared. */
		template<typename T> requires (UE::CDerivedFrom<std::remove_reference_t<T>, USubsystem> && !CSystem<T>)
		UE_DEPRECATED(5.9, "Wrapper-less subsystem types are deprecated. Declare a FMassSystem wrapper for the subsystem with "
			"UE_DECLARE_MASS_SUBSYSTEM_WRAPPER + UE_DEFINE_MASS_SUBSYSTEM_WRAPPER. See MassSystem.h.")
		static FStaticTypeRegistrationHandle RegisterStaticType();

		/** RAII static registration for shared fragment types. T must satisfy CSharedFragment. */
		template<CSharedFragment T>
		static FStaticTypeRegistrationHandle RegisterStaticType();

		//---------------------------------------------------------------------
		// USystem <-> FMassSystem mapping
		//---------------------------------------------------------------------
		/**
		 * Returns the dynamic UScriptStruct serving as the FMassSystem wrapper for a USubsystem class that
		 * doesn't have a static FMassSystem_Xxx companion USTRUCT, creating it on first use. The struct derives
		 * from FGenericSystemWrapper and is registered in FMassSystemBitSet. Wrappers are shared by all
		 * FTypeManager instances (FMassSystemBitSet's index space is process-wide) and stay rooted for the
		 * lifetime of the process, so bitset indices referencing them never go stale.
		 * Note: map registration (SystemToSubsystemMap) is handled by the caller (FixUpAndRegisterTraits).
		 */
		UE_API const UScriptStruct* GetOrCreateGenericSystemWrapper(TNotNull<const UClass*> SubsystemClass, FSystemTypeTraits& OutSystemTraits);

		const TMap<TObjectKey<const UScriptStruct>, const UClass*>& GetSystemToSubsystemMap() const;

		/** Find the FMassSystem wrapper struct for a given USubsystem class. Returns nullptr if not found. */
		const UScriptStruct* FindSystemStructForSubsystem(const UClass* SubsystemClass) const;

		/** Find the USubsystem class a FMassSystem wrapper struct stands for. Returns nullptr if not found. */
		const UClass* FindSubsystemForSystemStruct(const UScriptStruct* SystemStruct) const;

		/**
		 * Drops every registered type defined by an unloading package, along with its wrapper mapping and
		 * subsystem bookkeeping. This manager's TypeInvalidation-stage sweep body, driven by the ledger
		 * participant RegisterBuiltInTypes registers; public so tests can drive it directly.
		 */
		UE_API void OnModulePackagesUnloaded(const FModuleUnloadContext& Context);

	private:
		/** Register traits for given type */
		FTypeHandle RegisterTypeInternal(TNotNull<const UStruct*> InType, FTypeInfo&&);
		void FixUpAndRegisterTraits(FTypeHandle TypeHandle, FTypeInfo& TypeInfo);

		FMassEntityManager& OuterEntityManager;

		/** This manager's own unload participant, registered by RegisterBuiltInTypes. */
		FModuleUnloadParticipantHandle InstanceUnloadParticipantHandle;

		/** Mapping of types to their info */
		TMap<FTypeHandle, FTypeInfo> TypeDataMap;

		/** Contains all registered subsystem types. Can be used to filter access to TypeDataMap */
		TSet<FTypeHandle> SubsystemTypes;

		/**
		 * Contains all registered relation types. Like SubsystemTypes, a partition of TypeDataMap kept so the
		 * unload sweep's targeted path can test relation entries' cross-package payload types without walking
		 * every entry.
		 */
		TSet<FTypeHandle> RelationTypes;

		/**
		 * FMassSystem wrapper struct -> subsystem class, for translating FMassSystemBitSet indices back to the
		 * class to fetch. Not derivable from TypeDataMap (which is keyed on the subsystem class), and deliberately
		 * retains a superseded wrapper's entry - see the re-registration note in RegisterTypeInternal. TObjectKey
		 * keys so an entry whose module unloaded can never alias a recycled struct address; the class values are
		 * pruned by OnModulePackagesUnloaded.
		 * The class -> wrapper direction needs no second map: it is TypeDataMap[FTypeHandle(Class)]'s system traits
		 * (see FindSystemStructForSubsystem).
		 */
		TMap<TObjectKey<const UScriptStruct>, const UClass*> SystemToSubsystemMap;

		bool bBuiltInTypesRegistered = false;
	};

	//----------------------------------------------------------------------------
	// INLINES
	//----------------------------------------------------------------------------
	inline bool FTypeHandle::IsValid() const
	{
		// using this strange contraption since TObjectKey doesn't supply a way to check
		// whether it's set, while comparison and construction is trivial.
		// Note: this distinguishes never-set from set - a handle to a type whose module has since unloaded is
		// still "valid" here and resolves null via GetClass/GetScriptStruct
		return TypeKey != TObjectKey<const UStruct>();
	}

	inline const FSystemTypeTraits* FTypeInfo::GetAsSystemTraits() const
	{
		return Traits.TryGet<FSystemTypeTraits>();
	}

	inline const FSharedFragmentTypeTraits* FTypeInfo::GetAsSharedFragmentTraits() const
	{
		return Traits.TryGet<FSharedFragmentTypeTraits>();
	}

	inline const FRelationTypeTraits* FTypeInfo::GetAsRelationTraits() const
	{
		return Traits.TryGet<FRelationTypeTraits>();
	}

	inline const FRelationTypeTraits& FTypeInfo::GetAsRelationTraitsChecked() const
	{
		return Traits.Get<FRelationTypeTraits>();
	}

	inline bool FTypeManager::IsEmpty() const
	{
		return TypeDataMap.IsEmpty();
	}

	inline FTypeManager::FTypeInfoConstIterator FTypeManager::MakeIterator() const
	{
		return FTypeManager::FTypeInfoConstIterator(TypeDataMap);
	}

	inline FTypeManager::FSubsystemTypeConstIterator FTypeManager::MakeSubsystemIterator() const
	{
		return FTypeManager::FSubsystemTypeConstIterator(SubsystemTypes);
	}

	template<CSharedFragment T>
	FTypeHandle FTypeManager::RegisterType()
	{
		return RegisterType(T::StaticStruct(), FSharedFragmentTypeTraits::Make<T>());
	}

	template<CSystem T>
	FTypeHandle FTypeManager::RegisterType()
	{
		if constexpr (std::is_base_of_v<FMassSystem, Clean<T>>)
		{
			static_assert(requires { typename TMassSystemTraits<Clean<T>>::FSubsystemClass; }
				, "The given FMassSystem type is not associated with a subsystem class. Declare the association with UE_DECLARE_MASS_SUBSYSTEM_WRAPPER. See MassSystem.h.");
			using FSubsystemClass = typename TMassSystemTraits<Clean<T>>::FSubsystemClass;
			return RegisterType(FSubsystemClass::StaticClass(), FSystemTypeTraits::Make<FSubsystemClass>());
		}
		else
		{
			return RegisterType(T::StaticClass(), FSystemTypeTraits::Make<T>());
		}
	}

	template<typename T> requires (UE::CDerivedFrom<std::remove_reference_t<T>, USubsystem> && !CSystem<T>)
	FTypeHandle FTypeManager::RegisterType()
	{
		return RegisterType(T::StaticClass(), FSystemTypeTraits::Make<T>());
	}

	inline const FTypeInfo* FTypeManager::GetTypeInfo(FTypeHandle TypeHandle) const
	{
		return TypeDataMap.Find(TypeHandle);
	}

	inline const FTypeInfo* FTypeManager::GetTypeInfo(TObjectKey<const UStruct> TypeKey) const
	{
		return TypeDataMap.Find(FTypeHandle(TypeKey));
	}

	inline const FRelationTypeTraits& FTypeManager::GetRelationTypeChecked(const FTypeHandle RelationHandle) const
	{
		const FTypeInfo* RelationInfo = GetTypeInfo(RelationHandle);
		check(RelationInfo);
		return RelationInfo->GetAsRelationTraitsChecked();
	}

	inline const FRelationTypeTraits& FTypeManager::GetRelationTypeChecked(const TNotNull<const UScriptStruct*> RelationOrElementType) const
	{
		return GetRelationTypeChecked(GetRelationTypeHandle(RelationOrElementType));
	}

	inline FMassEntityManager& FTypeManager::GetEntityManager()
	{
		return OuterEntityManager;
	}

	inline bool FTypeManager::FStaticTypeRegistrationHandle::IsValid() const
	{
		return RegisteredType != TObjectKey<const UStruct>();
	}

	inline FTypeHandle FTypeManager::MakeTypeHandle(TNotNull<const UStruct*> InTypeKey)
	{
		return FTypeHandle(InTypeKey);
	}

	template<CSystem T>
	FTypeManager::FStaticTypeRegistrationHandle FTypeManager::RegisterStaticType()
	{
		if constexpr (std::is_base_of_v<FMassSystem, Clean<T>>)
		{
			static_assert(requires { typename TMassSystemTraits<Clean<T>>::FSubsystemClass; }
				, "The given FMassSystem type is not associated with a subsystem class. Declare the association with UE_DECLARE_MASS_SUBSYSTEM_WRAPPER. See MassSystem.h.");
			using FSubsystemClass = typename TMassSystemTraits<Clean<T>>::FSubsystemClass;
			return RegisterStaticType(FSubsystemClass::StaticClass(), FSystemTypeTraits::Make<FSubsystemClass>());
		}
		else
		{
			return RegisterStaticType(T::StaticClass(), FSystemTypeTraits::Make<T>());
		}
	}

	template<typename T> requires (UE::CDerivedFrom<std::remove_reference_t<T>, USubsystem> && !CSystem<T>)
	FTypeManager::FStaticTypeRegistrationHandle FTypeManager::RegisterStaticType()
	{
		return RegisterStaticType(T::StaticClass(), FSystemTypeTraits::Make<T>());
	}

	template<CSharedFragment T>
	FTypeManager::FStaticTypeRegistrationHandle FTypeManager::RegisterStaticType()
	{
		return RegisterStaticType(T::StaticStruct(), FSharedFragmentTypeTraits::Make<T>());
	}

	inline const TMap<TObjectKey<const UScriptStruct>, const UClass*>& FTypeManager::GetSystemToSubsystemMap() const
	{
		return SystemToSubsystemMap;
	}

	inline const UScriptStruct* FTypeManager::FindSystemStructForSubsystem(const UClass* SubsystemClass) const
	{
		const FTypeInfo* TypeInfo = TypeDataMap.Find(FTypeHandle(TObjectKey<const UStruct>(SubsystemClass)));
		const FSystemTypeTraits* SystemTraits = TypeInfo ? TypeInfo->GetAsSystemTraits() : nullptr;
		return SystemTraits ? SystemTraits->SystemStruct : nullptr;
	}

	inline const UClass* FTypeManager::FindSubsystemForSystemStruct(const UScriptStruct* SystemStruct) const
	{
		return SystemToSubsystemMap.FindRef(SystemStruct);
	}

} // namespace UE::Mass

#undef UE_API
