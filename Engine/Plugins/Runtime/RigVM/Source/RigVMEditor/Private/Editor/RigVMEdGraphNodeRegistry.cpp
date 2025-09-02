// Copyright Epic Games, Inc. All Rights Reserved.

#include "Editor/RigVMEdGraphNodeRegistry.h"

#include "EdGraph/RigVMEdGraph.h"
#include "Editor.h"
#include "RigVMAsset.h"
#include "RigVMModel/RigVMNode.h"

namespace UE::RigVMEditor
{
	TMap<FName, TWeakPtr<FRigVMEdGraphNodeRegistry>> FRigVMEdGraphNodeRegistry::TypeIDToRegistryMap;

	TSharedRef<FRigVMEdGraphNodeRegistry> FRigVMEdGraphNodeRegistry::GetOrCreateRegistry(const TScriptInterface<IRigVMAssetInterface>& InRigVMAssetInterface, UClass* InRigVMNodeClass)
	{		
		if (!ensureMsgf(InRigVMNodeClass->IsChildOf(URigVMNode::StaticClass()), TEXT("Node class is not a RigVMNode type, creating empty Rig VM Node Registry")) ||
			!ensureMsgf(InRigVMAssetInterface, TEXT("Rig VM Asset Interface is invalid, creating empty Rig VM Node Registry")))
		{
			return MakeShared<FRigVMEdGraphNodeRegistry>();
		}

		// Lazily cleanup existing registries
		for (auto It = TypeIDToRegistryMap.CreateIterator(); It; ++It)
		{
			if (!(*It).Value.IsValid())
			{
				It.RemoveCurrent();
			}
		}

		// Reuse registries where possible
		const FName TypeID = *(InRigVMNodeClass->GetFName().ToString() + TEXT("_") + InRigVMAssetInterface->GetObject()->GetFName().ToString());

		const TWeakPtr<FRigVMEdGraphNodeRegistry>* InstancePtr = TypeIDToRegistryMap.Find(TypeID);
		if (InstancePtr && InstancePtr->IsValid())
		{
			return (*InstancePtr).Pin().ToSharedRef();
		}
		else
		{
			const TSharedRef<FRigVMEdGraphNodeRegistry> NewRegistry = MakeShared<FRigVMEdGraphNodeRegistry>(InRigVMAssetInterface, InRigVMNodeClass);
			NewRegistry->Initialize();
			NewRegistry->Update();

			TypeIDToRegistryMap.Add(TypeID, NewRegistry);

			return NewRegistry;
		}
	}

	FRigVMEdGraphNodeRegistry::FRigVMEdGraphNodeRegistry(const TScriptInterface<IRigVMAssetInterface>& InRigVMAssetInterface, UClass* InRigVMNodeClass)
		: WeakAssetInterface(InRigVMAssetInterface)
		, RigVMNodeClass(InRigVMNodeClass)
	{}

	void FRigVMEdGraphNodeRegistry::Initialize()
	{
		FRigVMClient* ClientPtr = WeakAssetInterface.IsValid() ? WeakAssetInterface->GetRigVMClient() : nullptr;
		if (!ensureMsgf(WeakAssetInterface.IsValid() && ClientPtr, TEXT("Cannot update Rig VM Node Registry, Rig VM Asset Interface or Client is invalid")))
		{
			return;
		}

		ClientPtr->GetPostGraphModified().AddSP(this, &FRigVMEdGraphNodeRegistry::PostGraphModified);
	}

	void FRigVMEdGraphNodeRegistry::Update()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FRigVMEdGraphNodeRegistry::Update);

		WeakEdGraphNodes.Reset();

		TArray<UEdGraph*> EdGraphs;
		WeakAssetInterface->GetAllEdGraphs(EdGraphs);

		for (UEdGraph* Graph : EdGraphs)
		{
			if (URigVMEdGraph* RigVMEdGraph = Cast<URigVMEdGraph>(Graph))
			{
				TArray<URigVMEdGraphNode*> EdGraphNodes;
				RigVMEdGraph->GetNodesOfClass<URigVMEdGraphNode>(EdGraphNodes);

				for (URigVMEdGraphNode* EdGraphNode : EdGraphNodes)
				{
					if (EdGraphNode->GetModelNode() &&
						EdGraphNode->GetModelNode()->GetClass() == RigVMNodeClass)
					{
						WeakEdGraphNodes.Add(EdGraphNode);
					}
				}
			}
		}

		OnPostRegistryUpdated.Broadcast();
	}

	void FRigVMEdGraphNodeRegistry::PostGraphModified(ERigVMGraphNotifType InNotifType, URigVMGraph* InGraph, UObject* InSubject)
	{
		if (InNotifType == ERigVMGraphNotifType::NodeAdded ||
			InNotifType == ERigVMGraphNotifType::NodeRemoved)
		{
			RequestUpdate();
		}
	}

	void FRigVMEdGraphNodeRegistry::RequestUpdate()
	{
		if (!RequestUpdateTimerHandle.IsValid())
		{
			RequestUpdateTimerHandle = GEditor->GetTimerManager()->SetTimerForNextTick(
				[WeakThis = AsWeak(), this]()
				{
					if (WeakThis.IsValid())
					{
						Update();

						RequestUpdateTimerHandle.Invalidate();
					}
				});
		}
	}
}
