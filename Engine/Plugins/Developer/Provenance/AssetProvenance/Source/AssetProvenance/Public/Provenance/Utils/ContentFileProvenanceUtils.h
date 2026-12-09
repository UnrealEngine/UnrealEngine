// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Provenance/Data/Options/ImportOptions.h"
#include "Provenance/Interface/IContentFileProvenance.h"
#include "Provenance/Interface/IDataProvenance.h"
#include "Templates/UniquePtr.h"

namespace UE::AssetProvenance
{
class IProvenanceStandard;
}

/**
 * Finds a content file's provenance on disk, embedded in the file or in a sidecar beside it.
 * Provenance embedded in a file always wins over its sidecar. The content's format is its file extension, in lower case.
 */
namespace UE::AssetProvenance::ContentFileProvenanceUtils
{
/** @return Where a sidecar for InContentFile is written: its full name plus the standard's sidecar extension, e.g. photo.png.c2pa. */
ASSETPROVENANCE_API FString GetSidecarPath(const IProvenanceStandard& InStandard, const FString& InContentFile);

/**
 * @return The sidecar beside InContentFile, or empty if there is none: GetSidecarPath if that file exists, else InContentFile with
 * its extension replaced by the sidecar extension, e.g. photo.c2pa. Only the existence of the file is checked.
 */
ASSETPROVENANCE_API FString FindSidecar(const IProvenanceStandard& InStandard, const FString& InContentFile);

/**
 * Imports the provenance embedded in InContentFile, or the provenance its sidecar holds when it embeds none.
 * @see IProvenanceStandard::ImportEmbedded and IProvenanceStandard::ImportSidecar
 * @return Null if neither gives any, with the reason logged. A sidecar is not used when InContentFile has no extension.
 */
ASSETPROVENANCE_API TUniquePtr<IDataProvenance> ImportProvenance(
	IProvenanceStandard& InStandard, const FString& InContentFile, const FImportOptions& InOptions = {}
	);

/**
 * Reads the provenance embedded in InContentFile, or the provenance its sidecar holds when it embeds none, without importing it.
 * @see IProvenanceStandard::ReadEmbedded and IProvenanceStandard::ReadSidecar
 * @return Null if neither gives any, with the reason logged. A sidecar is not used when InContentFile has no extension.
 */
ASSETPROVENANCE_API TUniquePtr<IContentFileProvenance> ReadProvenance(IProvenanceStandard& InStandard, const FString& InContentFile);
}
