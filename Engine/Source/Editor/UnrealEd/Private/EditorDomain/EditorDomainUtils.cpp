// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorDomain/EditorDomainUtils.h"

#include "Algo/AnyOf.h"
#include "Algo/BinarySearch.h"
#include "Algo/IsSorted.h"
#include "Algo/Unique.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/PackageReader.h"
#include "Async/ParallelFor.h"
#include "Containers/DirectoryTree.h"
#include "Cooker/CookDependencyContext.h"
#include "Cooker/CookArtifact.h"
#include "Cooker/CookPackageArtifacts.h"
#include "Cooker/EditorCookHost.h"
#include "Cooker/TargetDomainUtils.h"
#include "DerivedDataBuildDefinition.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataCacheRecord.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataValue.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/StaticMesh.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Hash/Blake3.h"
#include "Interfaces/IPluginManager.h"
#include "IO/IoHash.h"
#include "Memory/SharedBuffer.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageAccessTracking.h"
#include "Misc/PackageAccessTrackingOps.h"
#include "Misc/PackagePath.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/StringBuilder.h"
#include "Modules/ModuleManager.h"
#include "Serialization/BulkDataRegistry.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/PackageWriterToSharedBuffer.h"
#include "String/ParseTokens.h"
#include "Templates/Function.h"
#include "Trace/Trace.h"
#include "Trace/Trace.inl"
#include "UObject/CoreRedirects.h"
#include "UObject/ObjectResource.h"
#include "UObject/ObjectVersion.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/UObjectIterator.h"

#if !defined(EDITORDOMAINTIMEPROFILERTRACE_ENABLED)
#if UE_TRACE_ENABLED && !UE_BUILD_SHIPPING
#define EDITORDOMAINTIMEPROFILERTRACE_ENABLED 1
#else
#define EDITORDOMAINTIMEPROFILERTRACE_ENABLED 0
#endif
#endif

#define CUSTOM_EDITORDOMAINTIMER_LOG Cpu

#if EDITORDOMAINTIMEPROFILERTRACE_ENABLED
#define SCOPED_EDITORDOMAINTIMER_TEXT(TimerName) TRACE_CPUPROFILER_EVENT_SCOPE_TEXT_ON_CHANNEL(TimerName, CpuChannel)
#define SCOPED_EDITORDOMAINTIMER(TimerName) TRACE_CPUPROFILER_EVENT_SCOPE_ON_CHANNEL(TimerName, CpuChannel)
#define SCOPED_CUSTOM_EDITORDOMAINTIMER(TimerName) UE_TRACE_LOG_SCOPED_T(CUSTOM_EDITORDOMAINTIMER_LOG, TimerName, CpuChannel)
#define ADD_CUSTOM_EDITORDOMAINTIMER_META(TimerName, Key, Value) << TimerName.Key(Value)
#define SCOPED_EDITORDOMAINTIMER_CNT(TimerName)
#else
#define SCOPED_EDITORDOMAINTIMER_TEXT(TimerName)
#define SCOPED_EDITORDOMAINTIMER(TimerName)
#define SCOPED_CUSTOM_EDITORDOMAINTIMER(TimerName)
#define ADD_CUSTOM_EDITORDOMAINTIMER_META(TimerName, Key, Value)
#define SCOPED_EDITORDOMAINTIMER_CNT(TimerName)
#endif

UE_TRACE_EVENT_BEGIN(CUSTOM_EDITORDOMAINTIMER_LOG, EditorDomain_TrySavePackage, NoSync)
UE_TRACE_EVENT_FIELD(UE::Trace::WideString, PackageName)
UE_TRACE_EVENT_END()

#if ENABLE_COOK_STATS
namespace UE::EditorDomain::CookStats
{

FCookStats::FDDCResourceUsageStats Usage;
void Register()
{
	FCookStatsManager::CookStatsCallbacks.AddLambda([](FCookStatsManager::AddStatFuncRef AddStat)
		{
			Usage.LogStats(AddStat, TEXT("EditorDomain.Usage"), TEXT("Package"));
		});
}

}
#endif

