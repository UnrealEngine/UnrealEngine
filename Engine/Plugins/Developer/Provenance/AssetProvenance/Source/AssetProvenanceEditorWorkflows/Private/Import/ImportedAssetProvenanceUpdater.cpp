// Copyright Epic Games, Inc. All Rights Reserved.

#include "Import/ImportedAssetProvenanceUpdater.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "IAssetProvenanceModule.h"
#include "Interfaces/Interface_AssetUserData.h"
#include "LogAssetProvenanceEditorWorkflows.h"
#include "Misc/Paths.h"
#include "Provenance/Data/Options/EProvenanceSaveFlags.h"
#include "Provenance/Data/ProvenanceStandardRef.h"
#include "Provenance/Errors/AttachProvenanceError.h"
#include "Provenance/Errors/RemoveProvenanceError.h"
#include "Provenance/Interface/Asset/IUnrealAssetProvenance.h"
#include "Provenance/Interface/Asset/IUnrealAssetProvenanceManager.h"
#include "Provenance/Interface/IDataProvenance.h"
#include "Provenance/Interface/IProvenanceStandard.h"
#include "Templates/Casts.h"
#include "Templates/UniquePtr.h"
#include "Templates/ValueOrError.h"
#include "UObject/Object.h"

namespace UE::AssetProvenanceEditorWorkflows::ImportUpdaterDetail
{
static const TCHAR* GetRemoveErrorReason(AssetProvenance::ERemoveProvenanceErrorCode InErrorCode)
{
	using namespace AssetProvenance;

	static_assert(static_cast<int32>(ERemoveProvenanceErrorCode::Count) == 3, "ERemoveProvenanceErrorCode gained a value; handle it below.");
	switch (InErrorCode)
	{
	case ERemoveProvenanceErrorCode::EditInProgress:
		return TEXT("its provenance is being edited");
	case ERemoveProvenanceErrorCode::OwnedByAnotherObject:
		return TEXT("another object in its package carries the package's provenance");
	case ERemoveProvenanceErrorCode::GenericError:
		return TEXT("see the log above");
	default:
		checkNoEntry();
		return TEXT("");
	}
}

static const TCHAR* GetAttachErrorReason(AssetProvenance::EAttachProvenanceErrorCode InErrorCode)
{
	using namespace AssetProvenance;

	static_assert(static_cast<int32>(EAttachProvenanceErrorCode::Count) == 4, "EAttachProvenanceErrorCode gained a value; handle it below.");
	switch (InErrorCode)
	{
	case EAttachProvenanceErrorCode::AlreadyHasProvenance:
		return TEXT("it already carries provenance");
	case EAttachProvenanceErrorCode::OwnedByAnotherObject:
		return TEXT("another object in its package carries the package's provenance");
	case EAttachProvenanceErrorCode::NotUserDataOwner:
		return TEXT("it cannot carry asset user data");
	case EAttachProvenanceErrorCode::GenericError:
		return TEXT("see the log above");
	default:
		checkNoEntry();
		return TEXT("");
	}
}

/** @return Whether InAsset no longer carries provenance. Logs why not. */
static bool RemoveExistingProvenance(AssetProvenance::IUnrealAssetProvenanceManager& InManager, UObject& InAsset)
{
	using namespace AssetProvenance;

	const TValueOrError<void, FRemoveProvenanceError> Removed = InManager.RemoveProvenance(InAsset, EProvenanceSaveFlags::None);
	if (Removed.HasValue())
	{
		return true;
	}

	UE_LOGF(LogAssetProvenanceEditorWorkflows, Warning, "The provenance of '%ls' was not removed after importing, because %ls.",
		*InAsset.GetPathName(), GetRemoveErrorReason(Removed.GetError().ErrorCode)
		);
	return false;
}

/** @return The provenance embedded in InSourceFile, or null if it carries none or cannot be opened. */
static TUniquePtr<AssetProvenance::IDataProvenance> ImportEmbeddedProvenance(
	AssetProvenance::IProvenanceStandard& InStandard, const FString& InSourceFile
	)
{
	const TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*InSourceFile));
	if (!File)
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Log, "'%ls' could not be opened, so no provenance was read from it.", *InSourceFile);
		return nullptr;
	}

	// The standard cannot name the file behind a handle, so the format comes from the extension.
	return InStandard.ImportEmbedded(*File, FPaths::GetExtension(InSourceFile));
}

/** Attaches the provenance embedded in InSourceFile to InAsset, if it has any. InAsset must carry none. */
static void AttachEmbeddedProvenance(
	AssetProvenance::IAssetProvenanceModule& InModule,
	AssetProvenance::IUnrealAssetProvenanceManager& InManager,
	UObject& InAsset,
	const FString& InSourceFile
	)
{
	using namespace AssetProvenance;

	const TOptional<FProvenanceStandardRef> Standard = InModule.GetDefaultStandard();
	if (!Standard)
	{
		return;
	}

	TUniquePtr<IDataProvenance> Imported = ImportEmbeddedProvenance(*Standard->Standard, InSourceFile);
	if (!Imported)
	{
		return;
	}

	const TValueOrError<TSharedRef<IUnrealAssetProvenance>, FAttachProvenanceError> Attached = InManager.AttachToUObject(
		InAsset, *Standard, MoveTemp(Imported), EProvenanceSaveFlags::None
		);
	if (Attached.HasError())
	{
		UE_LOGF(LogAssetProvenanceEditorWorkflows, Warning, "The provenance embedded in '%ls' was not attached to '%ls', because %ls.",
			*InSourceFile, *InAsset.GetPathName(), GetAttachErrorReason(Attached.GetError().ErrorCode)
			);
		return;
	}

	UE_LOGF(LogAssetProvenanceEditorWorkflows, Log, "Attached the provenance embedded in '%ls' to '%ls'.", *InSourceFile, *InAsset.GetPathName());
}
}

namespace UE::AssetProvenanceEditorWorkflows
{
FImportedAssetProvenanceUpdater::FImportedAssetProvenanceUpdater(
	AssetProvenance::IAssetProvenanceModule& InProvenanceModule,
	AssetProvenance::IUnrealAssetProvenanceManager& InProvenanceManager,
	const FImportSettings& InSettings
	)
	: ProvenanceModule(InProvenanceModule)
	, ProvenanceManager(InProvenanceManager)
	, Settings(InSettings)
{
}

void FImportedAssetProvenanceUpdater::UpdateImportedAsset(UObject& InAsset, const TOptional<FString>& InSourceFile)
{
	using namespace ImportUpdaterDetail;

	// An asset that cannot hold user data cannot carry provenance, so there is nothing to replace or remove.
	if (!Cast<IInterface_AssetUserData>(&InAsset))
	{
		return;
	}

	// Removed on every import: on a fresh one there is nothing to remove, and on a reimport the provenance no longer
	// describes the content. Attaching on top of provenance that could not be removed would be refused anyway.
	if (!RemoveExistingProvenance(ProvenanceManager, InAsset) || !Settings.bImportProvenance || !InSourceFile)
	{
		return;
	}

	AttachEmbeddedProvenance(ProvenanceModule, ProvenanceManager, InAsset, *InSourceFile);
}
}
