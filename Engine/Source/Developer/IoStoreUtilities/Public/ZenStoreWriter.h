// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Async.h"
#include "Async/Future.h"
#include "Async/EventCount.h"
#include "Compression/CompressedBuffer.h"
#include "Compression/OodleDataCompression.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/StringFwd.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "HAL/CriticalSection.h"
#include "HAL/Platform.h"
#include "IO/IoDispatcher.h"
#include "Serialization/PackageStore.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Optional.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeRWLock.h"
#include "PackageStoreWriter.h"
#include "Serialization/AsyncLoading2.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/PackageWriter.h"
#include "Tasks/Task.h"
#include "Templates/RefCounting.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

class FAssetRegistryState;
class FCompressedBuffer;
class FIoBuffer;
class FLargeMemoryWriter;
class FSharedBuffer;
class ITargetPlatform;
struct FFileRegion;
class FCbAttachment;
class FCbPackage;
class FCbWriter;
class FPackageStoreOptimizer;
class FPackageStorePackage;
class FZenFileSystemManifest;
namespace UE { class FZenStoreHttpClient; }
namespace UE::Cook { class ICookArtifactView; }
struct FZenFileSystemManifestEntry;
template <typename FuncType> class TFunction;

/** 
 * A PackageStoreWriter that saves cooked packages for use by IoStore, and stores them in the Zen storage service.
 */
