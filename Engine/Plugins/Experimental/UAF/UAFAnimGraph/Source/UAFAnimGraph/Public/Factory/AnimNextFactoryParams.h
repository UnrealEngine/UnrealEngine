// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNextAnimGraphBuilder.h"
#include "InstanceTask.h"
#include "InstanceTaskContext.h"
#include "AnimNextSimpleAnimGraphBuilder.h"
#include "UAFAssetInstanceComponent.h"
#include "TraitCore/TraitSharedData.h"
#include "AnimNextFactoryParams.generated.h"

class UUAFAnimGraph;
class UAnimNextAnimGraphSettings;
class UUAFRigVMAsset;
struct FAnimNextFactoryParams;
struct FAnimNextGraphInstanceTaskInstanceData;
struct FAnimNextGraphInstance;

namespace UE::UAF
{
	struct FAnimGraphFactory;
}

namespace UE::UAF::Editor
{
	class FAnimNextFactoryParamsDetails;
};

// Set of parameters that describe a way of generating & initializing an animation graph
// TODO: To add an internal trait, use AddInternalTrait.
// TODO: Interface to map public interface to internal traits 
USTRUCT(BlueprintType)
struct FAnimNextFactoryParams
{
	GENERATED_BODY()

	FAnimNextFactoryParams() = default;

	// Whether these params are valid for application
	bool IsValid() const
	{
		return Builder.IsValid();
	}
	
	// Push a trait struct onto the specified stack in the graph builder, initialized to the struct's defaults.
	// The trait struct forms part of the created instance's 'public interface' if InMapping is 'All'.
	// If a trait already exists of this type then its values be overriden
	// Returns self for chaining.
	template<typename StructType>
	FAnimNextFactoryParams& AddTraitStruct(UE::UAF::ETraitVariableMapping InMapping, int32 InStackIndex)
	{
		TInstancedStruct<FAnimNextTraitSharedData> InstancedStruct;
		InstancedStruct.InitializeAsScriptStruct(TBaseStructure<StructType>::Get());
		Builder.AddTraitInstancedStruct(InStackIndex, InMapping, MoveTemp(InstancedStruct));
		return *this;
	}

	// Push a trait struct onto the specified stack in the graph builder, initialized to the supplied value
	// The trait struct forms part of the created instance's 'public interface' if InMapping is 'All'.
	// If a trait already exists of this type then its values be overriden
	// Returns self for chaining.
	template<typename StructType>
	FAnimNextFactoryParams& AddTrait(UE::UAF::ETraitVariableMapping InMapping, int32 InStackIndex, const StructType& InValue)
	{
		Builder.AddTraitStructView(InStackIndex, InMapping, InValue);
		return *this;
	}

	// Add a link between the output of the specified stack and the input stack's child
	// Returns self for chaining.
	FAnimNextFactoryParams& AddLink(int32 InOutputStackIndex, int32 InInputStackIndex, int32 InInputTraitIndex, FName InInputChildName)
	{
		Builder.AddLink(InOutputStackIndex, InInputStackIndex, InInputTraitIndex, InInputChildName);
		return *this;
	}

	// Add a variable struct
	template<typename StructType>
	FAnimNextFactoryParams& AddVariableStruct()
	{
		Builder.AddVariableStruct(TBaseStructure<StructType>::Get());
		return *this;
	}

	// Add a variable mapping between a public variable and a specific trait's latent property
	FAnimNextFactoryParams& AddVariableMapping(FAnimNextVariableReference InVariable, int32 InInputStackIndex, int32 InInputTraitIndex, FName InInputPropertyName)
	{
		Builder.AddVariableMapping(InVariable, InInputStackIndex, InInputTraitIndex, InInputPropertyName);
		return *this;
	}

	// Add a variable mapping between a public variable and all trait latent properties of the specified name
	FAnimNextFactoryParams& AddVariableMappingToAll(FAnimNextVariableReference InVariable, FName InInputPropertyName)
	{
		Builder.AddVariableMappingToAll(InVariable, InInputPropertyName);
		return *this;
	}

	// Add a component
	template<typename ComponentType>
	FAnimNextFactoryParams& AddComponent()
	{
		static_assert(std::is_base_of_v<FUAFAssetInstanceComponent,  ComponentType>, "Components must derive from FUAFAssetInstanceComponent");
		Builder.AddComponentStruct(TBaseStructure<ComponentType>::Get());
		return *this;
	}

	// Get the builder that these params hold
	const UE::UAF::IAnimGraphBuilder& GetBuilder() const
	{
		return Builder;
	}

	// Add an initialize task used to set up an instance when these params are applied
	FAnimNextFactoryParams& AddInitializeTask(UE::UAF::FInstanceTask&& InTask)
	{
		InitializeTasks.Add(MoveTemp(InTask));
		return *this;
	}

	// Apply these params to the supplied instance.
	UAFANIMGRAPH_API void InitializeInstance(FUAFAssetInstance& InInstance) const;

	// Clear these parameters back to empty
	UAFANIMGRAPH_API void Reset();

private:
	friend UE::UAF::FAnimGraphFactory;
	friend UE::UAF::Editor::FAnimNextFactoryParamsDetails;
	friend FAnimNextGraphInstanceTaskInstanceData;	// For old data upgrade

	// Method used to create a graph
	UPROPERTY(EditAnywhere, Category = Parameters)
	FAnimNextSimpleAnimGraphBuilder Builder;

	// Tasks to run on the factory-generated graph instance via InitializeInstance, used for initial setup of variables etc.
	TArray<UE::UAF::FInstanceTask> InitializeTasks;
};
