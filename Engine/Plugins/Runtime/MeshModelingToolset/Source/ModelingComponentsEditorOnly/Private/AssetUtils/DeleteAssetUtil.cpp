// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetUtils/DeleteAssetUtil.h"

#include "ObjectTools.h"

int32 UE::AssetUtils::DeleteNewlyCreatedAssets(const TArray<UObject*>& Assets)
{
	TArray<UObject*> DeleteAssets;
	DeleteAssets.Reserve(Assets.Num());
	for (UObject* Asset : Assets)
	{
		if (Asset != nullptr)
		{
			DeleteAssets.Add(Asset);
		}
	}
	if (DeleteAssets.Num() == 0)
	{
		return 0;
	}

	// the caller is discarding its own work, so do not ask for confirmation or offer a second cancel
	return ObjectTools::DeleteObjects(DeleteAssets, false, ObjectTools::EAllowCancelDuringDelete::CancelNotAllowed);
}
