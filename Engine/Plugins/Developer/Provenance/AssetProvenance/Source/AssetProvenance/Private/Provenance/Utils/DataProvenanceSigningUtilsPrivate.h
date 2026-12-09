// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Provenance/Utils/DataProvenanceSigningUtils.h"
#include "UObject/NameTypes.h"

namespace UE::AssetProvenance::Sensitivity { struct FSensitiveDataStorageArgs; }

namespace UE::AssetProvenance::DataProvenanceSigningUtils
{
/** DataProvenanceSigningUtils::SignAndEmbedTo, with the standard given by identifier and InStorageArgs passed to the storage service. */
TValueOrError<FSignAndEmbedToWithSettingsResult, FSignAndEmbedToWithSettingsError> SignAndEmbedTo(
	IDataProvenance& InProvenance,
	FName InStandardIdentifier,
	const Sensitivity::FSensitiveDataStorageArgs& InStorageArgs,
	IFileHandle& InSourceFile,
	IFileHandle& InDestinationFile,
	FStringView InFormat,
	const FSignAndEmbedToOptions& InOptions
	);

/** DataProvenanceSigningUtils::SignToSidecar, with the standard given by identifier and InStorageArgs passed to the storage service. */
TValueOrError<FSignToSidecarWithSettingsResult, FSignToSidecarWithSettingsError> SignToSidecar(
	IDataProvenance& InProvenance,
	FName InStandardIdentifier,
	const Sensitivity::FSensitiveDataStorageArgs& InStorageArgs,
	IFileHandle& InContentFile,
	IFileHandle& OutSidecarFile,
	FStringView InFormat,
	const FSignToSidecarOptions& InOptions
	);
}
