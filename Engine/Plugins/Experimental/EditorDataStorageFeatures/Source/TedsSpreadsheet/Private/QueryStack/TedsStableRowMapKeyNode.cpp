// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "QueryStack/TedsStableRowMapKeyNode.h"

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

namespace UE::Editor::DataStorage
{
	FTedsStableRowMapKeyNode::FTedsStableRowMapKeyNode(FRowHandleArrayView InRowHandles, const FName InMappingDomain,
		const FGetStableRowIdentityFunction& InGetStableRowIdentity)
		: TTedsStableRowNode(InRowHandles)
		, MappingDomain(InMappingDomain)
		, GetStableRowIdentityFunction(InGetStableRowIdentity)
	{}

	FMapKey FTedsStableRowMapKeyNode::GetStableRowIdentity(const ICoreProvider& Storage, RowHandle Row) const
	{
		if (GetStableRowIdentityFunction.IsSet())
		{
			return GetStableRowIdentityFunction(Storage, Row);
		}
		return FMapKey();
	}

	RowHandle FTedsStableRowMapKeyNode::ResolveStableRowIdentity(const ICoreProvider& Storage,
		const ICompatibilityProvider& Compatibility, const FMapKey& Identity) const
	{
		return Storage.LookupMappedRow(MappingDomain, Identity);
	}

	bool FTedsStableRowMapKeyNode::IsIdentityValid(const FMapKey& Identity) const
	{
		return Identity.IsSet();
	}
} // namespace UE::Editor::DataStorage