class FZenStoreWriter
	: public IPackageStoreWriter
{
public:
	IOSTOREUTILITIES_API FZenStoreWriter(	const FString& OutputPath, 
											const FString& MetadataDirectoryPath, 
											const ITargetPlatform* TargetPlatform,
											TSharedRef<UE::Cook::ICookArtifactView> CookArtifactReader);

	IOSTOREUTILITIES_API ~FZenStoreWriter();

	static IOSTOREUTILITIES_API bool CanUse();

	/** Identify as a implmenter of this class from the IPackageStoreWriter api. */
	virtual FZenStoreWriter* AsZenStoreWriter() override
	{
		return this;
	};

	virtual void SetCooker(UE::PackageWriter::Private::ICookerInterface* CookerInterface) override;

	typedef TUniqueFunction<EPackageWriterResult(FBeginCacheForCookedPlatformDataInfo& Info)> 
		FDeprecatedBeginCacheCallback;
	typedef TUniqueFunction<void(UObject* SourceObject,
		const TRefCountPtr<UE::Cook::IDeterminismHelper>& DeterminismHelper)>
		FDeprecatedRegisterDeterminismHelperCallback;
	UE_DEPRECATED(5.7, "Use SetCooker instead")
	void SetBeginCacheCallback(FDeprecatedBeginCacheCallback&&)
	{
	}
	UE_DEPRECATED(5.7, "Use SetCooker instead")
	void SetRegisterDeterminismHelperCallback(FDeprecatedRegisterDeterminismHelperCallback&&)
	{
	}

	using ZenHostInfo = FCookStoreInfo;

	virtual FCapabilities GetCapabilities() const override
	{
		FCapabilities Result;
		Result.bDeterminismDebug = Cooker ? Cooker->IsDeterminismDebug() : false;
		return Result;
	}

	virtual bool InternalTryReadClassesOfExportsInUnloadedPackage(FName PackageName,
		TMap<FString, FString>& OutObjectPathToClassPath) const override
	{
		return Cooker ? Cooker->InternalTryReadClassesOfExportsInUnloadedPackage(PackageName, OutObjectPathToClassPath) : false;
	}

	virtual FCookCapabilities GetCookCapabilities() const override
	{
		FCookCapabilities Result;
		Result.bDiffModeSupported = true;
		Result.bOplogAttachments = true;
		Result.bShaderMapDependencies = true;
		Result.bIgnorePathLengthLimits = true;
		Result.HeaderFormat = EPackageHeaderFormat::ZenPackageSummary;
		return Result;
	}

	IOSTOREUTILITIES_API ZenHostInfo GetHostInfo() const;
	virtual bool GetCookStoreInfo(FCookStoreInfo& OutInfo) const override
	{
		OutInfo = GetHostInfo();
		return true;
	}

	IOSTOREUTILITIES_API virtual void BeginPackage(const FBeginPackageInfo& Info) override;
	IOSTOREUTILITIES_API virtual void CommitPackage(FCommitPackageInfo&& Info) override;

	IOSTOREUTILITIES_API virtual void WritePackageData(const FPackageInfo& Info, FLargeMemoryWriter& ExportsArchive, const TArray<FFileRegion>& FileRegions) override;
	IOSTOREUTILITIES_API virtual void WriteAdditionalFile(const FAdditionalFileInfo& Info, const FIoBuffer& FileData) override;
	IOSTOREUTILITIES_API virtual void WriteLinkerAdditionalData(const FLinkerAdditionalDataInfo& Info, const FIoBuffer& Data, const TArray<FFileRegion>& FileRegions) override;
	IOSTOREUTILITIES_API virtual void WritePackageTrailer(const FPackageTrailerInfo& Info, const FIoBuffer& Data) override;


	IOSTOREUTILITIES_API virtual void WriteBulkData(const FBulkDataInfo& Info, const FIoBuffer& BulkData, const TArray<FFileRegion>& FileRegions) override;
	IOSTOREUTILITIES_API virtual void WriteBulkDataPayloadInfo(FName PackageName, FBulkDataPayloadInfo&& PayloadInfo) override;

	IOSTOREUTILITIES_API virtual void RegisterDeterminismHelper(UObject* SourceObject,
		const TRefCountPtr<UE::Cook::IDeterminismHelper>& DeterminismHelper) override;

	/**
	 * Write ue.projectstore and, for a sharded cook, establish the shard as a clone of the group base, so that the cook
	 * artifact reader, which connects to the oplog named in ue.projectstore right after this, finds the previous cook's
	 * output before Initialize decides between a full and an incremental build. Only the cook coordinator creates the
	 * shard; a cook worker on the shared sandbox opens the one the coordinator established.
	 */
	IOSTOREUTILITIES_API void InitializeConnection(bool bIsCookCoordinator = true);
	IOSTOREUTILITIES_API virtual void Initialize(const FCookInfo& Info) override;
	IOSTOREUTILITIES_API virtual void BeginCook(const FCookInfo& Info) override;
	IOSTOREUTILITIES_API virtual void EndCook(const FCookInfo& Info) override;

	IOSTOREUTILITIES_API virtual void GetEntries(TFunction<void(TArrayView<const FPackageStoreEntryResource>, TArrayView<const FOplogCookInfo>)>&& Callback) override;
	IOSTOREUTILITIES_API virtual bool TryReadEntry(FName PackageName,
		TFunctionRef<void(const FPackageStoreEntryResource& Entry, const FOplogCookInfo& CookInfo)> Reader) override;

	DECLARE_DERIVED_EVENT(FZenStoreWriter, IPackageStoreWriter::FEntryCreatedEvent, FEntryCreatedEvent);
	virtual FEntryCreatedEvent& OnEntryCreated() override
	{
		return EntryCreatedEvent;
	}
	DECLARE_DERIVED_EVENT(FZenStoreWriter, IPackageStoreWriter::FCommitEvent, FCommitEvent);
	virtual FCommitEvent& OnCommit() override
	{
		return CommitEvent;
	}
	DECLARE_DERIVED_EVENT(FZenStoreWriter, IPackageStoreWriter::FMarkUpToDateEvent, FMarkUpToDateEvent);
	virtual FMarkUpToDateEvent& OnMarkUpToDate() override
	{
		return MarkUpToDateEvent;
	}

	IOSTOREUTILITIES_API void WriteIoStorePackageData(const FPackageInfo& Info, const FIoBuffer& PackageData, const FPackageStoreEntryResource& PackageStoreEntry, const TArray<FFileRegion>& FileRegions);

	IOSTOREUTILITIES_API virtual void PopulateOplog(const FAssetRegistryState& PreviousState,
		int32& OutNumPackagesInOplog) override;
	IOSTOREUTILITIES_API virtual void UpdateLastReferenceDateAndPruneStaleOps(
		UE::Cook::Artifact::FUpdateOplogPackagesContext& OplogContext) override;
	IOSTOREUTILITIES_API virtual TArray<FName> GetOplogPackageNames() override;
	IOSTOREUTILITIES_API virtual FCbObject GetOplogAttachment(FName PackageName, FUtf8StringView AttachmentKey) override;
	IOSTOREUTILITIES_API virtual void GetOplogAttachments(TArrayView<FName> PackageNames,
		TArrayView<FUtf8StringView> AttachmentKeys,
		TUniqueFunction<void(FName PackageName, FUtf8StringView AttachmentKey, FCbObject&& Attachment)>&& Callback) override;
	IOSTOREUTILITIES_API virtual void GetBaseGameOplogAttachments(TArrayView<FName> PackageNames,
		TArrayView<FUtf8StringView> AttachmentKeys,
		TUniqueFunction<void(FName PackageName, FUtf8StringView AttachmentKey, FCbObject&& Attachment)>&& Callback) override;
	IOSTOREUTILITIES_API virtual ECommitStatus GetCommitStatus(FName PackageName) override;

	IOSTOREUTILITIES_API virtual void RemoveCookedPackages(TArrayView<const FName> PackageNamesToRemove) override;
	IOSTOREUTILITIES_API virtual void RemoveCookedPackages() override;
	IOSTOREUTILITIES_API virtual void UpdatePackageModifiedStatus(FUpdatePackageModifiedStatusContext& Context) override;
	IOSTOREUTILITIES_API bool GetPreviousCookedBytes(const FPackageInfo& Info, FPreviousCookedBytesData& OutData) override;
	IOSTOREUTILITIES_API void CompleteExportsArchiveForDiff(FPackageInfo& Info, FLargeMemoryWriter& ExportsArchive) override;
	IOSTOREUTILITIES_API virtual EPackageWriterResult BeginCacheForCookedPlatformData(FBeginCacheForCookedPlatformDataInfo& Info) override;
	IOSTOREUTILITIES_API virtual TFuture<FCbObject> WriteMPCookMessageForPackage(FName PackageName) override;
	IOSTOREUTILITIES_API virtual void DiscardMPCookMessageForPackage(FName PackageName) override;
	IOSTOREUTILITIES_API virtual bool TryReadMPCookMessageForPackage(FName PackageName, FCbObjectView Message) override;
	IOSTOREUTILITIES_API virtual void AppendOp(FName KeyName, FCbObject Payload) override;
	IOSTOREUTILITIES_API virtual EIoErrorCode TryGetOplogEntry(FUtf8StringView KeyName, FCbObject& OutEntry) override;
	/** Package-store shader dependencies from the authoritative package save. An empty array clears them. */
	IOSTOREUTILITIES_API virtual bool SetPackageShaderMapHashes(FName PackageName, TArray<FShaderHash>&& Hashes) override;
	IOSTOREUTILITIES_API virtual TIoStatusOr<uint64> AppendCookArtifact(FCbPackage&& OpEntry) override;
	/** Append a cook artifact or retirement with retained references and ready bodies where needed. */
	IOSTOREUTILITIES_API TIoStatusOr<uint64> AppendOp(FCbPackage OpEntry);

	virtual TMap<FName, TRefCountPtr<FPackageHashes>>& GetPackageHashes() override
	{
		return AllPackageHashes;
	}

private:
	struct FBulkDataEntry
	{
		UE::Tasks::TTask<FCompressedBuffer> CompressedPayload;
		FBulkDataInfo Info;
		FCbObjectId ChunkId;
		TArray<FFileRegion> FileRegions;
		bool IsValid = false;
	};

	struct FPackageDataEntry
	{
		~FPackageDataEntry();

		UE::Tasks::TTask<FCompressedBuffer> CompressedPayload;
		FPackageInfo Info;
		FCbObjectId ChunkId;
		TUniquePtr<FPackageStorePackage> OptimizedPackage;
		TArray<FFileRegion> FileRegions;
		bool IsValid = false;
	};

	struct FFileDataEntry
	{
		UE::Tasks::TTask<FCompressedBuffer> CompressedPayload;
		FAdditionalFileInfo Info;
		FString ZenManifestServerPath;
		FString ZenManifestClientPath;
	};

	/**
	 * The results of a package's commit that are reported per package. A part is left unset if the commit did not
	 * produce it.
	 */
	struct FCommitResult
	{
		/** The entry the commit wrote to the oplog. */
		TOptional<FPackageStoreEntryResource> OplogEntry;
		TArray<FOplogCookInfo::FAttachment> OplogAttachments;
		/** Filenames of the additional files written for the package. */
		TArray<FString> AdditionalFiles;
		TRefCountPtr<FPackageHashes> PackageHashes;
	};

	struct FPendingPackageState
	{
		~FPendingPackageState();

		FName PackageName;
		TArray<FPackageDataEntry> PackageData;
		TOptional<TArray<FShaderHash>> ShaderMapHashes;
		/** Stores info about the IoChunk (.ubulk/.upntl/.m.ubulk) */
		TArray<FBulkDataEntry> BulkData;
		/** Stores info about each bulkdata payload in the Iochunks */
		TArray<FBulkDataPayloadInfo> BulkDataPayloadInfo;
		TArray<FFileDataEntry> FileData;
		TRefCountPtr<FPackageHashes> PackageHashes;
		/** Non-null if and only if bProvidePerPackageResults. Fulfilled when the commit finishes. */
		TUniquePtr<TPromise<FCommitResult>> CommitResultPromise;

		FIoBuffer GetInlineBulkData(uint16 MultiOutputIndex) const
		{
			return InlineBulkData.IsValidIndex(MultiOutputIndex) ? InlineBulkData[MultiOutputIndex] : FIoBuffer();
		}

		/** Cooked inline bulkdata payloads (FBulkDataInfo::AppendToExports) for each MultiOutputIndex */
		TArray<FIoBuffer> InlineBulkData;

		/** Solely for use in DiffOnly mode */
		uint64 OriginalHeaderSize = 0;
		TUniquePtr<FPackageStorePackage> PreOptimizedPackage;
	};

	FPendingPackageState& GetPendingPackage(const FName& PackageName)
	{
		FScopeLock _(&PackagesCriticalSection);
		TUniquePtr<FPendingPackageState>& Package = PendingPackages.FindChecked(PackageName);
		checkf(Package.IsValid(), TEXT("Trying to retrieve non-pending package '%s'"), *PackageName.ToString());
		return *Package;
	}
	
	FPendingPackageState& AddPendingPackage(const FName& PackageName);
	
	TUniquePtr<FPendingPackageState> RemovePendingPackage(const FName& PackageName)
	{
		FScopeLock _(&PackagesCriticalSection);
		return PendingPackages.FindAndRemoveChecked(PackageName);
	}

	FCbPackage CreateReferencedSetOpPackage();
	FCbPackage CreateProjectMetaDataOpPackage(const ANSICHAR* MetadataOplogKeyName);
	void DropInheritedPostCookOps();
	void CreateProjectMetaData(FCbPackage& Pkg, FCbWriter& PackageObj);
	void WriteManifestEntryToPackageWriter(FCbPackage& Pkg, FCbWriter& PackageObj,
		const FZenFileSystemManifestEntry& Entry) const;
	void BroadcastCommit(IPackageStoreWriter::FCommitEventArgs& EventArgs);
	void BroadcastMarkUpToDate(IPackageStoreWriter::FMarkUpToDateEventArgs& EventArgs);
	struct FZenCommitInfo;

	void CommitPackageInternal(FZenCommitInfo&& CommitInfo);
	/**
	 * Record a package that was committed to the oplog by a different process, so that queries about it that use cached
	 * data - TryReadEntry, GetCommitStatus, GetOplogAttachments - are correct.
	 *
	 * CookInfo.Attachments[].Key must come from FZenStoreHttpClient::FindOrAddAttachmentId, not an arbitrary pointer.
	 */
	void AddCommittedEntryFromOtherProcess(FPackageStoreEntryResource&& Entry, FOplogCookInfo&& CookInfo);
	FCbAttachment CreateAttachment(FSharedBuffer Buffer) const;
	FCbAttachment CreateAttachment(FIoBuffer Buffer) const;
	FString GetProjectStorePath() const;
	void WriteProjectStoreFile();

	FCriticalSection								PackagesCriticalSection;
	TMap<FName, TUniquePtr<FPendingPackageState>>	PendingPackages;
	TUniquePtr<UE::FZenStoreHttpClient>	HttpClient;
	bool IsLocalConnection = true;

	TSharedRef<UE::Cook::ICookArtifactView>		CookArtifactReader;
	const ITargetPlatform&				TargetPlatform;
	const FName							TargetPlatformFName;
	FString								ProjectId;
	FString								ParentProjectId;
	FString								ParentOplogId;
	FString								OplogId;
	FString								BaseOplogId;
	FString								OplogShardId;
	FString								OutputPath;
	FString								MetadataDirectoryPath;
	TMap<FName, TRefCountPtr<FPackageHashes>> AllPackageHashes;
	/**
	 * Result of each package's most recent commit, held until WriteMPCookMessageForPackage collects it or
	 * DiscardMPCookMessageForPackage releases it. Only populated when bProvidePerPackageResults. Not locked;
	 * CommitPackage and those two functions must be called from the same thread.
	 */
	TMap<FName, TFuture<FCommitResult>> PackageCommitResults;

	TUniquePtr<FPackageStoreOptimizer>	PackageStoreOptimizer;
	
	FRWLock								EntriesLock;
	TArray<FPackageStoreEntryResource>	PackageStoreEntries;
	TArray<FOplogCookInfo>				CookedPackagesInfo;
	TMap<FName, int32>					PackageNameToIndex;
	/**
	 * Disk paths of the additional files in each package's current oplog entry that hold only a server path (no content
	 * in ZenServer), keyed by package name; they are read from disk. Guarded by EntriesLock.
	 */
	TMap<FName, TArray<FString>>		LooseAdditionalFiles;

	UE::FMutex				ZenFileSystemManifestMutex;
	TUniquePtr<FZenFileSystemManifest>	ZenFileSystemManifest;

	UE::PackageWriter::Private::ICookerInterface* Cooker = nullptr;

	std::atomic<int32>					NumCommitPending;
	UE::FEventCount						CommitPendingEvent;
	FEntryCreatedEvent					EntryCreatedEvent;
	FCriticalSection					CommitEventCriticalSection;
	FCommitEvent						CommitEvent;
	FMarkUpToDateEvent					MarkUpToDateEvent;

	ICookedPackageWriter::FCookInfo::ECookMode CookMode;

	FOodleDataCompression::ECompressor			Compressor;				
	FOodleDataCompression::ECompressionLevel	CompressionLevel;	
	
	bool								bInitialized;
	bool								bInitializedConnection;
	bool								bProvidePerPackageResults;
	// Only the cook coordinator establishes and selects the shard; cook workers on the shared sandbox open it.
	bool								bOwnsCookShard;
	// Set once the shard is the group base (reused as the base, or selected at EndCook); it is then written in place.
	bool								bCookShardSelected;

	/** Write the message that WriteMPCookMessageForPackage sends for a commit with the given results. */
	static FCbObject ComposeMPCookMessage(const FCommitResult& CommitResult);
	/** Read a message written by ComposeMPCookMessage. Returns false if any part of it was malformed. */
	static bool TryParseMPCookMessage(FCbObjectView Message, FCommitResult& OutCommitResult);
	static void StaticInit();
	static bool IsReservedOplogKey(FUtf8StringView Key);
	static TArray<const UTF8CHAR*>		ReservedOplogKeys;
};