namespace UE::EditorDomain
{
	
struct FSaveStoreResultToText
{
	ESaveStorageResult Code;
	FUtf8StringView Text;
};

const FUtf8StringView SaveStoreResultInvalidText = UTF8TEXTVIEW("InvalidCode");
const FSaveStoreResultToText SaveStoreResultToText[]
{
	{ ESaveStorageResult::Valid,					UTF8TEXTVIEW("Valid") },
	{ ESaveStorageResult::UnexpectedClass,			UTF8TEXTVIEW("UnexpectedClass") },
	{ ESaveStorageResult::UnexpectedCustomVersion,	UTF8TEXTVIEW("UnexpectedCustomVersion") },
	{ ESaveStorageResult::BulkDataTooLarge,			UTF8TEXTVIEW("BulkDataTooLarge") },
	{ ESaveStorageResult::InvalidCode,				SaveStoreResultInvalidText },
};

FUtf8StringView LexToUtf8(ESaveStorageResult Result)
{
	for (const FSaveStoreResultToText& ResultToText : SaveStoreResultToText)
	{
		if (Result == ResultToText.Code)
		{
			return ResultToText.Text;
		}
	}
	return SaveStoreResultInvalidText;
}

ESaveStorageResult SaveStorageResultFromString(FUtf8StringView Text)
{
	for (const FSaveStoreResultToText& ResultToText : SaveStoreResultToText)
	{
		if (Text == ResultToText.Text)
		{
			return ResultToText.Code;
		}
	}
	return ESaveStorageResult::InvalidCode;
}

int64 GMaxBulkDataSize = -1;

// Identifier of the CacheBuckets for EditorDomain tables
const TCHAR* EditorDomainPackageBucketName = TEXT("EditorDomainPackage");
const TCHAR* BulkDataListBucketName = TEXT("BulkDataList");
const TCHAR* BulkDataPayloadIdBucketName = TEXT("BulkDataPayloadId");

void StorageInitialize()
{
	double MaxBulkDataSize = 64 * 1024;
	GConfig->GetDouble(TEXT("EditorDomain"), TEXT("MaxBulkDataSize"), MaxBulkDataSize, GEditorIni);
	GMaxBulkDataSize = static_cast<uint64>(MaxBulkDataSize);

	COOK_STAT(UE::EditorDomain::CookStats::Register());
}

UE::DerivedData::FCacheKey GetEditorDomainPackageKey(const FIoHash& EditorDomainHash)
{
	static UE::DerivedData::FCacheBucket EditorDomainPackageCacheBucket(EditorDomainPackageBucketName);
	return UE::DerivedData::FCacheKey{EditorDomainPackageCacheBucket, EditorDomainHash };
}

static UE::DerivedData::FCacheKey GetBulkDataListKey(FName PackageName, const FIoHash& EditorDomainHash)
{
	static UE::DerivedData::FCacheBucket BulkDataListBucket(BulkDataListBucketName);

	// Include the package name in the key. The EditorDomainHash covers the package contents but not
	// its name, so byte-identical duplicates of a package (e.g. branch copies made in revision
	// control) would otherwise share a single record while writing package-specific values into it
	// (the cached list embeds the package name and package-name-salted bulkdata identifiers),
	// making the record's contents dependent on which duplicate wrote last. The name is lowercased
	// so the key is invariant to the casing with which the package name was encountered.
	// Bump to orphan all existing records when the semantics of the cached values change without a
	// serialized format change (e.g. how bulkdata identifiers or embedded package names are derived).
	static constexpr FGuid BulkDataListSchemaVersion(TEXT("7D3FBE0F-4C51-42E8-9A66-1B0DC28E5A34"));

	FString PackageNameString = PackageName.ToString();
	PackageNameString.ToLowerInline();
	FBlake3 Builder;
	Builder.Update(&BulkDataListSchemaVersion, sizeof(BulkDataListSchemaVersion));
	Builder.Update(&EditorDomainHash.GetBytes(), sizeof(EditorDomainHash.GetBytes()));
	Builder.Update(*PackageNameString, PackageNameString.Len() * sizeof(TCHAR));
	return UE::DerivedData::FCacheKey{ BulkDataListBucket, Builder.Finalize() };
}

static UE::DerivedData::FCacheKey GetBulkDataPayloadIdKey(const FIoHash& PackageAndGuidHash)
{
	static UE::DerivedData::FCacheBucket BulkDataPayloadIdBucket(BulkDataPayloadIdBucketName);
	return UE::DerivedData::FCacheKey{ BulkDataPayloadIdBucket, PackageAndGuidHash };
}

static UE::DerivedData::FValueId GetBulkDataValueId()
{
	static UE::DerivedData::FValueId Id = UE::DerivedData::FValueId::FromName(ANSITEXTVIEW("Value"));
	return Id;
}

void RequestEditorDomainPackage(const FPackagePath& PackagePath,
	const FIoHash& EditorDomainHash, UE::DerivedData::ECachePolicy SkipFlags, UE::DerivedData::IRequestOwner& Owner,
	UE::DerivedData::FOnCacheGetComplete&& Callback)
{
	using namespace UE::DerivedData;

	ICache& Cache = GetCache();
	checkf((SkipFlags & (~ECachePolicy::SkipData)) == ECachePolicy::None,
		TEXT("SkipFlags should only contain ECachePolicy::Skip* flags"));

	// Set the CachePolicy to only query from local; we do not want to wait for download from remote.
	// Downloading from remote is done in batch  see FRequestCluster::StartAsync.
	// But set the CachePolicy to store into remote. This will cause the CacheStore to push
	// any existing local value into upstream storage and refresh the last-used time in the upstream.
	ECachePolicy CachePolicy = SkipFlags | ECachePolicy::Local | ECachePolicy::StoreRemote;
	Cache.Get({{{PackagePath.GetDebugName()}, GetEditorDomainPackageKey(EditorDomainHash), CachePolicy}}, Owner, MoveTemp(Callback));
}

/** Stores data from SavePackage in accessible fields */
class FEditorDomainPackageWriter final : public TPackageWriterToSharedBuffer<FBasePackageWriter>
{
public:
	// IPackageWriter
	virtual FCapabilities GetCapabilities() const override
	{
		FCapabilities Result;
		Result.bDeclareRegionForEachAdditionalFile = true;
		return Result;
	}

	/** Deserialize the CustomVersions out of the PackageFileSummary that was serialized into the header */
	bool TryGetClassesAndVersions(TArray<FName>& OutImportedClasses, FCustomVersionContainer& OutVersions)
	{
		FMemoryReaderView HeaderArchive(SavedRecord.Packages[0].Buffer.GetView());
		FPackageReader PackageReader;
		if (!PackageReader.OpenPackageFile(&HeaderArchive))
		{
			return false;
		}

		OutVersions = PackageReader.GetPackageFileSummary().GetCustomVersionContainer();
		if (!PackageReader.ReadImportedClasses(OutImportedClasses))
		{
			return false;
		}
		return true;
	}

	struct FAttachment
	{
		FSharedBuffer Buffer;
		UE::DerivedData::FValueId ValueId;
	};
	/** The Buffer+Id for each section making up the EditorDomain's copy of the package */
	TConstArrayView<FAttachment> GetAttachments() const
	{
		return Attachments;
	}

	uint64 GetBulkDataSize() const
	{
		return BulkDataSize;
	}

