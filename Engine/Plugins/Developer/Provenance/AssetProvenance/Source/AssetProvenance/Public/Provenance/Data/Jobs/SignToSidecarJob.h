// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Misc/AssertionMacros.h"
#include "Provenance/Data/Options/SignToSidecarOptions.h"
#include "Provenance/Data/ProvenanceStandardRef.h"
#include "Provenance/Interface/IDataProvenance.h"
#include "Templates/UniquePtr.h"

namespace UE::AssetProvenance
{
/** Everything one SignToSidecar on a worker needs. @see DataProvenanceSigningUtils::LaunchSignToSidecar */
struct FSignToSidecarJob
{
	/** The data to sign. Not null until FSignToSidecarJobResult::ReleaseProvenance moves it out. */
	TUniquePtr<IDataProvenance> Provenance;

	/** The standard that created Provenance. Its signing is set up on the game thread at launch. */
	FProvenanceStandardRef Standard;

	/** The content the manifest binds to. Read in full from the start. Not null. */
	TUniquePtr<IFileHandle> ContentFile;

	/** Receives the signed manifest. @see IProvenanceStandard::GetSidecarInfo for how to name it. Not null. */
	TUniquePtr<IFileHandle> SidecarFile;

	/** MIME type or file extension of the content, e.g. "image/png" or "png". */
	FString Format;

	/** Whether to roll forward and to record the conversion. */
	FSignToSidecarOptions Options;

	/** Checks that InProvenance, InContentFile and InSidecarFile are not null. */
	FSignToSidecarJob(
		TUniquePtr<IDataProvenance> InProvenance,
		FProvenanceStandardRef InStandard,
		TUniquePtr<IFileHandle> InContentFile,
		TUniquePtr<IFileHandle> InSidecarFile,
		FString InFormat,
		FSignToSidecarOptions InOptions = {}
		)
		: Provenance(MoveTemp(InProvenance))
		, Standard(MoveTemp(InStandard))
		, ContentFile(MoveTemp(InContentFile))
		, SidecarFile(MoveTemp(InSidecarFile))
		, Format(MoveTemp(InFormat))
		, Options(MoveTemp(InOptions))
	{
		check(Provenance && ContentFile && SidecarFile);
	}
};
}
