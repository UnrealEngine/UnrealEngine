// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Provenance/Data/Options/EImportFlags.h"

namespace UE::AssetProvenance
{
/**
 * @see IProvenanceStandard::ImportEmbedded
 * @see IProvenanceStandard::ImportSidecar
 * @see IProvenanceStandard::StartLineage
 */
struct FImportOptions
{
	/** Flags for starting provenance data from a content file. */
	EImportFlags Flags = EImportFlags::None;

	/** Title of the opened ingredient, e.g. the file name. Optional. When empty, the content's own manifest title is used, if any. */
	FString SourceName;
};
}