	uint64 GetFileSize() const
	{
		return FileSize;
	}

protected:
	virtual void CommitPackageInternal(FPackageWriterRecords::FPackage&& Record,
		const FCommitPackageInfo& Info) override
	{
		// CommitPackage is called below with these options
		check(Info.Attachments.Num() == 0);
		check(Info.Status == IPackageWriter::ECommitStatus::Success);
		check(Info.WriteOptions == IPackageWriter::EWriteOptions::Write);
		if (Record.AdditionalFiles.Num() > 0)
		{
			// WriteAdditionalFile is only used when saving cooked packages or for SidecarDataToAppend
			// We don't handle cooked, and SidecarDataToAppend is not yet used by anything.
			// To implement this we will need to
			// 1) Add a segment argument to IPackageWriter::FAdditionalFileInfo
			// 2) Create MetaData for the EditorDomain package
			// 3) Save the sidecar segment as a separate Attachment.
			// 4) List sidecar segment and appended-to-exportsarchive segments in the metadata.
			// 5) Change FEditorDomainPackageSegments to have a separate way to request the sidecar segment.
			// 6) Handle EPackageSegment::PayloadSidecar in FEditorDomain::OpenReadPackage by returning an archive configured to deserialize the sidecar segment.
			unimplemented();
		}
		
		// EditorDomain save does not support multi package outputs
		checkf(Record.Packages.Num() == 1, TEXT("Multioutput not supported"));
		FPackageWriterRecords::FWritePackage& Package = Record.Packages[0];

		TArray<FSharedBuffer> AttachmentBuffers;
		for (const FFileRegion& FileRegion : Package.Regions)
		{
			checkf(FileRegion.Type == EFileRegionType::None, TEXT("Does not support FileRegion types other than None."));
		}
		check(Package.Buffer.GetSize() > 0); // Header+Exports segment is non-zero in length
		AttachmentBuffers.Add(Package.Buffer);

		BulkDataSize = 0;
		for (const FBulkDataRecord& BulkRecord : Record.BulkDatas)
		{
			checkf(BulkRecord.Info.BulkDataType == IPackageWriter::FBulkDataInfo::AppendToExports ||
				BulkRecord.Info.BulkDataType == IPackageWriter::FBulkDataInfo::BulkSegment,
				TEXT("Does not support BulkData types other than AppendToExports and BulkSegment."));

			const uint8* BufferStart = reinterpret_cast<const uint8*>(BulkRecord.Buffer.GetData());
			uint64 SizeFromRegions = 0;
			for (const FFileRegion& FileRegion : BulkRecord.Regions)
			{
				checkf(FileRegion.Type == EFileRegionType::None,
					TEXT("Does not support FileRegion types other than None."));
				checkf(FileRegion.Offset + FileRegion.Length <= BulkRecord.Buffer.GetSize(),
					TEXT("FileRegions in WriteBulkData were outside of the range of the BulkData's size."));
				check(FileRegion.Length > 0); // SavePackage must not call WriteBulkData with empty bulkdatas

				AttachmentBuffers.Add(FSharedBuffer::MakeView(BufferStart + FileRegion.Offset,
					FileRegion.Length, BulkRecord.Buffer));
				SizeFromRegions += FileRegion.Length;
			}
			checkf(SizeFromRegions == BulkRecord.Buffer.GetSize(), TEXT("Expects all BulkData to be in a region."));
			BulkDataSize += BulkRecord.Buffer.GetSize();
		}
		for (const FLinkerAdditionalDataRecord& AdditionalRecord : Record.LinkerAdditionalDatas)
		{
			const uint8* BufferStart = reinterpret_cast<const uint8*>(AdditionalRecord.Buffer.GetData());
			uint64 SizeFromRegions = 0;
			for (const FFileRegion& FileRegion : AdditionalRecord.Regions)
			{
				checkf(FileRegion.Type == EFileRegionType::None,
					TEXT("Does not support FileRegion types other than None."));
				checkf(FileRegion.Offset + FileRegion.Length <= AdditionalRecord.Buffer.GetSize(),
					TEXT("FileRegions in WriteLinkerAdditionalData were outside of the range of the Data's size."));
				check(FileRegion.Length > 0); // SavePackage must not call WriteLinkerAdditionalData with empty regions

				AttachmentBuffers.Add(FSharedBuffer::MakeView(BufferStart + FileRegion.Offset,
					FileRegion.Length, AdditionalRecord.Buffer));
				SizeFromRegions += FileRegion.Length;
			}
			checkf(SizeFromRegions == AdditionalRecord.Buffer.GetSize(),
				TEXT("Expects all LinkerAdditionalData to be in a region."));
			BulkDataSize += AdditionalRecord.Buffer.GetSize();
		}
		checkf(Record.PackageTrailers.Num() <= 1, TEXT("MultiOutput not supported"));
		if (Record.PackageTrailers.Num() == 1)
		{
			FPackageTrailerRecord& PackageTrailer = Record.PackageTrailers[0];
			const uint8* BufferStart = reinterpret_cast<const uint8*>(PackageTrailer.Buffer.GetData());
			int64 BufferSize = PackageTrailer.Buffer.GetSize();
			AttachmentBuffers.Add(FSharedBuffer::MakeView(BufferStart, BufferSize));
			BulkDataSize += BufferSize;
		}

		// We use a counter for ValueIds rather than hashes of the Attachments. We do this because
		// some attachments may be identical, and Attachments are not allowed to have identical ValueIds.
		// We need to keep the duplicate copies of identical payloads because BulkDatas were written into
		// the exports with offsets that expect all attachment segments to exist in the segmented archive.
		auto IntToValueId = [](uint32 Value)
		{
			alignas(decltype(Value)) UE::DerivedData::FValueId::ByteArray Bytes{};
			static_assert(sizeof(Bytes) >= sizeof(Value), "We are storing an integer counter in the Bytes array");
			// The ValueIds are sorted as an array of bytes, so the bytes of the integer must be written big-endian
			for (int ByteIndex = 0; ByteIndex < sizeof(Value); ++ByteIndex)
			{
				Bytes[sizeof(Bytes) - 1 - ByteIndex] = static_cast<uint8>(Value & 0xff);
				Value >>= 8;
			}
			return UE::DerivedData::FValueId(Bytes);
		};

		uint32 AttachmentIndex = 1; // 0 is not a valid value for IntToValueId
		Attachments.Reserve(AttachmentBuffers.Num());
		FileSize = 0;
		for (const FSharedBuffer& Buffer : AttachmentBuffers)
		{
			Attachments.Add(FAttachment{ Buffer, IntToValueId(AttachmentIndex++) });
			FileSize += Buffer.GetSize();
		}

		// Our Attachments are views into SharedBuffers that are stored on the Record. Keep those SharedBuffers
		// alive until we are done with them. We also need access to Record.Packages[0] later.
		SavedRecord = MoveTemp(Record);
	}

private:
	TArray<FAttachment> Attachments;
	FPackageWriterRecords::FPackage SavedRecord;
	uint64 FileSize = 0;
	uint64 BulkDataSize = 0;
};

static FGuid IoHashToGuid(const FIoHash& Hash)
{
	const uint32* HashInts = reinterpret_cast<const uint32*>(Hash.GetBytes());
	return FGuid(HashInts[0], HashInts[1], HashInts[2], HashInts[3]);
}

void ValidateEditorDomainDeterminism(FName PackageName, bool bStorageResultValid,
	FEditorDomainPackageWriter* PackageWriter, UE::DerivedData::FCacheGetResponse&& GetResponse);

bool TrySavePackage(UPackage* Package)
{
	using namespace UE::DerivedData;
	FEditorDomain* EditorDomain = FEditorDomain::Get();
	if (!EditorDomain)
	{
		return false;
	}

	FName PackageName = Package->GetFName();
	FString ErrorMessage;
	FPackageDigest PackageDigest = EditorDomain->GetPackageDigest(PackageName);
	if (!PackageDigest.IsSuccessful())
	{
		UE_LOGF(LogEditorDomain, Warning, "Could not save package to EditorDomain: %ls. Reason: %ls",
			*WriteToString<256>(PackageName), *PackageDigest.GetStatusString());
		return false;
	}
	if (!EnumHasAnyFlags(PackageDigest.DomainUse, EDomainUse::SaveEnabled))
	{
		UE_LOGF(LogEditorDomain, Verbose, "Skipping save of blocked package to EditorDomain: %ls.",
			*WriteToString<256>(PackageName));
		return false;
	}
	if (GMaxBulkDataSize >= 0 &&
		IBulkDataRegistry::Get().GetBulkDataResaveSize(PackageName) > static_cast<uint64>(GMaxBulkDataSize))
	{
		UE_LOGF(LogEditorDomain, Verbose, "Skipping save of package with new BulkData to EditorDomain: %ls.",
			*WriteToString<256>(PackageName));
		return false;
	}
	TOptional<FAssetPackageData> PackageData = IAssetRegistry::Get()->GetAssetPackageDataCopy(Package->GetFName());
	if (!PackageData)
	{
		UE_LOGF(LogEditorDomain, Verbose, "Could not save %ls to EditorDomain: It does not have An AssetPackageData in the AssetRegistry.",
			*WriteToString<256>(PackageName));
		return false;
	}
	COOK_STAT(auto Timer = UE::EditorDomain::CookStats::Usage.TimeSyncWork());

	UE_LOGF(LogEditorDomain, Verbose, "Saving to EditorDomain: %ls.", *WriteToString<256>(PackageName));

	SCOPED_CUSTOM_EDITORDOMAINTIMER(EditorDomain_TrySavePackage)
		ADD_CUSTOM_EDITORDOMAINTIMER_META(EditorDomain_TrySavePackage, PackageName, *WriteToString<256>(PackageName));

	uint32 SaveFlags = SAVE_NoError // Do not crash the SaveServer on an error
		| SAVE_BulkDataByReference	// EditorDomain saves reference bulkdata from the WorkspaceDomain rather than duplicating it
		| SAVE_Async				// SavePackage support for PackageWriter is only implemented with SAVE_Async
		;

	TArray<UObject*> PackageObjects;
	auto GetPackageObjects = [&PackageObjects, Package]() -> TArrayView<UObject*>
	{
		if (PackageObjects.IsEmpty())
		{
			GetObjectsWithPackage(Package, PackageObjects);
		}
		return PackageObjects;
	};
	if (GetEditorDomainSaveUnversioned())
	{
		// With some exceptions, EditorDomain packages are saved unversioned; 
		// editors request the appropriate version of the EditorDomain package matching their serialization version
		bool bSaveUnversioned = true;
		for (UObject* Object : GetPackageObjects())
		{
			UClass* Class = Object ? Object->GetClass() : nullptr;
			if (Class && Class->HasAnyClassFlags(CLASS_CompiledFromBlueprint))
			{
				// EDITOR_DOMAIN_TODO: Revisit this once we track package schemas
				// Packages with Blueprint class instances can not be saved unversioned,
				// as the Blueprint class's layout can change during the editor's lifetime,
				// and we don't currently have a way to keep track of the changing package schema
				bSaveUnversioned = false;
			}
		}
		SaveFlags |= bSaveUnversioned ? SAVE_Unversioned_Properties : 0;
	}

	FEditorDomainPackageWriter* PackageWriter = new FEditorDomainPackageWriter();
	IPackageWriter::FBeginPackageInfo BeginInfo;
	BeginInfo.PackageName = Package->GetFName();
	PackageWriter->BeginPackage(BeginInfo);
	FSavePackageContext SavePackageContext(nullptr /* TargetPlatform */, PackageWriter);
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Standalone;
	SaveArgs.SaveFlags = SaveFlags;
	SaveArgs.bSlowTask = false;
	SaveArgs.SavePackageContext = &SavePackageContext;
	FSavePackageResultStruct Result = GEditor->Save(Package, nullptr, TEXT("EditorDomainPackageWriter"), SaveArgs);
	if (Result.Result != ESavePackageResult::Success)
	{
		UE_LOGF(LogEditorDomain, Warning, "Could not save %ls to EditorDomain: SavePackage returned %d.",
					 *Package->GetName(), int(Result.Result));
		return false;
	}

	ICookedPackageWriter::FCommitPackageInfo Info;
	Info.Status = IPackageWriter::ECommitStatus::Success;
	Info.PackageName = Package->GetFName();
	Info.WriteOptions = IPackageWriter::EWriteOptions::Write;
	PackageWriter->CommitPackage(MoveTemp(Info));

	TArray<FName> SavedImportedClassPathNames;
	FCustomVersionContainer SavedCustomVersions;
	if (!PackageWriter->TryGetClassesAndVersions(SavedImportedClassPathNames, SavedCustomVersions))
	{
		UE_LOGF(LogEditorDomain, Warning, "Could not save %ls to EditorDomain: Could not read the PackageFileSummary from the saved bytes.",
			*Package->GetName());
		return false;
	}
	TArray<FTopLevelAssetPath> SavedImportedClassPaths;
	SavedImportedClassPaths.Reserve(SavedImportedClassPathNames.Num());
	for (FName ClassPathName : SavedImportedClassPathNames)
	{
		FTopLevelAssetPath ClassPath(WriteToString<256>(ClassPathName).ToView());
		if (!ClassPath.IsValid())
		{
			UE_LOGF(LogEditorDomain, Warning, "Could not save %ls to EditorDomain: It uses an importclass %ls that is not a TopLevelAssetPath.",
				*Package->GetName(), *ClassPathName.ToString());
			return false;
		}
		SavedImportedClassPaths.Add(ClassPath);
	}

	// Replace any Blueprint classes in SavedImportedClasses with their native base class, since only native classes
	// have class schemas and customversions that could change the custom versions. EditorDomain packages with blueprint
	// instances do not use unversioned properties and so do not need to be keyed to changes in the BP class they depend on.
	int32 NextClass = 0;
	bool bHasTriedPrecacheClassDigests = false;
	FClassDigestMap& ClassDigests = GetClassDigests();
	while (NextClass < SavedImportedClassPaths.Num())
	{
		{
			FReadScopeLock ClassDigestsScopeLock(ClassDigests.Lock);
			while (NextClass < SavedImportedClassPaths.Num())
			{
				FClassDigestData* ExistingData = ClassDigests.Map.Find(SavedImportedClassPaths[NextClass]);
				if (!ExistingData)
				{
					break;
				}
				SavedImportedClassPaths[NextClass] = ExistingData->ClosestNative;
				++NextClass;
			}
		}

		if (NextClass < SavedImportedClassPaths.Num())
		{
			if (bHasTriedPrecacheClassDigests)
			{
				UE_LOGF(LogEditorDomain, Warning, "Could not save %ls to EditorDomain: It constructed an instance of class %ls which which does not exist.",
					*Package->GetName(), *SavedImportedClassPaths[NextClass].ToString());
				return false;
			}
			// EDITORDOMAIN_TODO: Remove this !IsInGameThread check once FindObject no longer asserts if UE::IsSavingPackage()
			if (!IsInGameThread())
			{
				UE_LOGF(LogEditorDomain, Warning,
					"Could not save %ls to EditorDomain: It constructed an instance of a class %ls which is not yet saved in the EditorDomain, "
					"and we are not on the gamethread so we cannot add it.",
					*Package->GetName(), *SavedImportedClassPaths[NextClass].ToString());
				return false;
			}
			TConstArrayView<FTopLevelAssetPath> RemainingClasses =
				TConstArrayView<FTopLevelAssetPath>(SavedImportedClassPaths).RightChop(NextClass);
			PrecacheClassDigests(RemainingClasses);
			bHasTriedPrecacheClassDigests = true;
		}
	}

	ESaveStorageResult StorageResult = ESaveStorageResult::Valid;

	TArray<FTopLevelAssetPath> ImportedClassPaths;
	ImportedClassPaths.Reserve(PackageData->ImportedClasses.Num());
	for (FName ClassPathName : PackageData->ImportedClasses)
	{
		FTopLevelAssetPath ClassPath(WriteToString<256>(ClassPathName).ToView());
		if (ClassPath.IsValid())
		{
			ImportedClassPaths.Add(ClassPath);
		}
	}

	TSet<FTopLevelAssetPath> KnownImportedClasses;
	TSet<FGuid> KnownGuids;
	TArray<FGuid> ClassCustomVersions;
	{
		FReadScopeLock ClassDigestsScopeLock(ClassDigests.Lock);
		for (const TArray<FTopLevelAssetPath>* ClassPathArray : { &AsConst(ImportedClassPaths), &GetGlobalConstructClasses() })
		{
			for (const FTopLevelAssetPath ImportedClassPath : *ClassPathArray)
			{
				FClassDigestData* ExistingData = ClassDigests.Map.Find(ImportedClassPath);
				if (ExistingData)
				{
					// As above with SavedImportedClasses, we add the ClosestNative of each imported class instead of
					// the (possibly BlueprintGeneratedClass) itself
					KnownImportedClasses.Add(ExistingData->ClosestNative);
					for (const FTopLevelAssetPath& ConstructedClass : ExistingData->ConstructClasses)
					{
						KnownImportedClasses.Add(ConstructedClass);
					}
					ClassCustomVersions.Reset();
					FKnownCustomVersions::FindGuidsChecked(ClassCustomVersions, ExistingData->CustomVersionHandles);
					KnownGuids.Append(ClassCustomVersions);
				}
			}
		}
	}

	for (const FTopLevelAssetPath& ImportedClass : SavedImportedClassPaths)
	{
		if (!KnownImportedClasses.Contains(ImportedClass))
		{
			// Suggested debugging technique for this message: Add a conditional breakpoint on the packagename
			// at the start of LoadPackageInternal. After it gets hit, add a breakpoint in the constructor
			// of the ImportedClass.
			UE_LOGF(LogEditorDomain, Display, "Could not save %ls to EditorDomain: It uses an unexpected class. "
				"Optimized loading and incremental cooking will be disabled for this package.\n\t"
				"Find the class that added %ls and add it to its DeclareConstructClasses function.",
				*Package->GetName(), *ImportedClass.ToString());
			StorageResult = ESaveStorageResult::UnexpectedClass;
		}
	}

	if (StorageResult == ESaveStorageResult::Valid)
	{
		TConstArrayView<UE::AssetRegistry::FPackageCustomVersion> KnownCustomVersions = PackageDigest.CustomVersions.Get();
		for (const UE::AssetRegistry::FPackageCustomVersion& CustomVersion : KnownCustomVersions)
		{
			KnownGuids.Add(CustomVersion.Key);
		}
		TArray<FGuid> UnknownGuids;
		for (const FCustomVersion& CustomVersion : SavedCustomVersions.GetAllVersions())
		{
			if (!KnownGuids.Contains(CustomVersion.Key))
			{
				UnknownGuids.Add(CustomVersion.Key);
			}
		}
		if (!UnknownGuids.IsEmpty())
		{
			TMap<FGuid, UObject*> Culprits = FindCustomVersionCulprits(UnknownGuids, Package);
			TStringBuilder<256> VersionsText;
			for (const FGuid& CustomVersionGuid : UnknownGuids)
			{
				TOptional<FCustomVersion> CustomVersion = FCurrentCustomVersions::Get(CustomVersionGuid);
				UObject* Culprit = Culprits.FindOrAdd(CustomVersionGuid);
				VersionsText << TEXT("\n\tCustomVersion(Guid=") << CustomVersionGuid << TEXT(", Name=")
					<< (CustomVersion ? *CustomVersion->GetFriendlyName().ToString() : TEXT("<Unknown>"))
					<< TEXT("): Used by ")
					<< (Culprit ? *Culprit->GetClass()->GetPathName() : TEXT("<CulpritUnknown>"));
			}

			// Suggested debugging technique for this message: SetNextStatement back to beginning of the function,
			// add a conditional breakpoint in FArchive::UsingCustomVersion with Key.A == 0x<FirstHexWordFromGuid>
			UE_LOGF(LogEditorDomain, Display, "Could not save %ls to EditorDomain: It uses an unexpected custom version. "
				"Optimized loading and incremental cooking will be disabled for this package. "
				"Modify the classes/structs to call Ar.UsingCustomVersion(Guid) in Serialize or DeclareCustomVersions.%ls",
				*Package->GetName(), VersionsText.ToString());
			StorageResult = ESaveStorageResult::UnexpectedCustomVersion;
		}
	}

	if (StorageResult == ESaveStorageResult::Valid && 
		GMaxBulkDataSize >= 0 && PackageWriter->GetBulkDataSize() > static_cast<uint64>(GMaxBulkDataSize))
	{
		// TODO EditorDomain MeshDescription: We suppress the warning if the package includes a MeshDescription;
		// MeshDescriptions do not yet detect the need for a bulkdata resave until save serialization.
		bool bDisplayAsWarning = !Algo::AnyOf(GetPackageObjects(), [](UObject* Object)
			{
				return Object->IsA<UStaticMesh>();
			});

		FString Message = FString::Printf(TEXT("Could not save package to EditorDomain because BulkData size is too large. ")
			TEXT("Package=%s, BulkDataSize=%" UINT64_FMT ", EditorDomain.MaxBulkDataSize=%" INT64_FMT)
			TEXT("\n\tWe did not detect this until after trying to save the package, which is bad for performance. Resave the package ")
			TEXT("or debug why the size was not detected by the BulkDataRegistry."),
			*WriteToString<256>(PackageName), PackageWriter->GetBulkDataSize(), GMaxBulkDataSize);
		if (bDisplayAsWarning)
		{
			UE_LOGF(LogEditorDomain, Display, "%ls", *Message);
		}
		else
		{
			UE_LOGF(LogEditorDomain, Verbose, "%ls", *Message);
		}
		StorageResult = ESaveStorageResult::BulkDataTooLarge;
	}

	bool bStorageResultValid = StorageResult == ESaveStorageResult::Valid;
	static bool bTestEditorDomainDeterminism = FParse::Param(FCommandLine::Get(), TEXT("testeditordomaindeterminism"));;
	if (bTestEditorDomainDeterminism)
	{
		FPackagePath PackagePath;
		FRequestOwner GetOwner(EPriority::Blocking);
		TOptional<FCacheGetResponse> GetResponse;
		verify(FPackagePath::TryFromPackageName(PackageName, PackagePath));
		RequestEditorDomainPackage(PackagePath, PackageDigest.Hash, ECachePolicy::None, GetOwner,
			[&GetResponse](FCacheGetResponse&& Response) { GetResponse.Emplace(MoveTemp(Response)); });
		GetOwner.Wait();
		if (!GetResponse || GetResponse->Status != EStatus::Ok)
		{
			return true;
		}
		ValidateEditorDomainDeterminism(PackageName, bStorageResultValid, PackageWriter, MoveTemp(*GetResponse));
		return true;
	}

	TCbWriter<16> MetaData;
	MetaData.BeginObject();
	uint64 FileSize = PackageWriter->GetFileSize();
	MetaData << "Valid" << bStorageResultValid;
	if (bStorageResultValid)
	{
		MetaData << "FileSize" << FileSize;
	}
	else
	{
		MetaData << "StorageResult" << LexToUtf8(StorageResult);
	}
	MetaData.EndObject();

	FCacheRecordBuilder RecordBuilder(GetEditorDomainPackageKey(PackageDigest.Hash));
	if (bStorageResultValid)
	{
		COOK_STAT(Timer.AddMiss(FileSize + MetaData.GetSaveSize()));

		uint64 TotalAttachmentSize = 0;
		for (const FEditorDomainPackageWriter::FAttachment& Attachment : PackageWriter->GetAttachments())
		{
			RecordBuilder.AddValue(Attachment.ValueId, Attachment.Buffer);
			TotalAttachmentSize += Attachment.Buffer.GetSize();
		}
		if (TotalAttachmentSize != FileSize)
		{
			UE_LOGF(LogEditorDomain, Warning,
				"Could not save %ls to EditorDomain due to TrySavePackage bug: size of all segments %" UINT64_FMT " is not equal to FileSize in metadata %" UINT64_FMT ".",
				*Package->GetName(), TotalAttachmentSize, FileSize);
			return false;
		}
	}
	else
	{
		COOK_STAT(Timer.AddMiss(MetaData.GetSaveSize()));
	}
	RecordBuilder.SetMeta(MetaData.Save().AsObject());
	FRequestOwner Owner(EPriority::Normal);
	GetCache().Put({ {{Package->GetName()}, RecordBuilder.Build()} }, Owner);
	Owner.KeepAlive();

	if (bStorageResultValid)
	{
		UE::Cook::FEditorCookHost Host;
		UE::Cook::FBuildResultDependenciesMap ExistingResultDependencies;
		UE::Cook::FIncrementalCookAttachments CookAttachments =
			UE::Cook::FIncrementalCookAttachments::Collect(
				Host, Package, nullptr /* TargetPlatform */, MoveTemp(ExistingResultDependencies),
				false /* bHasSaveResult */, TConstArrayView<FName>() /* UntrackedSoftPackageReferences */,
				nullptr /* GenerationHelper */, false /* bGenerated */, TArray<FName>(),
				true /* bOnlyReportedRuntimeDependencies */, UE::Cook::FImportsCheckerData(),
				TConstArrayView<UE::SavePackageUtilities::FPreloadDependency>(),
				TConstArrayView<UE::Cook::FReplicatedLogData>());
		UE::Cook::Artifact::FAppendPackageMetaDataContext Context;
		CookAttachments.AppendCommitAttachments(Context);
		if (Context.HasEntries())
		{
			UE::TargetDomain::CommitEditorDomainCookAttachments(Package->GetFName(), Context);
		}
	}
	return true;
}

void ValidateEditorDomainDeterminism(FName PackageName, bool bStorageResultValid,
	FEditorDomainPackageWriter* PackageWriter, UE::DerivedData::FCacheGetResponse&& GetResponse)
{
	using namespace UE::DerivedData;

	FCacheRecord& Record = GetResponse.Record;

	const FCbObject& MetaData = Record.GetMeta();
	bool bPreviousStorageResultValid = MetaData["Valid"].AsBool(false);
	auto LogHeaderWarning = [PackageName]()
	{
		UE_LOGF(LogEditorDomain, Warning, "Indeterminism detected in EditorDomain save of %ls.", *PackageName.ToString());
	};

	if (bPreviousStorageResultValid != bStorageResultValid)
	{
		LogHeaderWarning();
		UE_LOGF(LogEditorDomain, Display, "\tStorageResultValid not equal. Previous: %ls, Current: %ls",
			*LexToString(bPreviousStorageResultValid), *LexToString(bStorageResultValid));
		return;
	}
	if (!bStorageResultValid)
	{
		// Nothing further to test; we ignore the PackageWriter data and write an empty record in this case.
		return;
	}

	TConstArrayView<FValueWithId> PreviousValues = Record.GetValues();
	TConstArrayView<FEditorDomainPackageWriter::FAttachment> CurrentValues = PackageWriter->GetAttachments();
	for (int32 SegmentIndex = 0; SegmentIndex < FMath::Max(PreviousValues.Num(), CurrentValues.Num()); ++SegmentIndex)
	{
		if (PreviousValues.Num() <= SegmentIndex || CurrentValues.Num() <= SegmentIndex)
		{
			LogHeaderWarning();
			UE_LOGF(LogEditorDomain, Display, "\tNumber of segments differ. Previous: %d, Current: %d",
				PreviousValues.Num(), CurrentValues.Num());
			return;
		}
		FSharedBuffer PreviousValue = PreviousValues[SegmentIndex].GetData().Decompress();
		FSharedBuffer CurrentValue = CurrentValues[SegmentIndex].Buffer;
		const uint8* PreviousBytes = reinterpret_cast<const uint8*>(PreviousValue.GetData());
		const uint8* CurrentBytes = reinterpret_cast<const uint8*>(CurrentValue.GetData());
		uint64 MinNumBytes = FMath::Min(PreviousValue.GetSize(), CurrentValue.GetSize());
		for (uint64 ByteIndex = 0; ByteIndex < MinNumBytes; ByteIndex++)
		{
			if (PreviousBytes[ByteIndex] != CurrentBytes[ByteIndex])
			{
				LogHeaderWarning();
				UE_LOGF(LogEditorDomain, Display, "\tBytes differ in Segment %d, Offset %" UINT64_FMT ". Previous: %d, Current: %d",
					SegmentIndex, ByteIndex, PreviousBytes[ByteIndex], CurrentBytes[ByteIndex]);
				return;
			}
		}
		if (MinNumBytes < PreviousValue.GetSize() || MinNumBytes < CurrentValue.GetSize())
		{
			LogHeaderWarning();
			UE_LOGF(LogEditorDomain, Display, "\tSegment sizes differ in Segment %d. Previous: %" UINT64_FMT ", Current: %" UINT64_FMT ".",
				SegmentIndex, PreviousValue.GetSize(), CurrentValue.GetSize());
			return;
		}
	}

	// All bytes identical
}

void GetBulkDataList(FName PackageName, UE::DerivedData::IRequestOwner& Owner, TUniqueFunction<void(FSharedBuffer Buffer)>&& Callback)
{
	IPackageDigestCache* DigestCache = IPackageDigestCache::Get();
	FPackageDigest PackageDigest = DigestCache
		? DigestCache->GetPackageDigest(PackageName)
		: CalculatePackageDigest(IAssetRegistry::GetChecked(), PackageName);
	if (!PackageDigest.IsSuccessful())
	{
		Callback(FSharedBuffer());
		return;
	}

	if (!EnumHasAnyFlags(PackageDigest.DomainUse, EDomainUse::LoadEnabled))
	{
		Callback(FSharedBuffer());
		return;
	}

	using namespace UE::DerivedData;
	ICache& Cache = GetCache();
	Cache.Get({{{WriteToString<128>(PackageName)}, GetBulkDataListKey(PackageName, PackageDigest.Hash)}}, Owner,
		[InnerCallback = MoveTemp(Callback)](FCacheGetResponse&& Response)
		{
			bool bOk = Response.Status == EStatus::Ok;
			InnerCallback(bOk ? Response.Record.GetValue(GetBulkDataValueId()).GetData().Decompress() : FSharedBuffer());
		});
}

void PutBulkDataList(FName PackageName, FSharedBuffer Buffer)
{
	IPackageDigestCache* DigestCache = IPackageDigestCache::Get();
	FPackageDigest PackageDigest = DigestCache
		? DigestCache->GetPackageDigest(PackageName)
		: CalculatePackageDigest(IAssetRegistry::GetChecked(), PackageName);
	if (!PackageDigest.IsSuccessful())
	{
		return;
	}

	if (!EnumHasAnyFlags(PackageDigest.DomainUse, EDomainUse::SaveEnabled))
	{
		return;
	}

	using namespace UE::DerivedData;
	ICache& Cache = GetCache();
	FRequestOwner Owner(EPriority::Normal);
	FCacheRecordBuilder RecordBuilder(GetBulkDataListKey(PackageName, PackageDigest.Hash));
	RecordBuilder.AddValue(GetBulkDataValueId(), Buffer);
	Cache.Put({{{WriteToString<128>(PackageName)}, RecordBuilder.Build()}}, Owner);
	Owner.KeepAlive();
}

FIoHash GetPackageAndGuidHash(const FIoHash& PackageHash, const FGuid& BulkDataId)
{
	FBlake3 Builder;
	Builder.Update(&PackageHash.GetBytes(), sizeof(PackageHash.GetBytes()));
	Builder.Update(&BulkDataId, sizeof(BulkDataId));
	return Builder.Finalize();
}

void GetBulkDataPayloadId(FName PackageName, const FGuid& BulkDataId, UE::DerivedData::IRequestOwner& Owner,
	TUniqueFunction<void(FSharedBuffer Buffer)>&& Callback)
{
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	AssetRegistry.WaitForPackage(PackageName.ToString());
	TOptional<FAssetPackageData> PackageData = AssetRegistry.GetAssetPackageDataCopy(PackageName);
	if (!PackageData)
	{
		return;
	}
	FIoHash PackageAndGuidHash = GetPackageAndGuidHash(PackageData->GetPackageSavedHash(), BulkDataId);

	using namespace UE::DerivedData;
	ICache& Cache = GetCache();
	Cache.Get({{{WriteToString<192>(PackageName, TEXT("/"), BulkDataId)}, GetBulkDataPayloadIdKey(PackageAndGuidHash)}},
		Owner,
		[InnerCallback = MoveTemp(Callback)](FCacheGetResponse&& Response)
		{
			bool bOk = Response.Status == EStatus::Ok;
			InnerCallback(bOk ? Response.Record.GetValue(GetBulkDataValueId()).GetData().Decompress() : FSharedBuffer());
		});
}

void PutBulkDataPayloadId(FName PackageName, const FGuid& BulkDataId, FSharedBuffer Buffer)
{
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	AssetRegistry.WaitForPackage(PackageName.ToString());
	TOptional<FAssetPackageData> PackageData = AssetRegistry.GetAssetPackageDataCopy(PackageName);
	if (!PackageData)
	{
		return;
	}
	FIoHash PackageAndGuidHash = GetPackageAndGuidHash(PackageData->GetPackageSavedHash(), BulkDataId);

	using namespace UE::DerivedData;
	ICache& Cache = GetCache();
	FRequestOwner Owner(EPriority::Normal);
	FCacheRecordBuilder RecordBuilder(GetBulkDataPayloadIdKey(PackageAndGuidHash));
	RecordBuilder.AddValue(GetBulkDataValueId(), Buffer);
	Cache.Put({{{WriteToString<128>(PackageName)}, RecordBuilder.Build()}}, Owner);
	Owner.KeepAlive();
}

} // namespace UE::EditorDomain
