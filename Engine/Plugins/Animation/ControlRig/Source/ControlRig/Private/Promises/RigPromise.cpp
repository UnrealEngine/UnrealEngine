// Copyright Epic Games, Inc. All Rights Reserved.

#include "Promises/RigPromise.h"

#if WITH_EDITORONLY_DATA
#include "RigVMModel/RigVMFunctionLibrary.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMModel/RigVMNode.h"

FRigPromiseNodePath::FRigPromiseNodePath(const TConstArrayView<TWeakObjectPtr<UObject>> InCallstack)
{
	Nodes.Reserve(InCallstack.Num());

	for (const TWeakObjectPtr<UObject>& Entry : InCallstack)
	{
		const URigVMNode* const Node = Cast<URigVMNode>(Entry.Get());
		if (!Node)
		{
			continue;
		}

		const URigVMGraph* const OwningGraph = Node->GetGraph();
		if (!OwningGraph || !OwningGraph->IsA<URigVMFunctionLibrary>())
		{
			Nodes.Emplace(Node);
		}
	}
}

const FSoftObjectPath& FRigPromiseNodePath::GetSpawnNode() const
{
	static const FSoftObjectPath NoSpawnNode;

	return Nodes.IsEmpty() ? NoSpawnNode : Nodes.Last();
}
#endif // WITH_EDITORONLY_DATA
