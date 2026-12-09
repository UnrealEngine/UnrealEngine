// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/MapKey.h"
#include "QueryStack/TedsStableRowNode.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

#define UE_API TEDSSPREADSHEET_API

namespace UE::Editor::DataStorage
{
	class ICompatibilityProvider;
	class ICoreProvider;

	/**
	 * Stable row node that resolves its identity through a mapped row lookup in a caller-provided domain,
	 * with the actual FMapKey extraction supplied by the caller rather than requiring a further subclass.
	 */
	class FTedsStableRowMapKeyNode : public TTedsStableRowNode<FMapKey>
	{
	public:
		using FGetStableRowIdentityFunction = TFunction<FMapKey(const ICoreProvider& Storage, RowHandle Row)>;

		UE_API explicit FTedsStableRowMapKeyNode(FRowHandleArrayView InRowHandles, const FName InMappingDomain,
			const FGetStableRowIdentityFunction& InGetStableRowIdentity);

	protected:
		UE_API virtual FMapKey GetStableRowIdentity(const ICoreProvider& Storage, RowHandle Row) const override;
		UE_API virtual RowHandle ResolveStableRowIdentity(const ICoreProvider& Storage, 
			const ICompatibilityProvider& Compatibility, const FMapKey& Identity) const override;
		UE_API virtual bool IsIdentityValid(const FMapKey& Identity) const override;

	private:
		FName MappingDomain;
		FGetStableRowIdentityFunction GetStableRowIdentityFunction;
	};
} // namespace UE::Editor::DataStorage

#undef UE_API
