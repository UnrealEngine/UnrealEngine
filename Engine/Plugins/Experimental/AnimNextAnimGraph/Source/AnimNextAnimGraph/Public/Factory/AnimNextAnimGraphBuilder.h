// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "AnimNextAnimGraphBuilder.generated.h"

class UAnimNextAnimationGraph;

namespace UE::AnimNext
{
	struct FAnimGraphFactory;
	class FTraitWriter;
	struct IAnimGraphBuilder;
	struct FAnimGraphBuilderContext;
}

namespace UE::AnimNext
{

// A method for making a graph in FAnimGraphFactory procedurally
struct IAnimGraphBuilder
{
	virtual ~IAnimGraphBuilder() = default;

private:
	friend FAnimGraphFactory;

	// Primary entry point for factory method for procedurally generating graphs
	// Fills the supplied context used to generate the graph
	// @return true if the graph factory context was written successfully, false otherwise
	virtual bool Build(FAnimGraphBuilderContext& InContext) const { return false; };

	// Get a uniquely-identifying key that we use to avoid rebuilding graphs
	ANIMNEXTANIMGRAPH_API virtual uint64 GetKey() const;
};

}

// Base struct for procedural graph methods that need to persist or be referenced in data
USTRUCT()
struct FAnimNextAnimGraphBuilder
#if CPP
	: public UE::AnimNext::IAnimGraphBuilder
#endif
{
	GENERATED_BODY()

protected:
	// Invalidate the key if the method's params change, it will be lazily recalculated
	void InvalidateKey()
	{
		CachedKey = 0;
	}
	
	// Recalculates the key - called lazily when the key is retrieved
	virtual uint64 RecalculateKey() const { return 0; }

	// IAnimGraphBuilder interface
	ANIMNEXTANIMGRAPH_API virtual uint64 GetKey() const override;

private:
	// Cached key based on serialized properties
	mutable uint64 CachedKey = 0;
};