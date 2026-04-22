// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/UnrealType.h"

class FPCGMetadataAttributeBase;
class IPCGAttributeAccessor;

namespace PCG
{
/**
 * Class meant to be used everytime we need to get an array from attributes/accessors.
 * When requesting a type that is the exact same type as the attribute/accessor underlying type, only the view will be set.
 * If the type need to be converted, the other array will be set, and the view will point on this array.
 * When this object gets deleted, the memory will be freed normally.
 */
template <typename T>
class TPCGArrayAccessorWrapper
{
public:
	using ElementType = T;

	TPCGArrayAccessorWrapper() = default;

	TPCGArrayAccessorWrapper(const TPCGArrayAccessorWrapper& Other)
	{
		if (Other.bOwnMemory)
		{
			bOwnMemory = Other.bOwnMemory;
			OwnMemory = Other.OwnMemory;
			View = MakeConstArrayView(OwnMemory);
		}
		else
		{
			View = Other.View;
		}
	}
	
	TPCGArrayAccessorWrapper& operator=(const TPCGArrayAccessorWrapper& Other)
	{
		if (this == &Other)
		{
			// Nothing to do
			return *this;
		}

		if (Other.bOwnMemory)
		{
			bOwnMemory = Other.bOwnMemory;
			OwnMemory = Other.OwnMemory;
			View = MakeConstArrayView(OwnMemory);
		}
		else
		{
			bOwnMemory = false;
			OwnMemory.Reset();
			View = Other.View;
		}

		return *this;
	}
	
	TPCGArrayAccessorWrapper(TPCGArrayAccessorWrapper&& Other)
	{
		if (Other.bOwnMemory)
		{
			bOwnMemory = Other.bOwnMemory;
			OwnMemory = MoveTemp(Other.OwnMemory);
			View = MakeConstArrayView(OwnMemory);
		}
		else
		{
			View = Other.View;
		}

		Other.bOwnMemory = false;
		Other.View = TConstArrayView<T>{};
	}
	
	TPCGArrayAccessorWrapper& operator=(TPCGArrayAccessorWrapper&& Other)
	{
		if (this == &Other)
		{
			// Nothing to do
			return *this;
		}

		if (Other.bOwnMemory)
		{
			bOwnMemory = Other.bOwnMemory;
			OwnMemory = MoveTemp(Other.OwnMemory);
			View = MakeConstArrayView(OwnMemory);
		}
		else
		{
			bOwnMemory = false;
			OwnMemory.Reset();
			View = Other.View;
		}

		Other.bOwnMemory = false;
		Other.View = TConstArrayView<T>{};

		return *this;
	}

	TArrayView<T> AllocateOwnMemory(int32 Num)
	{
		if (Num == 0)
		{
			OwnMemory.Reset();
			bOwnMemory = false;
			View = TConstArrayView<T>{};
			return TArrayView<T>{};
		}
		else
		{
			if constexpr (std::is_trivially_constructible_v<T>)
			{
				OwnMemory.SetNumUninitialized(Num);
			}
			else
			{
				OwnMemory.SetNum(Num);
			}
			
			bOwnMemory = true;
			View = MakeConstArrayView(OwnMemory);
			return MakeArrayView(OwnMemory);
		}
	}

	bool IsOwningMemory() const { return bOwnMemory; }

	/**
	 * Steal the memory owned by this wrapper. Will also reset the view.
	 */
	TArray<T> StealMemory()
	{
		View = TConstArrayView<T>{};
		bOwnMemory = false;
		return MoveTemp(OwnMemory);
	}

	/** Access the view on the array. Point to somewhere in memory or to our own memory. */
	TConstArrayView<T> GetView() const { return View; }

	/** Setup the view. If memory was owned, it'll be freed. */
	void SetupView(TConstArrayView<T> InView)
	{
		View = InView;
		bOwnMemory = false;
		OwnMemory.Reset();
	}

private:
	TConstArrayView<T> View;

