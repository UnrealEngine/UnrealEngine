// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

namespace UE::AssetProvenance
{
/**
 * A range of a host file that changes when the provenance data stored in that file does.
 *
 * A standard binding a manifest to a file it is itself stored in has to leave these ranges out of the hash, or the
 * manifest would have to describe bytes that only exist once the manifest is written.
 */
struct FProvenanceExcludeRegion
{
	uint64 Offset = 0;
	uint64 Size = 0;
};
}
