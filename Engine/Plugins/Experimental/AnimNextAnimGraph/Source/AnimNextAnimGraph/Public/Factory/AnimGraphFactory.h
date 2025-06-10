// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Factory/AnimNextFactoryParams.h"

class UAnimNextAnimationGraph;
class UObject;

namespace UE::AnimNext
{
	class FTraitWriter;
	struct IAnimGraphBuilder;
	struct FAnimGraphFactory;
}

namespace UE::AnimNext
{

struct FFactoryParamsInitializerContext
{
	// Get the object used to initialize the params (e.g. AnimSequence for a player)
	const UObject* GetObject() const
	{
		return Object;
	}

	// Access a struct during initialization (for instance to inject an AnimSequence)
	template<typename StructType>
	bool AccessStruct(TFunctionRef<void(StructType&)> InFunction) const
	{
		for (TInstancedStruct<FAnimNextTraitSharedData>& StructData : StructDatas)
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
	friend FAnimGraphFactory;

	TArrayView<TInstancedStruct<FAnimNextTraitSharedData>> StructDatas;
	const UObject* Object = nullptr;
};

// Creates or recycles programmatically-generated graphs
// Uses the hash of the recipe to determine if the graph has been created already.
// If the hash matches one that has already been created but graph has already been GCed it will be re-created as needed.
struct FAnimGraphFactory
{
	// Make a graph from the specified recipe
	// If the object is an UAnimNextAnimationGraph, it will be returned rather than build a new one
	ANIMNEXTANIMGRAPH_API static const UAnimNextAnimationGraph* GetOrBuildGraph(const UObject* InObject, const IAnimGraphBuilder& InBuilder);

	// Make a graph from the specified recipe
	ANIMNEXTANIMGRAPH_API static const UAnimNextAnimationGraph* BuildGraph(const IAnimGraphBuilder& InBuilder);

	// Make the default graph for running a UAnimNextAnimationGraph asset (allowing graphs to blend between each other)
	ANIMNEXTANIMGRAPH_API static const UAnimNextAnimationGraph* GetDefaultGraphHost();

	// Get default params used to build & initialize a graph according to registered object class
	ANIMNEXTANIMGRAPH_API static const FAnimNextFactoryParams& GetDefaultParamsForClass(const UClass* InClass);

	// Get default params used to build & initialize a graph according to registered object class, copying InObject via the registered initializer
	// Effective equivalent of GetDefaultParamsForClass and InitializeDefaultParamsForObject.
	ANIMNEXTANIMGRAPH_API static FAnimNextFactoryParams GetDefaultParamsForObject(const UObject* InObject);

	// Applies default initializer to the params (usually injecting the object pointer) 
	ANIMNEXTANIMGRAPH_API static void InitializeDefaultParamsForObject(const UObject* InObject, FAnimNextFactoryParams& InOutParams);

	// Function used to initialize the object for the factory-generated graph
	using FParamsInitializer = TFunction<void(const FFactoryParamsInitializerContext&)>;

	// Register default params used to build & initialize a graph according to the supplied object class
	ANIMNEXTANIMGRAPH_API static void RegisterDefaultParamsForClass(const UClass* InClass, FAnimNextFactoryParams&& InParams, FParamsInitializer&& InInitializer);

	// Get all registered classes used to generate factory graphs
	ANIMNEXTANIMGRAPH_API static TConstArrayView<UClass*> GetRegisteredClasses();
};

}