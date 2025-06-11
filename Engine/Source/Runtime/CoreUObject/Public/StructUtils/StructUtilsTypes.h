// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <type_traits>
#include "UObject/Class.h"

#define UE_API COREUOBJECT_API

#ifndef WITH_STRUCTUTILS_DEBUG
#define WITH_STRUCTUTILS_DEBUG (!(UE_BUILD_SHIPPING || UE_BUILD_SHIPPING_WITH_EDITOR || UE_BUILD_TEST) && 1)
#endif // WITH_STRUCTUTILS_DEBUG

struct FSharedStruct;
struct FConstSharedStruct;
struct FStructView;
struct FConstStructView;
struct FInstancedStruct;
class FReferenceCollector;
class UUserDefinedStruct;

namespace UE::StructUtils
{
	/**
	 * FArchiveCrc32-based struct hashing functions using object path for UObjects.
	 * i.e., Objects with same name will produce the same hash
	 */
	extern UE_API uint32 GetStructCrc32(const UScriptStruct& ScriptStruct, const uint8* StructMemory, const uint32 CRC = 0);
	extern UE_API uint32 GetStructCrc32(const FStructView& StructView, const uint32 CRC = 0);
	extern UE_API uint32 GetStructCrc32(const FConstStructView& StructView, const uint32 CRC = 0);
	extern UE_API uint32 GetStructCrc32(const FSharedStruct& SharedView, const uint32 CRC = 0);
	extern UE_API uint32 GetStructCrc32(const FConstSharedStruct& SharedView, const uint32 CRC = 0);

	/**
	 * FArchiveCrc32-based struct hashing functions using object key for UObjects.
	 * i.e., Generated hash will be unique per object instance
	 */
	extern UE_API uint32 GetStructInstanceCrc32(const UScriptStruct& ScriptStruct, const uint8* StructMemory, const uint32 CRC = 0);
	extern UE_API uint32 GetStructInstanceCrc32(const FStructView& StructView, const uint32 CRC = 0);
	extern UE_API uint32 GetStructInstanceCrc32(const FConstStructView& StructView, const uint32 CRC = 0);
	extern UE_API uint32 GetStructInstanceCrc32(const FSharedStruct& SharedView, const uint32 CRC = 0);
	extern UE_API uint32 GetStructInstanceCrc32(const FConstSharedStruct& SharedView, const uint32 CRC = 0);

	/** 
	 * CityHash64-based struct hashing functions.
	 * Note that these are relatively slow due to using either UScriptStruct.GetStructTypeHash (if implemented) or
	 * a serialization path. 
	 */
	extern UE_API uint64 GetStructHash64(const UScriptStruct& ScriptStruct, const uint8* StructMemory);
	extern UE_API uint64 GetStructHash64(const FStructView& StructView);
	extern UE_API uint64 GetStructHash64(const FConstStructView& StructView);
	extern UE_API uint64 GetStructHash64(const FSharedStruct& SharedView);
	extern UE_API uint64 GetStructHash64(const FConstSharedStruct& SharedView);

	template <typename T>
	typename TEnableIf<!TIsDerivedFrom<T, UObject>::IsDerived, UScriptStruct*>::Type GetAsUStruct()
	{
		return T::StaticStruct();
	}

	template <typename T>
	typename TEnableIf<TIsDerivedFrom<T, UObject>::IsDerived, UClass*>::Type GetAsUStruct()
	{
		return T::StaticClass();
	}

	template<typename T>
	using EnableIfSharedInstancedOrViewStruct = std::enable_if_t<std::is_same<FStructView, T>::value
		|| std::is_same<FConstStructView, T>::value
		|| std::is_same<FSharedStruct, T>::value
		|| std::is_same<FConstSharedStruct, T>::value
		|| std::is_same<FInstancedStruct, T>::value, T>;

	template<typename T>
	using EnableIfNotSharedInstancedOrViewStruct = std::enable_if_t<!(std::is_same<FStructView, T>::value
		|| std::is_same<FConstStructView, T>::value
		|| std::is_same<FSharedStruct, T>::value
		|| std::is_same<FConstSharedStruct, T>::value
		|| std::is_same<FInstancedStruct, T>::value), T>;
}

/* Predicate useful to find a struct of a specific type in an container */
struct FStructTypeEqualOperator
{
	const UScriptStruct* TypePtr;

	FStructTypeEqualOperator(const UScriptStruct* InTypePtr) : TypePtr(InTypePtr) {}

	template <typename T, UE::StructUtils::EnableIfSharedInstancedOrViewStruct<T>* = nullptr>
	FStructTypeEqualOperator(const T& Struct) : TypePtr(Struct.GetScriptStruct()) {}

	template <typename T, UE::StructUtils::EnableIfSharedInstancedOrViewStruct<T>* = nullptr>
	bool operator()(const T& Struct) const { return Struct.GetScriptStruct() == TypePtr; }
};

struct FScriptStructSortOperator
{
	template <typename T>
	bool operator()(const T& A, const T& B) const
	{
		return (A.GetStructureSize() > B.GetStructureSize())
			|| (A.GetStructureSize() == B.GetStructureSize() && B.GetFName().FastLess(A.GetFName()));
	}
};

struct FStructTypeSortOperator
{
	template <typename T, UE::StructUtils::EnableIfSharedInstancedOrViewStruct<T>* = nullptr>
	bool operator()(const T& A, const T& B) const
	{
		const UScriptStruct* AScriptStruct = A.GetScriptStruct();
		const UScriptStruct* BScriptStruct = B.GetScriptStruct();
		if (!AScriptStruct)
		{
			return true;
		}
		else if (!BScriptStruct)
		{
			return false;
		}
		return FScriptStructSortOperator()(*AScriptStruct, *BScriptStruct);
	}
};

#if WITH_EDITOR
namespace UE::StructUtils::Private
{
	// Private structs used during user defined struct reinstancing.
	struct FStructureToReinstantiateScope
	{
		UE_API explicit FStructureToReinstantiateScope(const UUserDefinedStruct* StructureToReinstantiate);
		UE_API ~FStructureToReinstantiateScope();
	private:
		const UUserDefinedStruct* OldStructureToReinstantiate = nullptr;
	};

	struct FCurrentReinstantiationOuterObjectScope
	{
		UE_API explicit FCurrentReinstantiationOuterObjectScope(UObject* CurrentReinstantiateOuterObject);
		UE_API ~FCurrentReinstantiationOuterObjectScope();
	private:
		UObject* OldCurrentReinstantiateOuterObject = nullptr;
	};

	extern UE_API const UUserDefinedStruct* GetStructureToReinstantiate();
	extern UE_API UObject* GetCurrentReinstantiationOuterObject();
};
#endif // WITH_EDITOR

#undef UE_API
