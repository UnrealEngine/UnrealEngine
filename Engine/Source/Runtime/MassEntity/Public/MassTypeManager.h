// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Class.h"
#include "UObject/ObjectKey.h"
#include "Misc/NotNull.h"
#include "Misc/TVariant.h"
#include "Templates/SharedPointer.h"
#include "MassEntityConcepts.h"
#include "Subsystems/Subsystem.h"
#include "MassExternalSubsystemTraits.h"


struct FMassEntityManager;

namespace UE::Mass
{
	/** Handle for identifying and managing types in the type manager */
	struct FTypeHandle 
	{
		FTypeHandle() = default;

		bool operator==(const FTypeHandle&) const = default;

	private:
		friend struct FTypeManager;
		explicit FTypeHandle(TObjectKey<const UStruct> InTypeKey);

		TObjectKey<const UStruct> TypeKey;
	};

	/** Placeholder to be used when no traits have been specified nor the type is known */
	struct FEmptyTypeTraits
	{
	};

	/** Traits of USubsystem-based types */
	struct FSubsystemTypeTraits
	{
		FSubsystemTypeTraits() = default;

		/** Factory function for creating traits specific to a given subsystem type */
		template <typename T>
		static FSubsystemTypeTraits Make()
		{
			FSubsystemTypeTraits Traits;
			Traits.bGameThreadOnly = TMassExternalSubsystemTraits<T>::GameThreadOnly;
			Traits.bThreadSafeWrite = TMassExternalSubsystemTraits<T>::ThreadSafeWrite;
			return MoveTemp(Traits);
		}

		/** Whether the subsystem must  be run on the Game Thread */
		bool bGameThreadOnly = true;
		/** Whether the subsystem supports thread-safe write operations */
		bool bThreadSafeWrite = false;
	};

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
		using FTypeTraits = TVariant<FEmptyTypeTraits, FSubsystemTypeTraits, FSharedFragmentTypeTraits>;

		FName TypeName;
		FTypeTraits Traits;

		/** Fetches stored data as FSubsystemTypeTraits, if applicable, or null otherwise */
		const FSubsystemTypeTraits* GetAsSystemTraits() const;

		/** Fetches stored data as FSharedFragmentTypeTraits, if applicable, or null otherwise */
		const FSharedFragmentTypeTraits* GetAsSharedFragmentTraits() const;
	};

	struct MASSENTITY_API FTypeManager : TSharedFromThis<FTypeManager>
	{
		explicit FTypeManager(FMassEntityManager& InEntityManager);

		/**
		 * @return whether the type manager instance has any types registered at all.
		 */
		bool IsEmpty() const;

		/** Register traits for given type */
		FTypeHandle RegisterType(TNotNull<const UStruct*> InType, FTypeInfo&&);
		/** Register traits for given type */
		FTypeHandle RegisterType(TNotNull<const UStruct*> InType, FSubsystemTypeTraits&&);
		/** Register traits for given type */
		FTypeHandle RegisterType(TNotNull<const UStruct*> InType, FSharedFragmentTypeTraits&&);

		/** Registration helper for shared fragments */
		template<CSharedFragment T>
		FTypeHandle RegisterType();

		/** Registration helper for subsystems */
		template<typename T> requires TIsDerivedFrom<typename TRemoveReference<T>::Type, USubsystem>::Value
		FTypeHandle RegisterType();

		/**
		 * @return stored traits for the type represented by TypeHandle, or null if the type is unknown
		 */
		const FTypeInfo* GetTypeInfo(FTypeHandle TypeHandle) const;

		/**
		 * @return stored traits for the type represented by TypeKey, or null if the type is unknown
		 */
		const FTypeInfo* GetTypeInfo(TObjectKey<const UStruct> TypeKey) const;

		/** Alias for the iterator type that can be used to iterate all of stored type traits information */
		using FTypeInfoConstIterator = TMap<TObjectKey<const UStruct>, FTypeInfo>::TConstIterator;
		/**
		 * Alias for the iterator type that can be used to iterate over stored subsystem types.
		 * Note that this iterator will only point to types, not type trait data. Contents of this iterator
		 * need to be used with GetTypeInfo to get actual traits data. 
		 */
		using FSubsystemTypeConstIterator = TSet<TObjectKey<const UStruct>>::TConstIterator;

		FTypeInfoConstIterator MakeIterator() const;
		FSubsystemTypeConstIterator MakeSubsystemIterator() const;

	private:
		FMassEntityManager& OuterEntityManager; 

		/** Mapping of types to their info */
		TMap<TObjectKey<const UStruct>, FTypeInfo> TypeDataMap;

		/** Contains all registered subsystem types. Can be used to filter access to TypeDataMap */
		TSet<TObjectKey<const UStruct>> SubsystemTypes; 
	};

	//----------------------------------------------------------------------------
	// INLINES
	//----------------------------------------------------------------------------

	inline const FSubsystemTypeTraits* FTypeInfo::GetAsSystemTraits() const
	{
		return Traits.TryGet<FSubsystemTypeTraits>();
	}

	inline const FSharedFragmentTypeTraits* FTypeInfo::GetAsSharedFragmentTraits() const
	{
		return Traits.TryGet<FSharedFragmentTypeTraits>();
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

	template<typename T>
	requires TIsDerivedFrom<typename TRemoveReference<T>::Type, USubsystem>::Value
	FTypeHandle FTypeManager::RegisterType()
	{
		return RegisterType(T::StaticClass(), FSubsystemTypeTraits::Make<T>());
	}

	inline const FTypeInfo* FTypeManager::GetTypeInfo(FTypeHandle TypeHandle) const
	{
		return GetTypeInfo(TypeHandle.TypeKey);
	}
}
