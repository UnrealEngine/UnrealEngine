// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringFwd.h"
#include "Provenance/Data/Options/SignAndEmbedToOptions.h"
#include "Provenance/Data/Options/SignToSidecarOptions.h"
#include "Provenance/Data/Results/SignAndEmbedToWithSettingsResult.h"
#include "Provenance/Data/Results/SignToSidecarWithSettingsResult.h"
#include "Provenance/Errors/SignAndEmbedToWithSettingsError.h"
#include "Provenance/Errors/SignToSidecarWithSettingsError.h"
#include "Templates/ValueOrError.h"

class IFileHandle;

namespace UE::AssetProvenance
{
class IDataProvenance;
struct FProvenanceStandardRef;
}

/**
 * Signs IDataProvenance the way IUnrealAssetProvenance and IUnrealAssetEditScope do: collects the working manifest's sensitive data and
 * uploads it to the storage service the Provenance project settings name, or drops or refuses it as they say.
 * Prefer these over calling IDataProvenance::SignAndEmbedTo / SignToSidecar directly.
 * Blocks while the service stores and commits. Game thread only.
 */
namespace UE::AssetProvenance::DataProvenanceSigningUtils
{
/**
 * IDataProvenance::SignAndEmbedTo, with sensitive data handled as the project settings say.
 * InDestinationFile is written only after uploaded records are committed.
 * If committing fails, InDestinationFile is left as it was and the roll forward is cancelled.
 *
 * @param InProvenance What to sign.
 * @param InStandard The standard InProvenance was created by. Its signing is set up before anything is uploaded.
 * @param InSourceFile The content to embed into, without provenance data. Read from its current position.
 * @param InDestinationFile Receives InSourceFile's content with the signed manifest embedded. Must be readable, writable and seekable.
 * @param InFormat MIME type or file extension of the content, e.g. "image/png" or "png".
 * @param InOptions Whether to roll forward and to record the conversion. @see ESignManifestFlags
 */
ASSETPROVENANCE_API TValueOrError<FSignAndEmbedToWithSettingsResult, FSignAndEmbedToWithSettingsError> SignAndEmbedTo(
	IDataProvenance& InProvenance,
	const FProvenanceStandardRef& InStandard,
	IFileHandle& InSourceFile,
	IFileHandle& InDestinationFile,
	FStringView InFormat,
	const FSignAndEmbedToOptions& InOptions = {}
	);

/**
 * IDataProvenance::SignToSidecar, with sensitive data handled as the project settings say.
 * OutSidecarFile is written only after uploaded records are committed.
 * If committing fails, OutSidecarFile is left as it was and the roll forward is cancelled.
 *
 * @param InProvenance What to sign.
 * @param InStandard The standard InProvenance was created by. Its signing is set up before anything is uploaded.
 * @param InContentFile The content the manifest binds to. Read in full from the start.
 * @param OutSidecarFile Receives the signed manifest. @see IProvenanceStandard::GetSidecarInfo for how to name it.
 * @param InFormat MIME type or file extension of the content, e.g. "image/png" or "png".
 * @param InOptions Whether to roll forward and to record the conversion. @see ESignManifestFlags
 */
ASSETPROVENANCE_API TValueOrError<FSignToSidecarWithSettingsResult, FSignToSidecarWithSettingsError> SignToSidecar(
	IDataProvenance& InProvenance,
	const FProvenanceStandardRef& InStandard,
	IFileHandle& InContentFile,
	IFileHandle& OutSidecarFile,
	FStringView InFormat,
	const FSignToSidecarOptions& InOptions = {}
	);
}
