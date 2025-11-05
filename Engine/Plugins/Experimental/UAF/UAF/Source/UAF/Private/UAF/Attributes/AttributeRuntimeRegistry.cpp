// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Attributes/AttributeRuntimeRegistry.h"

#include "Algo/BinarySearch.h"

namespace UE::UAF
{
	namespace Private
	{
		static FAttributeRuntimeRegistry* GAttributeRuntimeRegistry = nullptr;
	}

	void FAttributeRuntimeRegistry::Init()
	{
		if (Private::GAttributeRuntimeRegistry == nullptr)
		{
			Private::GAttributeRuntimeRegistry = new FAttributeRuntimeRegistry();
		}
	}

	void FAttributeRuntimeRegistry::Destroy()
	{
		if (Private::GAttributeRuntimeRegistry != nullptr)
		{
			delete Private::GAttributeRuntimeRegistry;
			Private::GAttributeRuntimeRegistry = nullptr;
		}
	}

	FAttributeRuntimeRegistry& FAttributeRuntimeRegistry::Get()
	{
		checkf(Private::GAttributeRuntimeRegistry != nullptr, TEXT("Attribute Runtime Registry is not instanced. It is only valid to access this while the UAF module is loaded."));
		return *Private::GAttributeRuntimeRegistry;
	}

	FAttributeRuntimeRegistry::FAttributeRuntimeRegistry() = default;

	FAttributeSetMap* FAttributeRuntimeRegistry::ConstructSetMap(const FAttributeSetMap::FConstructArgs& Args) const
	{
		FReadScopeLock Lock(SetMapInitializerLock);
		if (const SetMapConstructorFun* ConstructorFun = SetMapInitializers.Find(Args.ValueType))
		{
			return (*ConstructorFun)(Args);
		}

		// Value type has not been registered
		return nullptr;
	}

	FAttributeMap* FAttributeRuntimeRegistry::ConstructMap(UScriptStruct* ValueType, FReallocFun ReallocFun) const
	{
		FReadScopeLock Lock(SetMapInitializerLock);
		if (const MapConstructorFun* ConstructorFun = MapInitializers.Find(ValueType))
		{
			return (*ConstructorFun)(ReallocFun);
		}

		// Value type has not been registered
		return nullptr;
	}

	FAttributeValueTransformerMapPtr FAttributeRuntimeRegistry::GetTransformerMap() const
	{
		FReadScopeLock Lock(TransformerMapLock);
		return TransformerMap;
	}

	void FAttributeRuntimeRegistry::RegisterSetMapInitializer(UScriptStruct* ValueType, SetMapConstructorFun Initializer)
	{
		FWriteScopeLock Lock(SetMapInitializerLock);
		SetMapInitializers.Add(ValueType, Initializer);
	}

	void FAttributeRuntimeRegistry::RegisterMapInitializer(UScriptStruct* ValueType, MapConstructorFun Initializer)
	{
		FWriteScopeLock Lock(MapInitializerLock);
		MapInitializers.Add(ValueType, Initializer);
	}

	bool FAttributeRuntimeRegistry::RegisterAttributeValueSetMapTransformer(FName TransformerName, UScriptStruct* ValueType, FRawTransformerFunc TransformerFunc)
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

	bool FAttributeRuntimeRegistry::RegisterAttributeValueMapTransformer(FName TransformerName, UScriptStruct* ValueType, FRawTransformerFunc TransformerFunc)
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
