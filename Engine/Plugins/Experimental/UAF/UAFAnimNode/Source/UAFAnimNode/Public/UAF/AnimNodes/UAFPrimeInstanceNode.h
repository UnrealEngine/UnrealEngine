// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UAF/AnimNodeCore/IUAFAnimNodeDescPrimeInstance.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	/**
	 * Temporary node holding the decisions primed for one node until it is created (see IUAFAnimNodeDescPrimeInstance).
	 * It never joins the graph: the host keeps it while the decision is pending, pushes its scope around the creation that consumes
	 * the decisions, then releases it.
	 */
	class FUAFPrimeInstanceNode : public FUAFAnimNode
	{
	public:
		UE_API FUAFPrimeInstanceNode(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePrimedInstanceDataArray&& InPrimedInstanceData);

		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);

		// Creates NodeDesc with this node's primed instance data in scope, so its descriptors consume it instead of deciding again
		UE_API FUAFAnimNodePtr CreatePrimedInstance(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodeDesc& NodeDesc);

		virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override
		{
			return nullptr;
		}

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	private:
		FUAFAnimNodePrimedInstanceDataArray PrimedInstanceData;
	};
}

#undef UE_API
