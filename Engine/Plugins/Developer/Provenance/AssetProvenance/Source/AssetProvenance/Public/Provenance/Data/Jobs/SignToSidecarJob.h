// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Optional.h"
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

	/** The content the manifest binds to. Read in full from the start. Not null. */
	TUniquePtr<IFileHandle> ContentFile;

	/** Receives the signed manifest. @see IProvenanceStandard::GetSidecarInfo for how to name it. Not null. */
	TUniquePtr<IFileHandle> SidecarFile;

	/** MIME type or file extension of the content, e.g. "image/png" or "png". */
	FString Format;

	/** Whether to roll forward and to record the conversion. */
	FSignToSidecarOptions Options;

	/**
	 * The standard that created Provenance, if it is not IAssetProvenanceModule::GetDefaultStandard.
	 * LaunchSignToSidecar resolves the standard and sets up its signing on the game thread at launch.
	 */
	TOptional<FProvenanceStandardRef> OverrideStandard;

	/** Checks that InProvenance, InContentFile and InSidecarFile are not null. */
	FSignToSidecarJob(
		TUniquePtr<IDataProvenance> InProvenance,
		TUniquePtr<IFileHandle> InContentFile,
		TUniquePtr<IFileHandle> InSidecarFile,
		FString InFormat,
		FSignToSidecarOptions InOptions = {},
		TOptional<FProvenanceStandardRef> InOverrideStandard = {}
		)
		: Provenance(MoveTemp(InProvenance))
		, ContentFile(MoveTemp(InContentFile))
		, SidecarFile(MoveTemp(InSidecarFile))
		, Format(MoveTemp(InFormat))
		, Options(MoveTemp(InOptions))
		, OverrideStandard(MoveTemp(InOverrideStandard))
	{
		check(Provenance && ContentFile && SidecarFile);
	}
};
}
