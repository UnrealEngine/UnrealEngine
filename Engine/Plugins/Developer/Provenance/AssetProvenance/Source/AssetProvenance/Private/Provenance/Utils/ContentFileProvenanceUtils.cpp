// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Utils/ContentFileProvenanceUtils.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "LogAssetProvenance.h"
#include "Misc/Paths.h"
#include "Provenance/Data/Embed/SidecarFileInfo.h"
#include "Provenance/Interface/IProvenanceStandard.h"

namespace UE::AssetProvenance::ContentFileProvenanceDetail
{
static TUniquePtr<IFileHandle> OpenForRead(const FString& InFile)
{
	return TUniquePtr<IFileHandle>(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*InFile));
}

/**
 * @return What InFromEmbedded gives for InContentFile, else what InFromSidecar gives for it and its sidecar, else null.
 * InFromEmbedded is called as (IFileHandle& Content, FStringView Format), InFromSidecar as (IFileHandle& Content, IFileHandle& Sidecar, FStringView Format).
 */
template<typename ResultType, typename FromEmbeddedType, typename FromSidecarType>
static TUniquePtr<ResultType> FindProvenance(
	const IProvenanceStandard& InStandard, const FString& InContentFile, FromEmbeddedType&& InFromEmbedded, FromSidecarType&& InFromSidecar
	)
{
	const TUniquePtr<IFileHandle> Content = OpenForRead(InContentFile);
	if (!Content)
	{
		UE_LOGF(LogAssetProvenance, Log, "'%ls' could not be opened, so no provenance was read from it.", *InContentFile);
		return nullptr;
	}

	const FString Format = FPaths::GetExtension(InContentFile).ToLower();
	if (TUniquePtr<ResultType> Embedded = InFromEmbedded(*Content, Format))
	{
		return Embedded;
	}

	const FString SidecarFile = ContentFileProvenanceUtils::FindSidecar(InStandard, InContentFile);
	if (SidecarFile.IsEmpty())
	{
		return nullptr;
	}

	// Reading a sidecar needs the content's format, which the standard cannot detect from content that embeds no manifest.
	if (Format.IsEmpty())
	{
		UE_LOGF(LogAssetProvenance, Warning, "The sidecar '%ls' was not read, because '%ls' has no extension to give its format.",
			*SidecarFile, *InContentFile
			);
		return nullptr;
	}

	const TUniquePtr<IFileHandle> Sidecar = OpenForRead(SidecarFile);
	if (!Sidecar)
	{
		UE_LOGF(LogAssetProvenance, Log, "'%ls' could not be opened, so no provenance was read from it.", *SidecarFile);
		return nullptr;
	}

	// The standard reads both files in full and from the start, so Content needs no rewind.
	TUniquePtr<ResultType> FromSidecar = InFromSidecar(*Content, *Sidecar, Format);
	UE_CLOGF(!FromSidecar, LogAssetProvenance, Warning, "The sidecar '%ls' gave no provenance for '%ls'. See the log above for the reason.",
		*SidecarFile, *InContentFile
		);
	return FromSidecar;
}
}

namespace UE::AssetProvenance::ContentFileProvenanceUtils
{
FString GetSidecarPath(const IProvenanceStandard& InStandard, const FString& InContentFile)
{
	return InContentFile + TEXT(".") + InStandard.GetSidecarInfo().FileExtension;
}

FString FindSidecar(const IProvenanceStandard& InStandard, const FString& InContentFile)
{
	const FString Candidates[] = {
		GetSidecarPath(InStandard, InContentFile),
		FPaths::SetExtension(InContentFile, InStandard.GetSidecarInfo().FileExtension)
	};

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	for (const FString& Candidate : Candidates)
	{
		// A sidecar passed as the content file must not be found as its own sidecar.
		if (Candidate != InContentFile && PlatformFile.FileExists(*Candidate))
		{
			return Candidate;
		}
	}

	return FString();
}

TUniquePtr<IDataProvenance> ImportProvenance(IProvenanceStandard& InStandard, const FString& InContentFile, const FImportOptions& InOptions)
{
	return ContentFileProvenanceDetail::FindProvenance<IDataProvenance>(InStandard, InContentFile,
		[&InStandard, &InOptions](IFileHandle& InContent, FStringView InFormat)
		{
			return InStandard.ImportEmbedded(InContent, InFormat, InOptions);
		},
		[&InStandard, &InOptions](IFileHandle& InContent, IFileHandle& InSidecar, FStringView InFormat)
		{
			return InStandard.ImportSidecar(InContent, InSidecar, InFormat, InOptions);
		});
}

TUniquePtr<IContentFileProvenance> ReadProvenance(IProvenanceStandard& InStandard, const FString& InContentFile)
{
	return ContentFileProvenanceDetail::FindProvenance<IContentFileProvenance>(InStandard, InContentFile,
		[&InStandard](IFileHandle& InContent, FStringView InFormat)
		{
			return InStandard.ReadEmbedded(InContent, InFormat);
		},
		[&InStandard](IFileHandle& InContent, IFileHandle& InSidecar, FStringView InFormat)
		{
			return InStandard.ReadSidecar(InContent, InSidecar, InFormat);
		});
}
}
