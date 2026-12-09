// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "Misc/Optional.h"
#include "Provenance/Data/Jobs/SignAndEmbedToJob.h"
#include "Provenance/Data/Jobs/SignToSidecarJob.h"
#include "Provenance/Data/Options/SignAndEmbedToOptions.h"
#include "Provenance/Data/Options/SignToSidecarOptions.h"
#include "Provenance/Data/ProvenanceStandardRef.h"
#include "Provenance/Data/Results/SignAndEmbedToJobResult.h"
#include "Provenance/Data/Results/SignAndEmbedToWithSettingsResult.h"
#include "Provenance/Data/Results/SignToSidecarJobResult.h"
#include "Provenance/Data/Results/SignToSidecarWithSettingsResult.h"
#include "Provenance/Errors/SignAndEmbedToWithSettingsError.h"
#include "Provenance/Errors/SignToSidecarWithSettingsError.h"
#include "Tasks/Task.h"
#include "Templates/ValueOrError.h"

class IFileHandle;

namespace UE::AssetProvenance
{
class IDataProvenance;
}

/**
 * Signs IDataProvenance the way IUnrealAssetProvenance and IUnrealAssetEditScope do: collects the working manifest's sensitive data and
 * uploads it to the storage service the Provenance project settings name, or drops or refuses it as they say.
 * Prefer these over calling IDataProvenance::SignAndEmbedTo / SignToSidecar directly.
 * SignAndEmbedTo and SignToSidecar block while the service stores and commits. To sign on a worker, use the launch functions.
 */
namespace UE::AssetProvenance::DataProvenanceSigningUtils
{
/**
 * Sets up signing on the game thread, then calls SignAndEmbedTo on a worker. The task owns the job until it completes, so nothing else
 * can edit the data. Get the data back with FSignAndEmbedToJobResult::ReleaseProvenance. Game thread only.
 * If you wait on the task yourself, move the result out with MoveTemp(Task.GetResult()) on the game thread.
 * Signs with InJob.OverrideStandard if set, otherwise with IAssetProvenanceModule::GetDefaultStandard.
 * The task can destroy what it still holds on a worker. Wait for the task before that standard is unregistered.
 *
 * @param InJob What to sign, and where. Its data and files must not be null.
 * @return The task. Already complete with SigningNotConfigured if there is no standard or its signing is not set up.
 * @see FSigningTaskTracker in Provenance/Signing/SigningTaskTracker.h, to get a callback on the game thread when the task completes.
 */
ASSETPROVENANCE_API UE::Tasks::TTask<FSignAndEmbedToJobResult> LaunchSignAndEmbedTo(FSignAndEmbedToJob InJob);

/**
 * Sets up signing on the game thread, then calls SignToSidecar on a worker. The task owns the job until it completes, so nothing else
 * can edit the data. Get the data back with FSignToSidecarJobResult::ReleaseProvenance. Game thread only.
 * If you wait on the task yourself, move the result out with MoveTemp(Task.GetResult()) on the game thread.
 * Signs with InJob.OverrideStandard if set, otherwise with IAssetProvenanceModule::GetDefaultStandard.
 * The task can destroy what it still holds on a worker. Wait for the task before that standard is unregistered.
 *
 * @param InJob What to sign, and where. Its data and files must not be null.
 * @return The task. Already complete with SigningNotConfigured if there is no standard or its signing is not set up.
 * @see FSigningTaskTracker in Provenance/Signing/SigningTaskTracker.h, to get a callback on the game thread when the task completes.
 */
ASSETPROVENANCE_API UE::Tasks::TTask<FSignToSidecarJobResult> LaunchSignToSidecar(FSignToSidecarJob InJob);

/**
 * IDataProvenance::SignAndEmbedTo, with sensitive data handled as the project settings say.
 * InDestinationFile is written only after uploaded records are committed.
 * If committing fails, InDestinationFile is left as it was and the roll forward is cancelled.
 * Any thread. Sets up signing only on the game thread. Off it, fails with SigningNotConfigured if signing is not set up.
 * Also fails with SigningNotConfigured if InOverrideStandard is unset and no standard is registered.
 *
 * @param InProvenance What to sign.
 * @param InSourceFile The content to embed into, without provenance data. Read from its current position.
 * @param InDestinationFile Receives InSourceFile's content with the signed manifest embedded. Must be readable, writable and seekable.
 * @param InFormat MIME type or file extension of the content, e.g. "image/png" or "png".
 * @param InOptions Whether to roll forward and to record the conversion. @see ESignManifestFlags
 * @param InOverrideStandard The standard InProvenance was created by, if it is not IAssetProvenanceModule::GetDefaultStandard.
 *	Its signing is set up before anything is uploaded.
 */
ASSETPROVENANCE_API TValueOrError<FSignAndEmbedToWithSettingsResult, FSignAndEmbedToWithSettingsError> SignAndEmbedTo(
	IDataProvenance& InProvenance,
	IFileHandle& InSourceFile,
	IFileHandle& InDestinationFile,
	FStringView InFormat,
	const FSignAndEmbedToOptions& InOptions = {},
	TOptional<FProvenanceStandardRef> InOverrideStandard = {}
	);

/**
 * IDataProvenance::SignToSidecar, with sensitive data handled as the project settings say.
 * OutSidecarFile is written only after uploaded records are committed.
 * If committing fails, OutSidecarFile is left as it was and the roll forward is cancelled.
 * Any thread. Sets up signing only on the game thread. Off it, fails with SigningNotConfigured if signing is not set up.
 * Also fails with SigningNotConfigured if InOverrideStandard is unset and no standard is registered.
 *
 * @param InProvenance What to sign.
 * @param InContentFile The content the manifest binds to. Read in full from the start.
 * @param OutSidecarFile Receives the signed manifest. @see IProvenanceStandard::GetSidecarInfo for how to name it.
 * @param InFormat MIME type or file extension of the content, e.g. "image/png" or "png".
 * @param InOptions Whether to roll forward and to record the conversion. @see ESignManifestFlags
 * @param InOverrideStandard The standard InProvenance was created by, if it is not IAssetProvenanceModule::GetDefaultStandard.
 *	Its signing is set up before anything is uploaded.
 */
ASSETPROVENANCE_API TValueOrError<FSignToSidecarWithSettingsResult, FSignToSidecarWithSettingsError> SignToSidecar(
	IDataProvenance& InProvenance,
	IFileHandle& InContentFile,
	IFileHandle& OutSidecarFile,
	FStringView InFormat,
	const FSignToSidecarOptions& InOptions = {},
	TOptional<FProvenanceStandardRef> InOverrideStandard = {}
	);
}
