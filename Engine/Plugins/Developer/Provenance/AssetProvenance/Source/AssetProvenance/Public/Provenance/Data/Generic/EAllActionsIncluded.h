// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "UObject/ObjectMacros.h"

#include "EAllActionsIncluded.generated.h"

/**
 * What a manifest states about whether it lists every action performed on the asset since the version it continues.
 *
 * A statement by whoever wrote the manifest, not something checked against the content: it is only as trustworthy as the
 * signer standing behind it.
 */
UENUM()
enum class EAssetProvenance_AllActionsIncluded : uint8
{
	/** The manifest does not say. A consumer should read it like No: other actions may have been performed. */
	Unstated,

	/** The manifest states that only the actions it lists were performed. */
	Yes,

	/** The manifest states that actions may have been performed that it does not list. */
	No,

	/** Hidden because it is a bound to iterate to rather than a value anything can be, and reflection would otherwise offer it. */
	Count UMETA(Hidden)
};

namespace UE::AssetProvenance
{
using EAllActionsIncluded = EAssetProvenance_AllActionsIncluded;
}
