// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Factory/UAFSystemFactoryParams.h"

#define UE_API UAF_API

class UAnimNextModule;
class UObject;
struct FUAFAssetInstanceComponent;

namespace UE::UAF
{
	struct ISystemBuilder;
	struct FSystemFactory;
	class FAnimNextModuleImpl;
}

namespace UE::UAF
{

struct FSystemFactoryParamsInitializerContext
{
	// Get the object used to initialize the params (e.g. AnimSequence for a player)
	const UObject* GetObject() const
	{
		return Object;
	}

	// Access a component struct during initialization
	template<typename StructType>
	bool AccessComponentStruct(TFunctionRef<void(StructType&)> InFunction) const
	{
		for (TInstancedStruct<FUAFAssetInstanceComponent>& StructData : ComponentStructs)
		{
			if (StructData.GetScriptStruct() == TBaseStructure<StructType>::Get())
			{
				InFunction(StructData.GetMutable<StructType>());
				return true;
			}
		}
		return false;
	}

	// Access a variables struct during initialization
	template<typename StructType>
	bool AccessVariablesStruct(TFunctionRef<void(StructType&)> InFunction) const
	{
		for (FInstancedStruct& StructData : VariablesStructs)
		{
			if (StructData.GetScriptStruct() == TBaseStructure<StructType>::Get())
			{
				InFunction(StructData.GetMutable<StructType>());
				return true;
			}
		}
		return false;
	}

private:
	friend FSystemFactory;

	TArrayView<TInstancedStruct<FUAFAssetInstanceComponent>> ComponentStructs;
	TArrayView<FInstancedStruct> VariablesStructs;
	const UObject* Object = nullptr;
};

// Creates or recycles programmatically-generated systems
// Uses the hash of the recipe to determine if the system has been created already.
// If the hash matches one that has already been created but the system has already been GCed it will be re-created as needed.
struct FSystemFactory
{
	// Make a system from the specified recipe
	UE_API static const UAnimNextModule* BuildSystem(const ISystemBuilder& InBuilder);

	// Get default params used to build & initialize a system according to registered object class
	UE_API static const FUAFSystemFactoryParams& GetDefaultParamsForClass(const UClass* InClass);

	// Get default params used to build & initialize a system according to registered object class, copying InObject via the registered initializer
	// Effective equivalent of GetDefaultParamsForClass and InitializeDefaultParamsForObject.
	UE_API static FUAFSystemFactoryParams GetDefaultParamsForObject(const UObject* InObject);

	// Function used to initialize the object for the factory-generated system
	using FParamsInitializer = TFunction<void(const FSystemFactoryParamsInitializerContext&)>;

	// Register default params used to build & initialize a system according to the supplied object class
	UE_API static void RegisterDefaultParamsForClass(const UClass* InClass, FUAFSystemFactoryParams&& InParams, FParamsInitializer&& InInitializer);

	// Get all registered classes used to generate factory systems
	UE_API static TConstArrayView<UClass*> GetRegisteredClasses();

private:
	friend FAnimNextModuleImpl;

	// Called on module init
	UE_API static void Init();

	// Called on module shutdown to unload everything
	UE_API static void Destroy();

	// Called before engine shutdown to clear internal state while UObjects are still valid
	static void OnPreExit();
};

}

#undef UE_API