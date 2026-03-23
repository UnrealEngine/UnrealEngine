// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/UnrealType.h"

class FPCGMetadataAttributeGeneric;
class IPCGAttributeAccessor;

namespace PCG
{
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
	friend FPCGMetadataAttributeGeneric;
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
	friend FPCGMetadataAttributeGeneric;
	friend IPCGAttributeAccessor;
	FScriptMapHelper Helper;
};
}
