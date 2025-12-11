// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/ValueRuntime/ValueRuntimeRegistry.h"

#include "Algo/BinarySearch.h"

namespace UE::UAF
{
	namespace Private
	{
		static FValueRuntimeRegistry* GValueRuntimeRegistry = nullptr;
	}

	void FValueRuntimeRegistry::Init()
	{
		if (Private::GValueRuntimeRegistry == nullptr)
		{
			Private::GValueRuntimeRegistry = new FValueRuntimeRegistry();
		}
	}

	void FValueRuntimeRegistry::Destroy()
	{
		if (Private::GValueRuntimeRegistry != nullptr)
		{
			delete Private::GValueRuntimeRegistry;
			Private::GValueRuntimeRegistry = nullptr;
		}
	}

	FValueRuntimeRegistry& FValueRuntimeRegistry::Get()
	{
		checkf(Private::GValueRuntimeRegistry != nullptr, TEXT("Attribute Runtime Registry is not instanced. It is only valid to access this while the UAF module is loaded."));
		return *Private::GValueRuntimeRegistry;
	}

	FValueRuntimeRegistry::FValueRuntimeRegistry() = default;

	FAttributeSetMap* FValueRuntimeRegistry::ConstructSetMap(const FAttributeSetMap::FConstructArgs& Args) const
	{
		FReadScopeLock Lock(SetMapInitializerLock);
		if (const SetMapConstructorFun* ConstructorFun = SetMapInitializers.Find(Args.ValueType))
		{
			return (*ConstructorFun)(Args);
		}

		// Value type has not been registered
		return nullptr;
	}

	FAttributeMap* FValueRuntimeRegistry::ConstructMap(UScriptStruct* ValueType, FReallocFun ReallocFun) const
	{
		FReadScopeLock Lock(SetMapInitializerLock);
		if (const MapConstructorFun* ConstructorFun = MapInitializers.Find(ValueType))
		{
			return (*ConstructorFun)(ReallocFun);
		}

		// Value type has not been registered
		return nullptr;
	}

	FAttributeValueTransformerMapPtr FValueRuntimeRegistry::GetTransformerMap() const
	{
		FReadScopeLock Lock(TransformerMapLock);
		return TransformerMap;
	}

	void FValueRuntimeRegistry::RegisterSetMapInitializer(UScriptStruct* ValueType, SetMapConstructorFun Initializer)
	{
		FWriteScopeLock Lock(SetMapInitializerLock);
		SetMapInitializers.Add(ValueType, Initializer);
	}

	void FValueRuntimeRegistry::RegisterMapInitializer(UScriptStruct* ValueType, MapConstructorFun Initializer)
	{
		FWriteScopeLock Lock(MapInitializerLock);
		MapInitializers.Add(ValueType, Initializer);
	}

	bool FValueRuntimeRegistry::RegisterAttributeValueSetMapTransformer(FName TransformerName, UScriptStruct* ValueType, FRawTransformerFunc TransformerFunc)
	{
		FWriteScopeLock Lock(TransformerMapLock);

		// If someone is already holding a reference to our named operators, we cannot mutate
		// When this occurs, we make a copy and swap it, keeping the old one alive until it is no longer needed
		FAttributeValueTransformerMapPtr MutableTransformerMap = TransformerMap;
		if (!MutableTransformerMap || MutableTransformerMap.GetSharedReferenceCount() != 2)
		{
			MutableTransformerMap = MakeShared<typename FAttributeValueTransformerMapPtr::ElementType>();
		}

		const uint32 TransformerNameHash = GetTypeHash(TransformerName);
		FAttributeValueTransformerList* TransformerList = MutableTransformerMap->FindByHash(TransformerNameHash, TransformerName);
		if (TransformerList == nullptr)
		{
			TransformerList = &MutableTransformerMap->AddByHash(TransformerNameHash, TransformerName, FAttributeValueTransformerList(TransformerName));
		}

		if (!TransformerList->AddSetMapTransformer(ValueType, TransformerFunc))
		{
			// We failed to add this transformer
			return false;
		}

		if (TransformerMap != MutableTransformerMap)
		{
			TransformerMap = MutableTransformerMap;
		}

		return true;
	}

	bool FValueRuntimeRegistry::RegisterAttributeValueMapTransformer(FName TransformerName, UScriptStruct* ValueType, FRawTransformerFunc TransformerFunc)
	{
		FWriteScopeLock Lock(TransformerMapLock);

		// If someone is already holding a reference to our named operators, we cannot mutate
		// When this occurs, we make a copy and swap it, keeping the old one alive until it is no longer needed
		FAttributeValueTransformerMapPtr MutableTransformerMap = TransformerMap;
		if (!MutableTransformerMap || MutableTransformerMap.GetSharedReferenceCount() != 2)
		{
			MutableTransformerMap = MakeShared<typename FAttributeValueTransformerMapPtr::ElementType>();
		}

		const uint32 TransformerNameHash = GetTypeHash(TransformerName);
		FAttributeValueTransformerList* TransformerList = MutableTransformerMap->FindByHash(TransformerNameHash, TransformerName);
		if (TransformerList == nullptr)
		{
			TransformerList = &MutableTransformerMap->AddByHash(TransformerNameHash, TransformerName, FAttributeValueTransformerList(TransformerName));
		}

		if (!TransformerList->AddMapTransformer(ValueType, TransformerFunc))
		{
			// We failed to add this transformer
			return false;
		}

		if (TransformerMap != MutableTransformerMap)
		{
			TransformerMap = MutableTransformerMap;
		}

		return true;
	}
}
