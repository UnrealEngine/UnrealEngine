// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Math/Box.h"
#include "Misc/Guid.h"
#include "UObject/SoftObjectPath.h"
#include "EntityStreamingFwd.h"

class UEntityStreamingAssetUserData;

#if WITH_EDITOR
/**
 * Scene Graph Compiler
 * 
 * The process involves a compiler pipeline with three main phases with sub-steps
 *:
 *	- Front End:
 *		- Graph Parser:
 *			Load entities and builds an Intermediate Graph Tree (IGT), which is a generic representation of the tree
 *			for streaming, where each node represents a streaming unit which can contain one or more entities.
 *
 *		- Static Analyser:
 *			Analyse the IGT and perform consistency checks, which can result in warnings and fatal errors.
 * 
 *		- Dynamic Analyser:
 *			Once the IGT is consistent, this step will perform various checks to make sure that the data conforms to
 *			streaming standards. Checks done here will not fail the compile process, as they will be fixed up temporarily
 *			and reported, until the users fixes the data.
 *
 *		- Optimizer:
 *			This step takes the conformed IGT and perform various implementation-agnostic optimizations to the content,
 *			such as packaging several nodes together, packing into cells, etc.
 * 
 *  - Back End:
 *		- Optimizer:
 *			This step takes the conformed and optimized IGT as input and will perform various implementation-specific 
 *			optimizations to the content, such as better packaging for the target streaming implementation, etc.
 *
 *		- Packager:
 *			This step will generate the list of packages to generate for streaming.
 *
 *		- Linker:
 *			This step writes the packages to disk if required (cooking) and completly skipped if not (PIE).
 */
class FGraphCompiler
{
public:
	struct FCellNode
	{
		FGuid Guid;
		FBox Bounds;
		bool bIsSpatial;
		double StreamingDistance;

		struct FEntity
		{
			FName Package;
			FSoftObjectPath Path;
			TArray<FTopLevelAssetPath> Assets;
			double StreamingDistance;
		};

		/**
		 * The set of root entities for this cell.
		 */
		TArray<FEntity> Entities;

		/**
		 * The set of inner entities for this cell.
		 */
		TArray<FEntity> InnerEntities;

		/**
		 * The set of assets that needs to be loaded prior to load the cell.
		 */
		TArray<FTopLevelAssetPath> Assets;

		/** 
		 * Dependant cells can't be loaded until this cell is fully loaded.
		 * Also, this cell can't be unloaded until all dependant cells are unloaded.
		 */
		TArray<int32> Dependents;

		/**
		 * This node can't be loaded until all its prerequisite nodes are loaded.
		 */
		TArray<int32> Prerequisites;
	};

	using FIntermediateGraphTree = TArray<FCellNode>;

	struct FIGTParserProfile
	{
		using TNodeType = int32;

		FIGTParserProfile(FGraphCompiler::FIntermediateGraphTree& InIGT)
			: IGT(InIGT)
		{}

		int32 GetNumChildren(int32 InNodeIndex)
		{
			return IGT[InNodeIndex].Dependents.Num();
		}

		int32 GetChild(int32 InNodeIndex, int32 InChildNodeIndex)
		{
			return IGT[InNodeIndex].Dependents[InChildNodeIndex];
		}
	
		FGraphCompiler::FIntermediateGraphTree& IGT;
	};

	class IProcessor
	{
	public:
		virtual ~IProcessor() = default;

		virtual bool Execute(const FGraphCompiler& InCompiler, FIntermediateGraphTree& InOutIGT) = 0;
	};

	class ILinker
	{
	public:
		virtual UEntityStreamingAssetUserData* Link(const FIntermediateGraphTree& InIGT, EStreamingGenerationType InType) = 0;
	};

	struct FParams
	{
		EStreamingGenerationType Type;
		TArray<IProcessor*> Processors;
	};
	
	FGraphCompiler(FTopLevelAssetPath InWorld, const FParams& InParams);

	bool Compile();

	const FIntermediateGraphTree& GetIntermediateGraphTree();

	TUniquePtr<FArchive> CreateLogFileArchive(const FString& LogName, const FString& LogExtension) const;

private:
	struct FEntityDesc
	{
		FName EntityPackage;
		FSoftObjectPath EntityPath;
		int32 ParentDescIndex;
		TArray<int32> ChildDescIndices;
		TArray<int32> EntityReferences;
		TArray<FTopLevelAssetPath> Assets;
		FTransform LocalTransform;
		TOptional<FBox> LocalBounds;
		TOptional<EEntityStreamingPolicy> EntityStreamingPolicy;
		TOptional<EChildrenStreamingPolicy> ChildrenStreamingPolicy;
		TOptional<double> StreamingDistance;
	};

	struct FNodeState
	{
		const int32 EntityDescIndex;
		const int32 EntityNodeIndex;
		const FTransform ParentGlobalTransform;
		const EEntityStreamingPolicy EntityStreamingPolicy;
		const EChildrenStreamingPolicy ChildrenStreamingPolicy;
		const double StreamingDistance;
		const bool bIsContainerNode;
	};

	class FFrontEnd
	{
	public:
		bool ParseGraph(FTopLevelAssetPath InWorld, const FParams& InParams);

		FIntermediateGraphTree GetIntermediateGraphTree();

	private:
		int32 ParseEntity(verse::entity* InEntity, int32 InParentDescIndex);
	
		void GenerateNodes(UWorld* InWorld);
		void GenerateNodesInternal(const FNodeState& InParentState);

		TArray<int32> EntityContainerDescs;

		TMap<const verse::entity*, int32> EntityIndexMap;
		TMap<int32, TArray<const verse::entity*>> EntityReferencesUnresolvedMap;

		TChunkedArray<FEntityDesc> EntityDescs;
		TChunkedArray<FCellNode> CellNodes;
	};

	FDateTime Timestamp;
	FTopLevelAssetPath World;
	const FParams Params;

	FIntermediateGraphTree IGT;
};
#endif // WITH_EDITOR
