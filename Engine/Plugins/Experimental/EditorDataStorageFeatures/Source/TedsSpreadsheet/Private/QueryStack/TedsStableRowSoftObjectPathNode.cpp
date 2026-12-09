// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "QueryStack/TedsStableRowSoftObjectPathNode.h"

#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "UObject/Object.h"

namespace UE::Editor::DataStorage
{
	FTedsStableRowSoftObjectPathNode::FTedsStableRowSoftObjectPathNode(FRowHandleArrayView InRowHandles)
		: TTedsStableRowNode(InRowHandles)
	{}

	FSoftObjectPath FTedsStableRowSoftObjectPathNode::GetStableRowIdentity(const ICoreProvider& Storage, RowHandle Row) const
	{
		if (Storage.IsRowAssigned(Row))
		{
			if (const FTypedElementUObjectColumn* ObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(Row))
			{
				if (const UObject* Object = ObjectColumn->Object.Get())
				{
					return FSoftObjectPath(Object);
				}
			}
		}
		return FSoftObjectPath();
	}

	RowHandle FTedsStableRowSoftObjectPathNode::ResolveStableRowIdentity(const ICoreProvider& Storage,
		const ICompatibilityProvider& Compatibility, const FSoftObjectPath& Identity) const
	{
		if (IsIdentityValid(Identity))
		{
			if (const UObject* Object = Identity.ResolveObject())
			{
				return Compatibility.FindRowWithCompatibleObject(Object);
			}
		}
		return InvalidRowHandle;
	}

	bool FTedsStableRowSoftObjectPathNode::IsIdentityValid(const FSoftObjectPath& Identity) const
	{
		return !Identity.IsNull();
	}
} // namespace UE::Editor::DataStorage
