// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Optional.h"
#include "Provenance/Data/Options/SignAndEmbedToOptions.h"
#include "Provenance/Data/ProvenanceStandardRef.h"
#include "Provenance/Interface/IDataProvenance.h"
#include "Templates/UniquePtr.h"

namespace UE::AssetProvenance
{
/** Everything one SignAndEmbedTo on a worker needs. @see DataProvenanceSigningUtils::LaunchSignAndEmbedTo */
struct FSignAndEmbedToJob
{
	/** The data to sign. Not null until FSignAndEmbedToJobResult::ReleaseProvenance moves it out. */
	TUniquePtr<IDataProvenance> Provenance;

	/** The content to embed into, without provenance data. Read from its current position. Not null. */
	TUniquePtr<IFileHandle> SourceFile;

	/** Receives the signed content. Must be readable, writable and seekable. Not null. */
	TUniquePtr<IFileHandle> DestinationFile;

	/** MIME type or file extension of the content, e.g. "image/png" or "png". */
	FString Format;

	/** Whether to roll forward and to record the conversion. */
	FSignAndEmbedToOptions Options;

	/**
	 * The standard that created Provenance, if it is not IAssetProvenanceModule::GetDefaultStandard.
	 * LaunchSignAndEmbedTo resolves the standard and sets up its signing on the game thread at launch.
	 */
	TOptional<FProvenanceStandardRef> OverrideStandard;

	/** Checks that InProvenance, InSourceFile and InDestinationFile are not null. */
	FSignAndEmbedToJob(
		TUniquePtr<IDataProvenance> InProvenance,
		TUniquePtr<IFileHandle> InSourceFile,
		TUniquePtr<IFileHandle> InDestinationFile,
		FString InFormat,
		FSignAndEmbedToOptions InOptions = {},
		TOptional<FProvenanceStandardRef> InOverrideStandard = {}
		)
		: Provenance(MoveTemp(InProvenance))
		, SourceFile(MoveTemp(InSourceFile))
		, DestinationFile(MoveTemp(InDestinationFile))
		, Format(MoveTemp(InFormat))
		, Options(MoveTemp(InOptions))
		, OverrideStandard(MoveTemp(InOverrideStandard))
	{
		check(Provenance && SourceFile && DestinationFile);
	}
};
}
