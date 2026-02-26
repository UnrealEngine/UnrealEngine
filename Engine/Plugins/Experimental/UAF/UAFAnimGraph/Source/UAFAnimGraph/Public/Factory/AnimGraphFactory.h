// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Factory/AnimNextFactoryParams.h"
#include "Templates/SubScriptStructOf.h"
#include "UAF/UAFAssetData.h"

class IUAFAssetData;
class UUAFAnimGraph;
class UObject;

namespace UE::UAF
{
	class FTraitWriter;
	struct IAnimGraphBuilder;
	struct FAnimGraphFactory;

	namespace AnimGraph
	{
		class FAnimNextAnimGraphModule;
	}
}

namespace UE::UAF
{

struct FFactoryParamsInitializerContext
{
	// Get the asset used to initialize the params (e.g. AnimSequence for a player)
	TConstStructView<FUAFGraphFactoryAsset> GetAssetData() const
	{
		return AssetData;
	}

	// Access a trait's struct during initialization (for instance to inject an AnimSequence)
	template<typename StructType>
	bool AccessTraitStruct(int32 InStackIndex, TFunctionRef<void(StructType&)> InFunction) const
	{
		if (!TraitDescs.IsValidIndex(InStackIndex))
		{
			return false;
		}

		for (FAnimNextSimpleAnimGraphBuilderTraitDesc& StructData : TraitDescs[InStackIndex])
		{
			if (StructData.TraitData.GetScriptStruct() == TBaseStructure<StructType>::Get())
			{
				InFunction(StructData.TraitData.GetMutable<StructType>());
				return true;
			}
		}
		return false;
	}

private:
	friend FAnimGraphFactory;

	TArrayView<TArrayView<FAnimNextSimpleAnimGraphBuilderTraitDesc>> TraitDescs;
	TConstStructView<FUAFGraphFactoryAsset> AssetData;
};

// Creates or recycles programmatically-generated graphs
// Uses the hash of the recipe to determine if the graph has been created already.
// If the hash matches one that has already been created but graph has already been GCed it will be re-created as needed.
struct FAnimGraphFactory
{
	// warning: duplicate functionality with IGraphFactory
	UAFANIMGRAPH_API static const UUAFAnimGraph* GetOrBuildGraph(UE::UAF::FGraphAssetHandleConstView InAsset, const FAnimNextFactoryParams& Params = FAnimNextFactoryParams());

	// Make a graph from the specified recipe
	UAFANIMGRAPH_API static const UUAFAnimGraph* BuildGraph(const IAnimGraphBuilder& InBuilder);

	// Make the default graph for running a UUAFAnimGraph asset (allowing graphs to blend between each other)
	UAFANIMGRAPH_API static const UUAFAnimGraph* GetDefaultGraphHost();

	UAFANIMGRAPH_API static FAnimNextFactoryParams GetDefaultParamsForAsset(FGraphAssetHandleConstView Asset);

	// Applies default initializer to the params (usually injecting the object pointer) 
	UAFANIMGRAPH_API static void InitializeDefaultParamsForAsset(FGraphAssetHandleConstView Asset, FAnimNextFactoryParams& InOutParams);

	template<typename TAssetData>
	using TParamsInitializer = TFunction<void(const TAssetData&, const FFactoryParamsInitializerContext&)>;

	template<typename TAssetData>
	static void RegisterAsset(FAnimNextFactoryParams&& InParams, TParamsInitializer<TAssetData>&& InInitializer = nullptr)
	{
		static_assert(std::is_base_of_v<FUAFGraphFactoryAsset, TAssetData> == true); // TAssetData must derive from FUAFGraphAssetData
		
		RegisterAsset(TAssetData::StaticStruct(), MoveTemp(InParams), [InInitializer](const FFactoryParamsInitializerContext& InContext)
			{
				if (InInitializer.IsSet())
				{
					InInitializer(*InContext.GetAssetData().GetPtr<TAssetData>(), InContext);
				}
			});
	}

	static TConstArrayView<TSoftObjectPtr<UScriptStruct>> GetSupportedAssetDataTypes() { return AllFactoryStructs; };
	
private:
	// Called on module init
	UAFANIMGRAPH_API static void Init();

	// Called on module shutdown to unload everything
	UAFANIMGRAPH_API static void Destroy();

	// Called before engine shutdown to clear internal state while UObjects are still valid
	static void OnPreExit();

	// Function used to initialize the object for the factory-generated graph
	using FParamsInitializer = TFunction<void(const FFactoryParamsInitializerContext&)>;
	
	// Register default params used to build & initialize a graph according to the supplied asset class
	UAFANIMGRAPH_API static void RegisterAsset(const TSubScriptStructOf<FUAFGraphFactoryAsset>& AssetStructType, FAnimNextFactoryParams&& InParams, FParamsInitializer&& InInitializer);

	static const TPair<FAnimNextFactoryParams, FParamsInitializer>* FindGraphParamsForAssetData(FGraphAssetHandleConstView AssetData);
	static TMap<FTopLevelAssetPath, TPair<FAnimNextFactoryParams, FParamsInitializer>> DefaultParamsForObject;

	static TArray<TSoftObjectPtr<UScriptStruct>> AllFactoryStructs;

	friend AnimGraph::FAnimNextAnimGraphModule;
};

}