// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoChunkId.h"
#include "Misc/PackagePath.h"
#include "Serialization/PackageWriterToSharedBuffer.h"
#include "Templates/SharedPointer.h"

#define UE_API COOKER_API

class FAssetRegistryState;
class FAsyncIODelete;
class FLargeMemoryWriter;
class FLooseFilesCookArtifactView;
class FMD5;
class ITargetPlatform;
template <typename ReferencedType> class TRefCountPtr;
namespace UE::Cook { class FCookSandbox; }
namespace UE::Cook { struct FCookSandboxConvertCookedPathToPackageNameContext; }

/** A CookedPackageWriter that saves cooked packages in separate .uasset,.uexp,.ubulk files in the Saved\Cooked\[Platform] directory. */
class FLooseCookedPackageWriter : public TPackageWriterToSharedBuffer<FBaseCookedPackageWriter>
{
public:
	using Super = TPackageWriterToSharedBuffer<FBaseCookedPackageWriter>;

	UE_API FLooseCookedPackageWriter(const FString& OutputPath, const FString& MetadataDirectoryPath,
		const ITargetPlatform* TargetPlatform, FAsyncIODelete& InAsyncIODelete,
		UE::Cook::FCookSandbox& InSandboxFile, TSharedRef<FLooseFilesCookArtifactView> CookArtifactReader);
	UE_API ~FLooseCookedPackageWriter();

	virtual void SetCooker(UE::PackageWriter::Private::ICookerInterface* CookerInterface) override
	{
		Cooker = CookerInterface;
	}

	virtual bool InternalTryReadClassesOfExportsInUnloadedPackage(FName PackageName,
		TMap<FString, FString>& OutObjectPathToClassPath) const override
	{
		return Cooker ? Cooker->InternalTryReadClassesOfExportsInUnloadedPackage(PackageName, OutObjectPathToClassPath) : false;
	}

	virtual FCapabilities GetCapabilities() const override
	{
		FCapabilities Result = Super::GetCapabilities();
		Result.bDeterminismDebug = Cooker ? Cooker->IsDeterminismDebug() : false;
		return Result;
	}

	virtual FCookCapabilities GetCookCapabilities() const override
	{
		FCookCapabilities Result = Super::GetCookCapabilities();
		Result.bDiffModeSupported = true;
		return Result;
	}

	UE_API virtual void BeginPackage(const FBeginPackageInfo& Info) override;
	UE_API virtual int64 GetExportsFooterSize() override;

	UE_API virtual FDateTime GetPreviousCookTime() const override;
	UE_API virtual void RegisterDeterminismHelper(UObject* SourceObject,
		const TRefCountPtr<UE::Cook::IDeterminismHelper>& DeterminismHelper) override;
	UE_API virtual void Initialize(const FCookInfo& Info) override;
	UE_API virtual void BeginCook(const FCookInfo& Info) override;
	UE_API virtual void EndCook(const FCookInfo& Info) override;
	UE_API virtual void PopulateOplog(const FAssetRegistryState& PreviousState, int32& OutNumOplogPackages) override;
	UE_API virtual void UpdateLastReferenceDateAndPruneStaleOps(
		UE::Cook::Artifact::FUpdateOplogPackagesContext& OplogContext) override;
	UE_API virtual TArray<FName> GetOplogPackageNames() override;
	UE_API virtual FCbObject GetOplogAttachment(FName PackageName, FUtf8StringView AttachmentKey) override;
	UE_API virtual void GetOplogAttachments(TArrayView<FName> PackageNames,
		TArrayView<FUtf8StringView> AttachmentKeys,
		TUniqueFunction<void(FName PackageName, FUtf8StringView AttachmentKey, FCbObject&& Attachment)>&& Callback) override;
	UE_API virtual void GetBaseGameOplogAttachments(TArrayView<FName> PackageNames,
		TArrayView<FUtf8StringView> AttachmentKeys,
		TUniqueFunction<void(FName PackageName, FUtf8StringView AttachmentKey, FCbObject&& Attachment)>&& Callback) override;
	UE_API virtual ECommitStatus GetCommitStatus(FName PackageName) override;
	UE_API virtual void RemoveCookedPackages(TArrayView<const FName> PackageNamesToRemove) override;
	UE_API virtual void RemoveCookedPackages() override;
	UE_API virtual TFuture<FCbObject> WriteMPCookMessageForPackage(FName PackageName) override;
	UE_API virtual bool TryReadMPCookMessageForPackage(FName PackageName, FCbObjectView Message) override;
	UE_API virtual bool GetPreviousCookedBytes(const FPackageInfo& Info, FPreviousCookedBytesData& OutData) override;
	UE_API virtual void CompleteExportsArchiveForDiff(FPackageInfo& Info, FLargeMemoryWriter& ExportsArchive) override;
	UE_API virtual EPackageWriterResult BeginCacheForCookedPlatformData(FBeginCacheForCookedPlatformDataInfo& Info) override;

	UE_API virtual void CommitPackageInternal(FPackageWriterRecords::FPackage&& BaseRecord, const FCommitPackageInfo& Info) override;
	UE_API virtual FPackageWriterRecords::FPackage* ConstructRecord() override;

	static EPackageExtension BulkDataTypeToExtension(FBulkDataInfo::EType BulkDataType);

private:

	struct FOplogChunkInfo
	{
		FString RelativeFileName;
		FIoChunkId ChunkId;
	};

	struct FOplogPackageInfo
	{
		FName PackageName;
		TArray<FOplogChunkInfo, TInlineAllocator<1>> PackageDataChunks;
		TArray<FOplogChunkInfo> BulkDataChunks;
	};

	/* Delete the sandbox directory (asynchronously) in preparation for a clean cook */
	void DeleteSandboxDirectory();
	/** Searches the disk for all the cooked files in the sandbox. Stores results in PackageNameToCookedFiles. */
	void GetAllCookedFiles();
	void FindAndDeleteCookedFilesForPackages(TConstArrayView<FName> PackageNames);

	void RemoveCookedPackagesByPackageName(TArrayView<const FName> PackageNamesToRemove, bool bRemoveRecords);
	
	void UpdateManifest(const FPackageWriterRecords::FPackage& Record);
	void WriteOplogEntry(FCbWriter& Writer, const FOplogPackageInfo& PackageInfo);
	bool ReadOplogEntry(FOplogPackageInfo& PackageInfo, const FCbFieldView& Field);

	UE_API TMap<FName, TRefCountPtr<FPackageHashes>>& GetPackageHashes() override;

	TSharedRef<FLooseFilesCookArtifactView> CookArtifactReader;

	// If EWriteOptions::ComputeHash is not set, the package will not get added to this.
	TMap<FName, TRefCountPtr<FPackageHashes>> AllPackageHashes;

	TMap<FName, TArray<FString>> PackageNameToCookedFiles;
	/** CommitPackage can be called in parallel if using recursive save, so we need a lock for shared containers used during CommitPackage */
	FCriticalSection PackageHashesLock;
	FCriticalSection OplogLock;
	FString OutputPath;
	FString MetadataDirectoryPath;
	const ITargetPlatform& TargetPlatform;
	TMap<FName, FOplogPackageInfo> Oplog;
	UE::Cook::FCookSandbox& SandboxFile;
	FAsyncIODelete& AsyncIODelete;
	UE::PackageWriter::Private::ICookerInterface* Cooker = nullptr;
	bool bLegacyIterativeSharedBuild = false;
	bool bProvidePerPackageResults = false;
};

#undef UE_API
