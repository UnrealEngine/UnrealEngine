// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/TimerHandle.h"
#include "Templates/SharedPointer.h"
#include "UObject/ScriptInterface.h"
#include "UObject/WeakInterfacePtr.h"
#include "UObject/WeakObjectPtr.h"

class IRigVMAssetInterface;
class UClass;
class URigVMEdGraphNode;
class URigVMGraph;
enum class ERigVMGraphNotifType : uint8;

namespace UE::RigVMEditor
{
	/** Template to track existence of Rig VM Ed Graph Nodes for nodes of a specific Rig VM Node type in editor. */
	class FRigVMEdGraphNodeRegistry
		: public TSharedFromThis<FRigVMEdGraphNodeRegistry>
	{
		// Allow MakeShared with private constructor
		friend class SharedPointerInternals::TIntrusiveReferenceController<FRigVMEdGraphNodeRegistry, ESPMode::ThreadSafe>;

	public:
		FRigVMEdGraphNodeRegistry() = default;
		
		/** 
		 * Creates a registry instance. 
		 * Note, The registry will be destroyed when the all references are released.
		 *
		 * @param InRigVMAssetInterface			The Rig VM Asset Interface for which this registry is constructed 
		 * @param InRigVMNodeClass				The Rig VM Node Class for which Ed Graph nodes are held
		 * 
		 * @return								The registry instance
		 */
		static TSharedRef<FRigVMEdGraphNodeRegistry> GetOrCreateRegistry(const TScriptInterface<IRigVMAssetInterface>& InRigVMAssetInterface, UClass* InRigVMNodeClass);

		/** Returns the currently registered ed graph nodes which correspond to the node type */
		const TArray<TWeakObjectPtr<URigVMEdGraphNode>>& GetWeakEdGrapNodes() const { return WeakEdGraphNodes; }

		/** Delegate broadcasted when the registry was updated, raised one tick after changes occured */
		FSimpleMulticastDelegate OnPostRegistryUpdated;

	private:
		/** Private constructor, hidden on purpose. Use GetOrCreateRegistry to create instances. */
		FRigVMEdGraphNodeRegistry(const TScriptInterface<IRigVMAssetInterface>& InRigVMAssetInterface, UClass* InRigVMNodeClass);

		/** Initializes the registry */
		void Initialize();

		/** Updates the registry from existing nodes */
		void Update();

		/** Called after a graph was modified */
		void PostGraphModified(ERigVMGraphNotifType InNotifType, URigVMGraph* InGraph, UObject* InSubject);

		/** Requests to Update the registry */
		void RequestUpdate();

		/** The currently registered nodes */
		TArray<TWeakObjectPtr<URigVMEdGraphNode>> WeakEdGraphNodes;

		/** The asset interface this registry refers to */
		TWeakInterfacePtr<IRigVMAssetInterface> WeakAssetInterface;

		/** The Rig VM Node type that is tracked in this registry */
		UClass* RigVMNodeClass = nullptr;

		/** Timer handle to notify when the registry was fully updated */
		FTimerHandle RequestUpdateTimerHandle;

		/** Map of registry IDs with their unique registry, useful to reuse registries of same type and asset */
		static TMap<FName, TWeakPtr<FRigVMEdGraphNodeRegistry>> TypeIDToRegistryMap;
	};
}
