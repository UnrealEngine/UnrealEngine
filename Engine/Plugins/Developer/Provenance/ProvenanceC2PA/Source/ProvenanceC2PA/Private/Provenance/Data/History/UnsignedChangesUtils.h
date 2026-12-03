// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Provenance/Data/History/ManifestHistory.h"

namespace UE::ProvenanceC2PA::UnsignedChangesUtils
{
/** Returns whether InHistory records anything a signature must cover. Engine version changes do not count. */
bool HasUnsignedChanges(const FManifestHistory& InHistory);
}