	bool bOwnMemory = false;
	TArray<T> OwnMemory;
};

/**
* Typed erased struct to be able to convert an array type to another. when we do not know the underlying type at compile time.
* Need to know how to construct/destruct/copy the underlying type, and what is its element and alignment size.
*/
class FPCGArrayAccessorSetter
{
public:
	FPCGArrayAccessorSetter() = default;
	
	PCG_API FPCGArrayAccessorSetter(const FPCGArrayAccessorSetter& Other);
	PCG_API FPCGArrayAccessorSetter& operator=(const FPCGArrayAccessorSetter& Other);
	PCG_API FPCGArrayAccessorSetter(FPCGArrayAccessorSetter&& Other);
	PCG_API FPCGArrayAccessorSetter& operator=(FPCGArrayAccessorSetter&& Other);

	PCG_API ~FPCGArrayAccessorSetter();
	PCG_API void SetupAndAllocate(int32 Count, const int16 InPCGType);
	PCG_API void Reset();
	
	PCG_API void* GetOwnedMemoryPtr();
	PCG_API bool IsOwningMemory() const;
	PCG_API int16 GetPCGType() const;

	/** Will move our own memory to the Other array helper of a given type. Only works if the type matches perfectly. */
	PCG_API void MoveMemoryTo(FScriptArray& Other, const int16 InPCGType);

private:
	using FConstructFunc = void(*)(void* /*DestPtr*/, int32 /*Count*/);
	using FDestructFunc = void(*)(void* /*DestPtr*/, int32 /*Count*/);
	using FCopyFunc = void(*)(void* /*DestPtr*/, const void* /*SrcPtr*/, int32 /*Count*/);
	
	/** Will move our own memory to the Other array. */
	void MoveMemoryTo(FScriptArray& Other);
	
	/** Will copy our own memory to the Other array. */
	void CopyMemoryTo(FScriptArray& Other) const;

	int16 PCGType = -1;
	int32 ElementSize = -1;
	int32 AlignmentSize = -1;
	FConstructFunc ConstructFunc = nullptr;
	FDestructFunc DestructFunc = nullptr;
	FCopyFunc CopyFunc = nullptr;
	bool bOwnMemory = false;

	FScriptArray OwnMemory;
};

/**
 * Class meant to wrap around a FScriptSetHelper, to manipulate it like a TSet and have type checking.
 * It is not meant to be initialized by the user, but by the generic attributes (hence why only the default ctor is exposed).
 * Since it contains a FScriptSetHelper, which contains a FScriptSet pointer, lifetime is not guaranteed. 
 * Can convert to a TSet, but this operation will do a full copy, so it might be expensive.
 * Note that it is also read-only, so support only const operations.
 */
template <typename T>
class TScriptSetWrapper
{
public:
	// HACK: We need to use a dummy property so the helper can be default constructed.
	// We always verify that the helper is valid before using it, so in theory this is safe.
	// We also don't care for unicity across dlls, since validity is not checking the dummy property, so static inline is fine.
	static inline FSetProperty Dummy{nullptr, NAME_None};
	
	TScriptSetWrapper()
		: Helper(&Dummy, nullptr, FScriptSet::GetScriptLayout(0, 1))
	{}
	
	bool IsValid() const { return Helper.Set != nullptr; }
	
	const FScriptSetHelper* GetHelper() const { return IsValid() ? &Helper : nullptr; }
	
	bool Contains(const T& Value) const
	{
		return IsValid() && Helper.FindElementIndexFromHash(&Value) != INDEX_NONE;
	}
	
	int32 Num() const { return IsValid() ? Helper.Num() : 0;}
	
	TSet<T> Intersection(const TSet<T>& Other) const
	{
		if (!IsValid())
		{
			return {};
		}
		
		TSet<T> Result;
		for (const T& Value : Other)
		{
			if (Helper.FindElementIndexFromHash(&Value) != INDEX_NONE)
			{
				Result.Add(Value);
			}
		}
		
		return Result;
	}
	
