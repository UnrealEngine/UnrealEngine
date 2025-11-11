// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigHierarchyTreePersistentStateStore.h"

#include "Editor/Hierarchy/Models/ModularRigHierarchyTreeElement.h"
#include "Editor/Hierarchy/Models/RigHierarchyTreeElement.h"


namespace UE::ControlRigEditor
{
	TAutoConsoleVariable<bool> CVarControlRigHierarchyTreeUsePersistentStateStore(
		TEXT("ControlRig.Editor.EnableRigHierarchyTreePersistentState"),
		false,
		TEXT("When set to true the hierarchy uses stores and recalls its state during an editor session whenever reconstructed."));

	TSharedPtr<FRigHierarchyTreePersistentStateStore> FRigHierarchyTreePersistentStateStore::Instance;

	FRigHierarchyTreePersistentStateStore& FRigHierarchyTreePersistentStateStore::Get()
	{
		if (!Instance.IsValid())
		{
			Instance = MakeShared<FRigHierarchyTreePersistentStateStore>();
		}

		return *Instance;
	}

	bool FRigHierarchyTreePersistentStateStore::IsFeatureEnabled()
	{
		return CVarControlRigHierarchyTreeUsePersistentStateStore.GetValueOnGameThread();
	}
}
