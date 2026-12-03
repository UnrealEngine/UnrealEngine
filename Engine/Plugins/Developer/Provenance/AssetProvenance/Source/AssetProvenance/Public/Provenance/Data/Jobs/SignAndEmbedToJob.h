// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Misc/AssertionMacros.h"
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

	/** The standard that created Provenance. Its signing is set up on the game thread at launch. */
	FProvenanceStandardRef Standard;

	/** The content to embed into, without provenance data. Read from its current position. Not null. */
	TUniquePtr<IFileHandle> SourceFile;

	/** Receives the signed content. Must be readable, writable and seekable. Not null. */
	TUniquePtr<IFileHandle> DestinationFile;

	/** MIME type or file extension of the content, e.g. "image/png" or "png". */
	FString Format;

	/** Whether to roll forward and to record the conversion. */
	FSignAndEmbedToOptions Options;

	/** Checks that InProvenance, InSourceFile and InDestinationFile are not null. */
	FSignAndEmbedToJob(
		TUniquePtr<IDataProvenance> InProvenance,
		FProvenanceStandardRef InStandard,
		TUniquePtr<IFileHandle> InSourceFile,
		TUniquePtr<IFileHandle> InDestinationFile,
		FString InFormat,
		FSignAndEmbedToOptions InOptions = {}
		)
		: Provenance(MoveTemp(InProvenance))
		, Standard(MoveTemp(InStandard))
		, SourceFile(MoveTemp(InSourceFile))
		, DestinationFile(MoveTemp(InDestinationFile))
		, Format(MoveTemp(InFormat))
		, Options(MoveTemp(InOptions))
	{
		check(Provenance && SourceFile && DestinationFile);
	}
};
}
