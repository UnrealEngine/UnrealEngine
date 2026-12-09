// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Provenance/Data/History/ManifestHistory.h"

namespace UE::ProvenanceC2PA::UnsignedChangesUtils
{
/** Returns whether InHistory records anything a signature must cover. Engine version changes do not count. */
bool HasUnsignedChanges(const FManifestHistory& InHistory);
}
