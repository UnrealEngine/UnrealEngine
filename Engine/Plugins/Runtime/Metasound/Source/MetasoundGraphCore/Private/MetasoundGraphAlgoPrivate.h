// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/SortedMap.h"
#include "MetasoundOperatorInterface.h"
#include "MetasoundVertexData.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

namespace Audio { class FAudioBufferTable; }

namespace Metasound
{
	// Forward Declare
	class IGraph;
	class INode;

	namespace DirectedGraphAlgo
	{
		// ID used to lookup operators.
		using FOperatorID = uintptr_t;

		// Retrieve an operator ID from a node. 
		FOperatorID GetOperatorID(const INode& InNode);
		FOperatorID GetOperatorID(const INode* InNode);

		/** FGraphOoperatorData contains all the objects needed to implement a runtime instance of a MetaSound graph.  */
		struct FGraphOperatorData
		{
			// Represents an input of an operator
			struct FVertexDestination
			{
				FOperatorID OperatorID;
				FVertexName VertexName;
			};

			struct FOperatorInfo
			{
				// The ordinal associated with the operator. Ordinals can be used
				// to determine ordering of operators, but shouldn't be considered
				// as indexes.
				int32 Ordinal;

				TUniquePtr<IOperator> Operator;

				// Vertex Data bound to operator.
				FVertexInterfaceData VertexData;

				// Map where the operators output vertex is the key, and an array of output
				// connections is the value.
				TSortedVertexNameMap<TArray<FVertexDestination>> OutputConnections;
			};

			FGraphOperatorData(const FOperatorSettings& InOperatorSettings);

			FOperatorSettings OperatorSettings;

			// Vertex Data bound to the graph
			FVertexInterfaceData VertexData;
			
			// Map of all operators in graph
			TSortedMap<FOperatorID, FOperatorInfo> OperatorMap;

			// Map with input vertex name as key, and OperatorID of input node as value.
			TSortedVertexNameMap<FOperatorID> InputVertexMap;

			// Map with output vertex name as key, and OperatorID of output node as value.
			TSortedVertexNameMap<FOperatorID> OutputVertexMap;

			// Every vertex holding table-backed audio, deduplicated.
			TArray<FAnyDataReference> AudioTableHolders;

			// Set by every dynamic transform and rebind, and cleared by GatherAudioTableHolders. Static graphs
			// ignore it: they gather once at build and never change.
			bool bAudioTableHoldersDirty = true;
		};

		/** FStaticGraphOperatorData contains FGraphOperatorData plus a static ordering
		 * of nodes. This structure allows the FOpeatorBuilder to more efficiently inform
		 * the FGraphOperator how the operators should order execution tables. 
		 */
		struct FStaticGraphOperatorData : FGraphOperatorData
		{
			using FGraphOperatorData::FGraphOperatorData; // Inherit constructor

			// Order of node execution
			TArray<const INode*> NodeOrder;
		};

		/** The parts of a build that depend only on the graph's connections. */
		struct FGraphTopology
		{
			TArray<const INode*> NodeOrder;

			// Parallel to NodeOrder.
			TArray<TSortedVertexNameMap<TArray<FGraphOperatorData::FVertexDestination>>> OutputConnections;
		};

		// Null if the graph contains a cycle.
		TSharedPtr<const FGraphTopology> MakeGraphTopology(const IGraph& InGraph);

		// Must run after the graph's own vertices are bound, since a host-visible buffer lives there.
		void GatherAudioTableHolders(FGraphOperatorData& InOutOperatorData);

		// Walks the graph audio holders, not every vertex. Rebuilt only after a transform changes
		// membership.
		void DeliverAudioBufferTable(FGraphOperatorData& InOutOperatorData, Audio::FAudioBufferTable* InTable);
	}
}
