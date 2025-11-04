// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/DerivedFrom.h"
#include "Containers/Map.h"
#include "Templates/SharedPointerFwd.h"
#include "UObject/ObjectKey.h"

#define UE_API AVALANCHEMATERIAL_API

namespace UE::Ava
{
	class FMaterialBridge;
}

namespace UE::Ava
{

/** Holds all the Material Bridges to use */
class FMaterialBridgeRegistry
{
public:
	UE_API static const FMaterialBridgeRegistry& Get();
	UE_API static FMaterialBridgeRegistry& GetMutable();

	template<typename InMaterialBridgeType, typename... InArgTypes> requires (UE::CDerivedFrom<InMaterialBridgeType, UE::Ava::FMaterialBridge>)
	void Register(InArgTypes&&... InArgs)
	{
		this->RegisterInternal(MakeUnique<InMaterialBridgeType>(InArgs...));
	}

	/** Tries to find the most relevant material bridge for a given object, returning a Null Material Bridge if object is invalid, or if a relevant material bridge was not found. */
	UE_API const FMaterialBridge* GetMaterialBridgeForObject(const UObject* InObject) const;

	/** Tries to find the most relevant material bridge for a given type, returning null if a relevant material bridge was not found. */
	UE_API const FMaterialBridge* GetMaterialBridgeForType(const UStruct* InType) const;

protected:
	UE_API void RegisterInternal(TUniquePtr<UE::Ava::FMaterialBridge>&& InMaterialBridge);

private:
	/** Registered material bridges by their supported type */
	TMap<TObjectKey<UStruct>, TUniquePtr<FMaterialBridge>> RegisteredMaterialBridges;
};

} // UE::Ava

#undef UE_API
