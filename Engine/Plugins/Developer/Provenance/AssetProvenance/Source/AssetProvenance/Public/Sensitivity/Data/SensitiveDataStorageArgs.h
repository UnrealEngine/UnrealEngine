// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Optional.h"
#include "UObject/SoftObjectPath.h"

namespace UE::AssetProvenance::Sensitivity
{
/** What a new storage holds the sensitive data of. */
struct FSensitiveDataStorageArgs
{
	/**
	 * The asset, if the data belongs to one, as it is when the storage is created. It may be renamed or moved later.
	 * Must not be written into the service data or the URLs.
	 */
	TOptional<FSoftObjectPath> Asset;
};
}
