// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Provenance/Interface/Write/IPendingRollForward.h"
#include "Templates/UniquePtr.h"

namespace UE::AssetProvenance
{
/** What a successful IDataProvenance::SignAndEmbedTo produced. */
struct FSignAndEmbedToResult
{
	/** Set if and only if the call asked for ESignManifestFlags::RollForward. */
	TUniquePtr<IPendingRollForward> PendingRollForward;
};
}