	TSet<T> Union(const TSet<T>& Other) const
	{
		if (!IsValid())
		{
			return Other;
		}
		
		TSet<T> Result = Other;
		Result.Reserve(Other.Num() + Num());
		ForEach([&Result](const T& Value) { Result.Add(Value); });
		
		return Result;
	}
	
	explicit operator TSet<T>() const
	{
		return Union(TSet<T>{});
	}
	
	template <typename FuncType>
	void ForEach(FuncType&& Func) const
	{
		if (!IsValid())
		{
			return;
		}
		
		for (FScriptSetHelper::FIterator It = Helper.CreateIterator(); It; ++It)
		{
			Func(*reinterpret_cast<const T*>(Helper.GetElementPtr(It)));
		}
	}
	
private:
	friend FPCGMetadataAttributeBase;
	friend IPCGAttributeAccessor;
	FScriptSetHelper Helper;
};
	
/**
 * Class meant to wrap around a FScriptMapHelper, to manipulate it like a TMap and have type checking.
 * It is not meant to be initialized by the user, but by the generic attributes (hence why only the default ctor is exposed).
 * Since it contains a FScriptMapHelper, which contains a FScriptMap pointer, lifetime is not guaranteed. 
 * Can convert to a TMap, but this operation will do a full copy, so it might be expensive.
 * Note that it is also read-only, so support only const operations.
 */
template <typename KeyType, typename ValueType>
class TScriptMapWrapper
{
public:
	// HACK: We need to use dummy properties so the helper can be default constructed.
	// We always verify that the helper is valid before using it, so in theory this is safe.
	// We also don't care for unicity across dlls, since validity is not checking the dummy property, so static inline is fine.
	static inline FBoolProperty Dummy{nullptr, NAME_None};
	
	TScriptMapWrapper()
		: Helper(&Dummy, &Dummy, nullptr, FScriptMap::GetScriptLayout(0, 1, 0, 1), EMapPropertyFlags::None)
	{}
	
	bool IsValid() const { return Helper.HeapMap != nullptr; }
	
	const FScriptSetHelper* GetHelper() const { return IsValid() ? &Helper : nullptr; }
	
	bool Contains(const KeyType& Key) const
	{
		return IsValid() && Helper.FindMapIndexWithKey(&Key) != INDEX_NONE;
	}
	
	const ValueType* Find(const KeyType& Key) const
	{
		if (!IsValid())
		{
			return nullptr;
		}
		
		const int32 Index = Helper.FindMapIndexWithKey(&Key);
		if (Index == INDEX_NONE)
		{
			return nullptr;
		}
		
		return reinterpret_cast<const ValueType*>(const_cast<FScriptMapHelper&>(Helper).GetValuePtr(Index));
	}
	
	const ValueType& operator[](const KeyType& Key) const
	{
		const ValueType* ValuePtr = Find(Key);
		check(ValuePtr);
		return *ValuePtr;
	}
	
	int32 Num() const { return IsValid() ? Helper.Num() : 0;}
	
	explicit operator TMap<KeyType, ValueType>() const
	{
		if (!IsValid())
		{
			return {};
		}
		
		TMap<KeyType, ValueType> Result;
		Result.Reserve(Helper.Num());
		ForEach([&Result](const KeyType& Key, const ValueType& Value) { Result.Emplace(Key, Value); });
		
		return Result;
	}
	
	template <typename FuncType>
	void ForEach(FuncType&& Func) const
	{
		if (!IsValid())
		{
			return;
		}
		
		for (FScriptMapHelper::FIterator It = Helper.CreateIterator(); It; ++It)
		{
			Func(*reinterpret_cast<const KeyType*>(Helper.GetKeyPtr(It)), *reinterpret_cast<const ValueType*>(Helper.GetValuePtr(It)));
		}
	}
	
private:
	friend FPCGMetadataAttributeBase;
	friend IPCGAttributeAccessor;
	FScriptMapHelper Helper;
};
}
