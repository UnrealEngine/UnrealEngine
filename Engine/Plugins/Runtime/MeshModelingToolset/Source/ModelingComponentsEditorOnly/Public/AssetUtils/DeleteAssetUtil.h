// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace UE
{
namespace AssetUtils
{
	/**
	 * Delete still-unreferenced assets that were just created by the AssetUtils Create() functions.
	 * Intended for use by tools that wish to intentionally discard in-progress work and not leave assets behind.
	 * Use CancelUndoTransaction() before calling this if there is a live transaction that may reference the assets,
	 * or else the entire undo history may be cleared.
	 * If there are any other live references to the assets, the delete will be refused.
	 *
	 * @param Assets Assets to delete; null entries are ignored
	 * @return the number of assets successfully deleted. May be less than Assets.Num() if any were still referenced.
	 */
	MODELINGCOMPONENTSEDITORONLY_API int32 DeleteNewlyCreatedAssets(const TArray<UObject*>& Assets);

}  // end namespace AssetUtils
}  // end namespace UE
