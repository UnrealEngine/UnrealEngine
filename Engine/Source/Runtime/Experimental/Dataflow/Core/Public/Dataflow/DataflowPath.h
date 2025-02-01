// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataflowPath.generated.h"

USTRUCT()
struct FDataflowPath final
{
	GENERATED_USTRUCT_BODY()

	DATAFLOWCORE_API FDataflowPath() = default;

	DATAFLOWCORE_API explicit FDataflowPath(const FString& InGraph, const FString& InNode, const FString& InInput = TEXT(""), const FString& InOutput = TEXT(""))
		: Graph(InGraph)
		, Node(InNode)
		, Input(InInput)
		, Output(InOutput)
	{}

	DATAFLOWCORE_API const FString& GetGraph() const { return Graph; }
	DATAFLOWCORE_API const FString& GetNode() const { return Node; }
	DATAFLOWCORE_API const FString& GetInput() const { return Input; }
	DATAFLOWCORE_API const FString& GetOutput() const { return Output; }
	DATAFLOWCORE_API void SetGraph(const FString InGraph) { Graph = InGraph; }
	DATAFLOWCORE_API void SetNode(const FString InNode) { Node = InNode; }
	DATAFLOWCORE_API void SetInput(const FString InInput) { Input = InInput; }
	DATAFLOWCORE_API void SetOutput(const FString InOutput) { Output = InOutput; }
	DATAFLOWCORE_API FString ToString() const;
	DATAFLOWCORE_API void DecodePath(const FString InPath);
	DATAFLOWCORE_API bool PathHasInput() const;
	DATAFLOWCORE_API bool PathHasOutput() const;

private:
	FString Graph;
	FString Node;
	FString Input;
	FString Output;
};
