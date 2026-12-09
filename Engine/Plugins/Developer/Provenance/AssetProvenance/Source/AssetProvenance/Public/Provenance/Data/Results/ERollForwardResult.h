// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

namespace UE::AssetProvenance
{
/** What IPendingRollForward::Apply did. */
enum class ERollForwardResult : uint8
{
	/** Rolled forward, now or by an earlier Apply. Also returned after Cancel, which leaves nothing to apply. */
	Success,

	/** The provenance recorded a change, rolled forward, or was destroyed since signing, and is left as it was. The signed file is still valid. */
	Stale,

	Count
};
}
