// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Misc/Guid.h"
#include "Templates/Function.h"

#define UE_API METASOUNDFRONTEND_API

// Forward declarations
struct FMetaSoundFrontendDocumentBuilder;

namespace Metasound::Frontend
{
	// Forward declare.
	class IInputController;
	class IOutputController;
	class INodeController;

	class FGraphLinter
	{
	public:
		using FDepthFirstVisitFunction = TFunctionRef<TSet<FGuid> (const INodeController&)>;


		/** Returns true if connecting the given output node and input node will
		 * cause a loop in the graph. Returns false otherwise. */
		static UE_INTERNAL UE_API bool DoesConnectionCauseLoop(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InOutputNodeID, const FGuid& InInputNodeID, const FGuid* InPageID = nullptr);

		UE_DEPRECATED(5.9, "Moved to be internal and run through internal validation utilizing the Builder API")
		static UE_API bool DoesConnectionCauseLoop(const IInputController& InInputController, const IOutputController& InOutputController);

		/** Returns true if the FromNode can reach the ToNode by traversing the
		 * graph in the forward direction. */
		static UE_INTERNAL UE_API bool IsReachableDownstream(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InFromNodeID, const FGuid& InToNodeID, const FGuid* InPageID = nullptr);

		UE_DEPRECATED(5.9, "Moved to be internal and run through internal validation utilizing the Builder API")
		static UE_API bool IsReachableDownstream(const INodeController& InFromNode, const INodeController& InToNode);

		/** Returns true if the FromNode can reach the ToNode by traversing the
		 * graph backwards (aka by traversing the transpose graph). */
		static UE_INTERNAL UE_API bool IsReachableUpstream(const FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InFromNodeID, const FGuid& InToNodeID, const FGuid* InPageID = nullptr);

		UE_DEPRECATED(5.9, "Moved to be internal and run through internal validation utilizing the Builder API")
		/** Returns true if the FromNode can reach the ToNode by traversing the graph backwards
		 * (aka by traversing the transpose graph). */
		static UE_API bool IsReachableUpstream(const INodeController& InFromNode, const INodeController& InToNode);

		UE_DEPRECATED(5.9, "No longer supported and executed internal to validation system")
		/** Visits nodes using depth first traversals. */
		static UE_API void DepthFirstTraversal(const INodeController& Node, FDepthFirstVisitFunction Visit);
	};
} // namespace Metasound::Frontend

#undef UE_API
