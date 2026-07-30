// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigHierarchyTreePersistentState.h"

#include "Editor/Hierarchy/Models/ModularRigHierarchyTreeElement.h"
#include "Editor/Hierarchy/Models/RigHierarchyTreeElement.h"

namespace UE::ControlRigEditor::RigHierarchyTreePersistentStatePrivate
{
	FRigHierarchElementPersistentStateKey::FRigHierarchElementPersistentStateKey(const TSharedRef<FRigHierarchyTreeElement>& Element)
	{
		VariantKey.Set<FRigHierarchyKey>(Element->Key);
	}

	FRigHierarchElementPersistentStateKey::FRigHierarchElementPersistentStateKey(const TSharedRef<FModularRigHierarchyTreeElement>& Element)
	{
		VariantKey.Set<FModularRigHierarchyTreeElementKey>(Element->GetKey());
	}

	bool FRigHierarchElementPersistentStateKey::operator==(const FRigHierarchElementPersistentStateKey& Other) const
	{
		if (VariantKey.GetIndex() != Other.VariantKey.GetIndex())
		{
			return false;
		}

		if (VariantKey.IsType<FRigHierarchyKey>())
		{
			return VariantKey.Get<FRigHierarchyKey>() == Other.VariantKey.Get<FRigHierarchyKey>();
		}
		else if (VariantKey.IsType<FModularRigHierarchyTreeElementKey>())
		{
			return VariantKey.Get<FModularRigHierarchyTreeElementKey>() == Other.VariantKey.Get<FModularRigHierarchyTreeElementKey>();
		}
		else
		{
			ensureMsgf(0, TEXT("Unhandled variant"));
			return false;
		}
	}

	bool FRigHierarchElementPersistentStateKey::operator!=(const FRigHierarchElementPersistentStateKey& Other) const
	{
		return !(*this == Other);
	}

	uint32 GetTypeHash(const FRigHierarchElementPersistentStateKey& Key)
	{
		if (const FRigHierarchyKey* KeyPtr = Key.VariantKey.TryGet<FRigHierarchyKey>())
		{
			return GetTypeHash(*KeyPtr);
		}
		else if (const FModularRigHierarchyTreeElementKey* ElementKeyPtr = Key.VariantKey.TryGet<FModularRigHierarchyTreeElementKey>())
		{
			return GetTypeHash(*ElementKeyPtr);
		}
		else
		{
			ensureMsgf(0, TEXT("Unhandled variant"));
			return 0;
		}
	}
}
