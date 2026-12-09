// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Provenance/Data/Results/ERollForwardResult.h"

namespace UE::AssetProvenance
{
/**
 * The roll forward a signing call with ESignManifestFlags::RollForward asked for. It is applied when this is destroyed, unless it was cancelled.
 * Destroy it on the thread that owns the IDataProvenance, and before the IDataProvenance.
 */
class IPendingRollForward
{
public:

	/** Keeps the provenance on its current working manifest. Call when the signed file will not reach its destination. */
	virtual void Cancel() = 0;

	/**
	 * Optional: applies the roll forward now, to read the provenance in its new state or to learn whether it was stale.
	 * Does nothing after Cancel.
	 */
	virtual ERollForwardResult Apply() = 0;

	/** Applies the roll forward unless Apply or Cancel ran. Ensures if the provenance changed or was destroyed since signing. */
	virtual ~IPendingRollForward() = default;
};
}
