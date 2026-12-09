// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_C2PA

#include "C2pa/C2paFFI.h"
#include "C2pa/Context/C2paContextUtils.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "IAssetProvenanceModule.h"
#include "IProvenanceC2PAModule.h"
#include "LogProvenanceC2PA.h"
#include "Misc/Optional.h"
#include "Misc/ScopeExit.h"
#include "ProvenanceC2PAModule.h"
#include "Provenance/Data/AssetDataC2PA.h"
#include "Provenance/Data/AssetDataSerializationUtils.h"
#include "Provenance/Interface/Asset/IUnrealAssetProvenanceManager.h"
#include "Provenance/Store/WorkingStoreUtils.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/Object.h"
#include "UObject/UObjectGlobals.h"

namespace UE::ProvenanceC2PA::LogAssetProvenanceDetail
{
static const TCHAR* DescribeFindError(AssetProvenance::EFindProvenanceErrorCode InErrorCode)
{
	static_assert(static_cast<int32>(AssetProvenance::EFindProvenanceErrorCode::Count) == 3, "Describe the new error code.");
	switch (InErrorCode)
	{
	case AssetProvenance::EFindProvenanceErrorCode::NoProvenance:
		return TEXT("it carries no provenance data");
	case AssetProvenance::EFindProvenanceErrorCode::OwnedByAnotherObject:
		return TEXT("another object in its package carries the provenance data");
	case AssetProvenance::EFindProvenanceErrorCode::GenericError:
		return TEXT("its provenance data could not be read");
	default:
		checkNoEntry();
		return TEXT("");
	}
}

/** @return The C2PA data InAsset carries, or unset with the reason already logged. */
static TOptional<FAssetDataC2PA> ReadAssetData(UObject& InAsset)
{
	using namespace AssetProvenance;

	IUnrealAssetProvenanceManager& ProvenanceAccess = IAssetProvenanceModule::Get().GetProvenanceAccess();
	const TValueOrError<TSharedRef<IUnrealAssetProvenance>, FFindProvenanceError> Found = ProvenanceAccess.FindProvenance(InAsset);
	if (Found.HasError())
	{
		const TCHAR* const Reason = DescribeFindError(Found.GetError().ErrorCode);
		UE_LOGF(LogProvenanceC2PA, Display, "'%ls' has no C2PA data to log: %ls.", *InAsset.GetPathName(), Reason);
		return {};
	}

	const IUnrealAssetProvenance& Provenance = *Found.GetValue();
	if (Provenance.GetStandardIdentifier() != StandardIdentifier)
	{
		UE_LOGF(LogProvenanceC2PA, Display, "'%ls' carries %ls provenance data, not C2PA.",
			*InAsset.GetPathName(), *Provenance.GetStandardIdentifier().ToString()
			);
		return {};
	}

	const TUniquePtr<IDataProvenance> Copy = Provenance.CopyProvenanceData();
	if (!Copy)
	{
		UE_LOGF(LogProvenanceC2PA, Warning, "Could not copy the C2PA data of '%ls'. It may be in an edit scope.", *InAsset.GetPathName());
		return {};
	}

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Copy->Save(Writer);

	FMemoryReader Reader(Bytes);
	FAssetDataC2PA AssetData;
	if (!AssetDataSerializationUtils::LoadAssetData(Reader, AssetData))
	{
		UE_LOGF(LogProvenanceC2PA, Warning, "Could not read back the C2PA data of '%ls'.", *InAsset.GetPathName());
		return {};
	}

	return AssetData;
}

static void LogParentArchiveJson(const FString& InAssetPath, const TArray<uint8>& InParentArchive)
{
	if (InParentArchive.IsEmpty())
	{
		UE_LOGF(LogProvenanceC2PA, Display, "'%ls' has no signed or imported C2PA manifest store yet.", *InAssetPath);
		return;
	}

	const FSettingsSnapshotC2PA Settings = FProvenanceC2PAModule::GetChecked().GetSettingsSnapshot();
	C2paFFI::C2paContext* const Context = C2paContextUtils::CreateWorkingStoreReadContext(Settings.Context, Settings.Trust);
	if (!Context)
	{
		return;
	}
	ON_SCOPE_EXIT { C2paFFI::c2pa_free(Context); };

	FString StoreJson;
	if (WorkingStoreUtils::ReadWorkingStoreJson(*Context, InParentArchive, StoreJson))
	{
		UE_LOGF(LogProvenanceC2PA, Display, "C2PA manifest store of '%ls': %ls", *InAssetPath, *StoreJson);
	}
}

static void LogAssetProvenance(const TArray<FString>& InArgs)
{
	if (InArgs.Num() != 1)
	{
		UE_LOGF(LogProvenanceC2PA, Display, "Usage: c2pa.LogAssetProvenance <ObjectPath>, e.g. /Game/Folder/Asset.Asset");
		return;
	}

	// Registered whether or not the library loaded, so it must not reach the library when it did not.
	if (!FProvenanceC2PAModule::IsLibraryAvailable())
	{
		UE_LOGF(LogProvenanceC2PA, Warning, "The C2PA library is not loaded; content credentials are unavailable.");
		return;
	}

	UObject* const Asset = LoadObject<UObject>(nullptr, *InArgs[0]);
	if (!Asset)
	{
		UE_LOGF(LogProvenanceC2PA, Warning, "Could not load '%ls'.", *InArgs[0]);
		return;
	}

	const TOptional<FAssetDataC2PA> AssetData = ReadAssetData(*Asset);
	if (!AssetData)
	{
		return;
	}

	LogParentArchiveJson(Asset->GetPathName(), AssetData->ParentIngredientArchive);
}

static FAutoConsoleCommand LogAssetProvenanceCommand(
	TEXT("c2pa.LogAssetProvenance"),
	TEXT("Logs the signed or imported C2PA manifest store of an asset as JSON. Unsigned edits are not included. ")
	TEXT("Takes the asset's object path, e.g. /Game/Folder/Asset.Asset."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&LogAssetProvenance)
	);
}

#endif // WITH_C2PA
