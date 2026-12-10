// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"

#include "InterchangeAssetCollisionHandling.generated.h"

/** What an import does when an asset already exists at the location where it must make a new asset. */
UENUM(BlueprintType)
enum class EInterchangeAssetCollisionHandling : uint8
{
	/**
	 * Show a dialog that asks the user what to do with each asset. If the user selects "Apply to all", the imports use that choice
	 * until they are all complete. An import that cannot show the dialog (for example, an automated import) skips the asset.
	 */
	Ask,

	/** Replace the existing asset with the new asset. */
	Replace,

	/** Keep the existing asset, and make the new asset with a numbered suffix on its name (for example "MyAsset_1"). */
	Append,

	/** Keep the existing asset, and do not make the new asset. The import uses the existing asset in its place. */
	Skip
};
