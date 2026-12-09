// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "QueryStack/TedsStableRowNode.h"
#include "UObject/SoftObjectPath.h"

#define UE_API TEDSSPREADSHEET_API

namespace UE::Editor::DataStorage
{
	class ICompatibilityProvider;
	class ICoreProvider;

	/** Stable row node that identifies a row by the soft object path of the UObject it represents. */
	class FTedsStableRowSoftObjectPathNode : public TTedsStableRowNode<FSoftObjectPath>
	{
	public:
		UE_API explicit FTedsStableRowSoftObjectPathNode(FRowHandleArrayView InRowHandles);

	protected:
		UE_API virtual FSoftObjectPath GetStableRowIdentity(const ICoreProvider& Storage, RowHandle Row) const override;
		UE_API virtual RowHandle ResolveStableRowIdentity(const ICoreProvider& Storage, 
			const ICompatibilityProvider& Compatibility, const FSoftObjectPath& Identity) const override;
		UE_API virtual bool IsIdentityValid(const FSoftObjectPath& Identity) const override;
	};
} // namespace UE::Editor::DataStorage

#undef UE_API
