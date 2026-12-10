// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Cooker/CookDeterminismHelper.h"
#include "HAL/CriticalSection.h"
#include "Misc/Optional.h"
#include "Serialization/PackageWriter.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#define UE_API COOKER_API

class UObject;
class FCbFieldView;
class FCbWriter;
namespace UE::Cook::Artifact { struct FAppendPackageMetaDataContext; }

namespace UE::Cook
{

class FDeterminismManager;
struct FExportDeterminismData;
struct FPackageDeterminismData;

/**
 * Helper for FDeterminismManager: the context object that is passed to IDeterminismHelper ConstructDiagnostics
 * functions.
 */
struct FDeterminismConstructDiagnosticsContext : public IDeterminismConstructDiagnosticsContext
{
public:
	UE_API FDeterminismConstructDiagnosticsContext(FExportDeterminismData& InExportData);

	UE_API virtual const ITargetPlatform* GetTargetPlatform() override;
	UE_API virtual void AddDiagnostic(FUtf8StringView DiagnosticName, const FCbField& Value) override;

	UE_API virtual bool FullDDCKeysRequested() const override;

public:
	FExportDeterminismData& ExportData;
};

/**
 * Helper for FDeterminismManager: the data about the a UObject export that is passed
 * to IDeterminismHelper OnPackageModified functions. Also serves as the container
 * for all diagnostic data gathered by the manager for an export.
 */
struct FExportDeterminismData : public IDeterminismModifiedExportContext
{
public:
	UE_API FExportDeterminismData(FPackageDeterminismData& InPackageData, UObject* InExport);

	UE_API virtual bool IsModified() override;
	UE_API virtual bool IsPrimaryAsset() override;
	UE_API virtual const ITargetPlatform* GetTargetPlatform() override;
	UE_API virtual const TMap<FUtf8String, FCbField>& GetOldDiagnostics() override;
	UE_API virtual const TMap<FUtf8String, FCbField>& GetNewDiagnostics() override;
	UE_API virtual IDeterminismModifiedPackageContext& GetPackageContext() override;
	UE_API virtual FString GetCompareText() override;

	UE_API virtual void AppendLog(FStringView LogText) override;
	UE_API virtual void AppendDiagnostics() override;

	UE_API void AddOldDiagnostic(FUtf8StringView DiagnosticName, const FCbField& Value);
	UE_API void AddNewDiagnostic(FUtf8StringView DiagnosticName, const FCbField& Value);
	UE_API void Sort();
public:
	TMap<FUtf8String, FCbField> OldDiagnostics;
	TMap<FUtf8String, FCbField> NewDiagnostics;
	FStringBuilderBase* Logger = nullptr;
	TArray<TRefCountPtr<IDeterminismHelper>> DeterminismHelpers;
	FPackageDeterminismData& PackageData;
	UObject* Export = nullptr;
	bool bPrimaryAsset = false;
	bool bModified = false;
	bool bSortDirty = true;
	bool bAppendedDiagnostics = false;
};

/**
 * Helper for FDeterminismManager: the data about the package that is passed
 * to IDeterminismHelper OnPackageModified functions. Also serves as the container
 * for all diagnostic data gathered by the manager for a package.
 */
struct FPackageDeterminismData : public IDeterminismModifiedPackageContext
{
public:
	UE_API FPackageDeterminismData(FDeterminismManager& InOwner);

	UE_API virtual const ITargetPlatform* GetTargetPlatform() override;
	UE_API virtual const TSet<UObject*>& GetModifiedExports() override;
	UE_API virtual UObject* GetPrimaryAsset() override;
	UE_API virtual const IDeterminismModifiedExportContext& GetExportContext(UObject* Export) override;

	UE_API bool IsEmpty();
	UE_API void Sort();
	UE_API FExportDeterminismData& FindOrAddExportData(UObject* Object);
public:
	TMap<UObject*, TUniquePtr<FExportDeterminismData>> Exports;
	TSet<UObject*> ModifiedExports;
	/** Held by FDeterminismManager while it reads or writes this package's data. */
	FCriticalSection Lock;
	FDeterminismManager* Owner = nullptr; // non-null after constructor
	UPackage* Package = nullptr;
	ICookedPackageWriter* OplogProvider = nullptr;
	UObject* PrimaryAsset = nullptr;
	const ITargetPlatform* TargetPlatform = nullptr;
	bool bOplogAvailable = false;
	bool bModified = false;
	bool bSortDirty = true;
};

/**
 * Manager that receives the diagnostics from IDeterminismHelpers declared in UObject PreSave
 * functions, and saves/loads them as attachments to the package in the oplog, and calls the
 * DeterminismHelpers callback functions when a package is found to be unexpectedly modified.
 * Thread-safe: any number of packages can be saving at once, each tracked from BeginPackage to EndPackage.
 */
class FDeterminismManager
{
public:
	UE_API FDeterminismManager();

	UE_API void BeginPackage(UPackage* InPackage, const ITargetPlatform* TargetPlatform,
		ICookedPackageWriter* InOplogProvider);
	/** Adds the helper to the package of SourceObject. Ignored if that package is not between Begin and EndPackage. */
	UE_API void RegisterDeterminismHelper(UObject* SourceObject,
		const TRefCountPtr<IDeterminismHelper>& DeterminismHelper);
	UE_API void RecordPackageModified(FName PackageName, UObject* PrimaryAsset);
	UE_API void RecordExportModified(FName PackageName, const FString& ExportPathName);
	UE_API FString GetPackageDiagnosticsAsText(FName PackageName);
	UE_API void AppendCommitAttachments(Artifact::FAppendPackageMetaDataContext& Context);
	UE_API void EndPackage(UPackage* InPackage);

private:
	TSharedPtr<FPackageDeterminismData> FindPackageData(FName PackageName);
	void FetchOldDiagnostics(FPackageDeterminismData& PackageData);
	bool TrySave(FPackageDeterminismData& PackageData, FCbWriter& Writer);
	bool TryLoad(FPackageDeterminismData& PackageData, FCbFieldView Field);

	FCriticalSection PackagesLock;
	TMap<FName, TSharedPtr<FPackageDeterminismData>> Packages;

	friend FDeterminismConstructDiagnosticsContext;
	friend FExportDeterminismData;
	friend FPackageDeterminismData;
};

} // namespace UE::Cook

#undef UE_API
