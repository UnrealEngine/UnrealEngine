// Copyright Epic Games, Inc. All Rights Reserved.

#include "OnDemandIoStore.h"

#include "Algo/Accumulate.h"
#include "Algo/AnyOf.h"
#include "Algo/RemoveIf.h"
#include "Algo/Transform.h"
#include "Async/UniqueLock.h"
#include "Containers/RingBuffer.h"
#include "Containers/StringConv.h"
#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IO/IoChunkEncoding.h"
#include "IO/IoContainerHeader.h"
#include "IO/IoStatus.h"
#include "IO/IoStoreOnDemand.h"
#include "Serialization/PackageStore.h"
#include "IasCache.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CoreDelegatesInternal.h"
#include "Misc/EncryptionKeyManager.h"
#include "Misc/Guid.h"
#include "Misc/PathViews.h"
#include "Misc/Paths.h"
#include "OnDemandConfig.h"
#include "OnDemandHttpClient.h"
#include "OnDemandHttpThread.h"
#include "OnDemandInstallCache.h"
#include "OnDemandContentInstaller.h"
#include "OnDemandIoDispatcherBackend.h"
#include "OnDemandPackageStoreBackend.h"
#include "ProfilingDebugging/AssetMetadataTrace.h"
#include "Serialization/MemoryReader.h"

#if !(UE_BUILD_SHIPPING|UE_BUILD_TEST)
#include "String/LexFromString.h"
#endif

///////////////////////////////////////////////////////////////////////////////
bool GIoStoreOnDemandTreatMissingChunksAsError = true;
static FAutoConsoleVariableRef CVar_IoStoreOnDemandTreatMissingChunksAsError(
	TEXT("iostore.TreatMissingOnDemandChunksAsError"),
	GIoStoreOnDemandTreatMissingChunksAsError,
	TEXT("Whether to treat missing chunks as error when installing on-demand content."),
	ECVF_ReadOnly
);

#if !UE_BUILD_SHIPPING
float GIoStoreOnDemandMinInstallDurationSeconds = 0.0f;
static FAutoConsoleVariableRef CVar_IoStoreOnDemandMinInstallDurationSeconds(
	TEXT("iostore.MinInstallDurationSeconds"),
	GIoStoreOnDemandMinInstallDurationSeconds,
	TEXT("Sets the minimum install duration in seconds.")
);

float GIoStoreOnDemandRestrictKibsPerSecond = 0.0f;
static FAutoConsoleVariableRef CVar_IoStoreOnDemandRestrictKibsPerSecond(
	TEXT("iostore.InstallRestrictedToKibs"),
	GIoStoreOnDemandRestrictKibsPerSecond,
	TEXT("After install delay to simulate a restricted throughput rate.")
);


FString GIoStoreBreakOnRequest = "";
static FAutoConsoleVariableRef CVar_IoStoreDebugBreakOnRequest(
		TEXT("iostore.DebugBreakOnRequest"),
		GIoStoreBreakOnRequest,
		TEXT("Debug break when we detect this package name."));
#endif

///////////////////////////////////////////////////////////////////////////////
namespace UE::IoStore
{

///////////////////////////////////////////////////////////////////////////////
namespace Private
{

///////////////////////////////////////////////////////////////////////////////
static FAnsiStringBuilderBase& GetChunkUrl(
	const FAnsiStringView& Host,
	const FOnDemandContainer& Container,
	const FOnDemandChunkEntry& Entry,
	FAnsiStringBuilderBase& OutUrl)
{
	OutUrl.Reset();
	if (Host.IsEmpty() == false)
	{
		OutUrl << Host;
	}

	if (!Container.ChunksDirectory.IsEmpty())
	{
		OutUrl << "/" << Container.ChunksDirectory;
	}

	const FString HashString = LexToString(Entry.Hash);
	OutUrl << "/" << HashString.Left(2) << "/" << HashString << ".iochunk";

	return OutUrl;
}

static FAnsiStringBuilderBase& GetChunkUrl(
	const FOnDemandContainer& Container,
	const FOnDemandChunkEntry& Entry,
	FAnsiStringBuilderBase& OutUrl)
{
	OutUrl.Reset();
	if (!Container.ChunksDirectory.IsEmpty())
	{
		OutUrl << "/" << Container.ChunksDirectory;
	}

	const FString HashString = LexToString(Entry.Hash);
	OutUrl << "/" << HashString.Left(2) << "/" << HashString << ".iochunk";

	return OutUrl;
}

///////////////////////////////////////////////////////////////////////////////
static TIoStatusOr<FIoBuffer> DecodeChunk(const FOnDemandChunkInfo& ChunkInfo, FMemoryView EncodedChunk)
{
	FIoChunkDecodingParams Params;
	Params.CompressionFormat = ChunkInfo.CompressionFormat();
	Params.EncryptionKey = ChunkInfo.EncryptionKey();
	Params.BlockSize = ChunkInfo.BlockSize();
	Params.TotalRawSize = ChunkInfo.RawSize();
	Params.RawOffset = 0;
	Params.EncodedOffset = 0;
	Params.EncodedBlockSize = ChunkInfo.Blocks();
	Params.BlockHash = ChunkInfo.BlockHashes();

	FIoBuffer OutRawChunk = FIoBuffer(ChunkInfo.RawSize());
	if (FIoChunkEncoding::Decode(Params, EncodedChunk, OutRawChunk.GetMutableView()) == false)
	{
		FIoStatus Status = FIoStatusBuilder(EIoErrorCode::ReadError)
			<< TEXT("Failed to decode container chunk");
		return Status;
	}

	return OutRawChunk;
}

///////////////////////////////////////////////////////////////////////////////
static TIoStatusOr<FSharedContainerHeader> DeserializeContainerHeader(const FOnDemandChunkInfo& ChunkInfo, FMemoryView EncodedHeaderChunk, bool bReadSoftRefs)
{
	TIoStatusOr<FIoBuffer> Chunk = DecodeChunk(ChunkInfo, EncodedHeaderChunk);
	if (Chunk.IsOk() == false)
	{
		return Chunk.Status();
	}

	FSharedContainerHeader OutHeader = MakeShared<FIoContainerHeader>();
	FMemoryReaderView Ar(Chunk.ValueOrDie().GetView());
	Ar << *OutHeader;
	if (bReadSoftRefs && OutHeader->SoftPackageReferencesSerialInfo.Size > 0)
	{
		if (OutHeader->SoftPackageReferencesSerialInfo.Offset < 0)
		{
			FIoStatus Status = FIoStatusBuilder(EIoErrorCode::ReadError)
				<< FString::Printf(TEXT("Invalid soft package reference offset '%" INT64_FMT "'"), OutHeader->SoftPackageReferencesSerialInfo.Offset);
			return Status;
		}
		if ((OutHeader->SoftPackageReferencesSerialInfo.Offset + OutHeader->SoftPackageReferencesSerialInfo.Size) > Ar.TotalSize())
		{
			FIoStatus Status = FIoStatusBuilder(EIoErrorCode::ReadError)
				<< FString::Printf(TEXT("Soft package reference offset '%" INT64_FMT "' and size '%" INT64_FMT "' will seek past the end of archive size '%" INT64_FMT "'"),
					OutHeader->SoftPackageReferencesSerialInfo.Offset,
					OutHeader->SoftPackageReferencesSerialInfo.Size,
					Ar.TotalSize());
			return Status;
		}
		Ar.Seek(OutHeader->SoftPackageReferencesSerialInfo.Offset);
		Ar << OutHeader->SoftPackageReferences;
	}
	Ar.Close();

	if (Ar.IsError() || Ar.IsCriticalError())
	{
		FIoStatus Status = FIoStatusBuilder(EIoErrorCode::FileNotOpen) << TEXT("Failed to serialize container header");
		return Status;
	}

	return OutHeader; 
}

///////////////////////////////////////////////////////////////////////////////
enum class EChunkCacheState : uint8
{
	None = 0,
	Cached,
	NotCached
};

struct FContainerInstallData
{
	TSet<FPackageId>				ResolvedPackageIds;
	TMap<uint32, EChunkCacheState>	ResolvedChunks;
	uint64							TotalSize = 0;
};

using FInstallData = TMap<FSharedOnDemandContainer, FContainerInstallData>;

enum class EBuildInstallDataOptions
{
	None = 0,
	IncludeSoftReferences = 1 << 0,
};
ENUM_CLASS_FLAGS(EBuildInstallDataOptions);

static FIoStatus BuildInstallData(
	const TSet<FSharedOnDemandContainer>& Containers,
	const TSet<FPackageId>& PackageIds,
	const EBuildInstallDataOptions Options,
	FInstallData& OutInstallData,
	TSet<FPackageId>& OutMissing)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandIoStore::BuildInstallData);

	OutInstallData.Reserve(Containers.Num());

	// For now we always download these required chunks
	for (const FSharedOnDemandContainer& Container : Containers)
	{
		FContainerInstallData& Data = OutInstallData.FindOrAdd(Container);

		for (int32 EntryIndex = 0; const FIoChunkId& ChunkId : Container->ChunkIds)
		{
			switch(ChunkId.GetChunkType())
			{
				case EIoChunkType::ExternalFile:
				case EIoChunkType::ShaderCodeLibrary:
				case EIoChunkType::ShaderCode:
				{
					Data.ResolvedChunks.Add(EntryIndex, EChunkCacheState::None);
					Data.TotalSize += Container->ChunkEntries[EntryIndex].EncodedSize;
				}
				default:
					break;
			}
			++EntryIndex;
		}
	}

	if (PackageIds.IsEmpty())
	{
		return EIoErrorCode::Ok;
	}

	// Traverse dependencies for each package ID
	TArray<FPackageId> ResolvedPackageIds;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandIoStore::ResolveDependencies);

		TRingBuffer<FPackageId> Queue;
		TSet<FPackageId>		Visitied;

		Visitied.Reserve(PackageIds.Num());
		Queue.Reserve(PackageIds.Num());
		for (const FPackageId& PackageId : PackageIds)
		{
			Queue.Add(PackageId);
		}

		FPackageStore& PackageStore = FPackageStore::Get();
		FPackageStoreReadScope _(PackageStore);

		while (!Queue.IsEmpty())
		{
			FPackageId PackageId = Queue.PopFrontValue();
			{
				FName		SourcePackageName;
				FPackageId	RedirectedToPackageId;
				if (PackageStore.GetPackageRedirectInfo(PackageId, SourcePackageName, RedirectedToPackageId))
				{
					PackageId = RedirectedToPackageId;
				}
			}

			bool bIsAlreadyInSet = false;
			Visitied.Add(PackageId, &bIsAlreadyInSet);
			if (bIsAlreadyInSet)
			{
				continue;
			}

			FPackageStoreEntry PackageStoreEntry;
			const EPackageStoreEntryStatus EntryStatus = PackageStore.GetPackageStoreEntry(PackageId, NAME_None, PackageStoreEntry);
			if (EntryStatus != EPackageStoreEntryStatus::Missing)
			{
				ResolvedPackageIds.Add(PackageId);
				for (const FPackageId& ImportedPackageId : PackageStoreEntry.ImportedPackageIds)
				{
					if (!Visitied.Contains(ImportedPackageId))
					{
						Queue.Add(ImportedPackageId);
					}
				}

				if (EnumHasAnyFlags(Options, EBuildInstallDataOptions::IncludeSoftReferences))
				{
					TConstArrayView<FPackageId> SoftReferences;
					TConstArrayView<uint32> Indices = PackageStore.GetSoftReferences(PackageId, SoftReferences);
					for (uint32 Idx : Indices)
					{
						const FPackageId& SoftRef = SoftReferences[Idx];
						if (!Visitied.Contains(SoftRef))
						{
							Queue.Add(SoftRef);
						}
					}
				}
			}
			else
			{
				OutMissing.Add(PackageId);
			}
		}
	}

	auto FindChunkEntry = [&OutInstallData](const FIoChunkId& ChunkId, int32& OutIndex) -> TPair<FSharedOnDemandContainer, FContainerInstallData>*
	{
		for (TPair<FSharedOnDemandContainer, FContainerInstallData>& Kv : OutInstallData)
		{
			if (OutIndex = Kv.Key->FindChunkEntryIndex(ChunkId); OutIndex != INDEX_NONE)
			{
				return &Kv;
			}
		}

		return nullptr; 
	};

	// Resolve all chunk ID's from the resolved package ID's
	for (const FPackageId& PackageId : ResolvedPackageIds)
	{
		const FIoChunkId PackageChunkId								= CreatePackageDataChunkId(PackageId);
		int32 EntryIndex											= INDEX_NONE; 
		TPair<FSharedOnDemandContainer, FContainerInstallData>*	Kv	= FindChunkEntry(PackageChunkId, EntryIndex);

		if (Kv == nullptr) 
		{
			// The chunk resides in a base game container
			continue;
		}

		check(EntryIndex != INDEX_NONE);
		FOnDemandContainer& Container		= *Kv->Key;
		FContainerInstallData& InstallData	= Kv->Value;

		InstallData.ResolvedPackageIds.Add(PackageId);
		InstallData.ResolvedChunks.Add(EntryIndex, EChunkCacheState::None);
		InstallData.TotalSize += Container.ChunkEntries[EntryIndex].EncodedSize;

		// TODO: Installing optional bulkdata should probably be an install argument
		const EIoChunkType AdditionalPackageChunkTypes[] =
		{
			EIoChunkType::BulkData,
			EIoChunkType::OptionalBulkData,
			EIoChunkType::MemoryMappedBulkData 
		};

		for (EIoChunkType ChunkType : AdditionalPackageChunkTypes)
		{
			// TODO: For Mutable we need to traverse all possible bulk data chunk indices?
			const FIoChunkId ChunkId = CreateBulkDataIoChunkId(PackageId.Value(), 0, 0, ChunkType);
			if (Kv = FindChunkEntry(ChunkId, EntryIndex); Kv != nullptr)
			{
				check(EntryIndex != INDEX_NONE);
				FOnDemandContainer& OtherContainer		= *Kv->Key;
				FContainerInstallData& OtherInstallData	= Kv->Value;

				OtherInstallData.ResolvedChunks.Add(EntryIndex, EChunkCacheState::None);
				OtherInstallData.TotalSize += OtherContainer.ChunkEntries[EntryIndex].EncodedSize;
			}
		}
	}

	return EIoErrorCode::Ok;
}

} // namespace UE::IoStore::Private

///////////////////////////////////////////////////////////////////////////////
const FOnDemandChunkEntry FOnDemandChunkEntry::Null = {};

///////////////////////////////////////////////////////////////////////////////
static FString OnDemandContainerUniqueName(FStringView MountId, FStringView Name)
{
	return FString::Printf(TEXT("%.*s-%.*s"), MountId.Len(), MountId.GetData(), Name.Len(), Name.GetData());
}

FString FOnDemandContainer::UniqueName() const
{
	return OnDemandContainerUniqueName(MountId, Name);
}

///////////////////////////////////////////////////////////////////////////////
FOnDemandIoStore::FOnDemandIoStore()
{
#if UE_ENABLE_REQUEST_THREAD
	OnDemandHttpThread = MakeUnique<FOnDemandHttpThread>();
#if UE_ENABLE_IAD_REQUEST_THREAD
	Installer = MakeUnique<FOnDemandContentInstaller>(*this, FOnDemandHttpThread::Get());
#endif
#endif // UE_ENABLE_REQUEST_THREAD

	FEncryptionKeyManager::Get().OnKeyAdded().AddRaw(this, &FOnDemandIoStore::OnEncryptionKeyAdded);
}

FOnDemandIoStore::~FOnDemandIoStore()
{
	FEncryptionKeyManager::Get().OnKeyAdded().RemoveAll(this);

	if (OnMountPakHandle.IsValid())
	{
		FCoreInternalDelegates::GetOnPakMountOperation().Remove(OnMountPakHandle);
	}

	if (OnServerPostForkHandle.IsValid())
	{
		FCoreDelegates::OnPostFork.Remove(OnServerPostForkHandle);
	}

	if (TickFuture.IsValid())
	{
		TickFuture.Wait();
	}

#if UE_ENABLE_REQUEST_THREAD
	OnDemandHttpThread.Reset();
#endif // UE_ENABLE_REQUEST_THREAD
}

FIoStatus FOnDemandIoStore::Initialize()
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/OnDemandIoStore"));

#if 0
	OnMountPakHandle = FCoreInternalDelegates::GetOnPakMountOperation().AddLambda(
		[this](EMountOperation Operation, const TCHAR* ContainerPath, int32 Order) -> void
		{
			IPlatformFile& Ipf = IPlatformFile::GetPlatformPhysical();
			const FString OnDemandTocPath = FPathViews::ChangeExtension(ContainerPath, *FOnDemandToc::FileExt);

			if (Ipf.FileExists(*OnDemandTocPath) == false)
			{
				return;
			}

			switch (Operation)
			{
			case EMountOperation::Mount:
			{
				UE::FManualResetEvent DoneEvent;
				Mount(FOnDemandMountArgs
				{
					.MountId = OnDemandTocPath,
					.FilePath = OnDemandTocPath
				},
				[&DoneEvent](TIoStatusOr<FOnDemandMountResult> Result)
				{
					UE_CLOG(!Result.IsOk(), LogIoStoreOnDemand, Error,
						TEXT("Failed to mount container, reason '%s'"), *Result.Status().ToString());
					DoneEvent.Notify();
				});
				DoneEvent.Wait();
				break;
			}
			case EMountOperation::Unmount:
			{
				const FIoStatus Status = Unmount(OnDemandTocPath);
				UE_CLOG(!Status.IsOk(), LogIoStoreOnDemand, Error,
					TEXT("Failed to unmount container, reason '%s'"), *Status.ToString());
				break;
			}
			default:
				checkNoEntry();
			}
		}
	);

	{
		FCurrentlyMountedPaksDelegate& Delegate = FCoreInternalDelegates::GetCurrentlyMountedPaksDelegate();
		if (Delegate.IsBound())
		{
			IPlatformFile& Ipf = IPlatformFile::GetPlatformPhysical();
			TArray<FMountedPakInfo> PakInfo = Delegate.Execute();
			for (const FMountedPakInfo& Info : PakInfo)
			{
				check(Info.PakFile != nullptr);
				const FString OnDemandTocPath = FPathViews::ChangeExtension(Info.PakFile->PakGetPakFilename(), *FOnDemandToc::FileExt);
				if (Ipf.FileExists(*OnDemandTocPath))
				{
					FSharedMountRequest MountRequest = MakeShared<FMountRequest>();
					MountRequest->Args = FOnDemandMountArgs
					{
						.MountId	= OnDemandTocPath,
						.FilePath	= OnDemandTocPath
					};
					MountRequest->OnCompleted = [](TIoStatusOr<FOnDemandMountResult> Result)
					{
						UE_CLOG(!Result.IsOk(), LogIoStoreOnDemand, Error, TEXT("Failed to mount container, reason '%s'"),
							*Result.Status().ToString());
					};
					MountRequests.Add(MoveTemp(MountRequest));
				}
			}

			// Process mount requests synchronously at startup
			TickLoop();
		}
	}
#endif


	FIoStatus InstallCacheStatus = InitializeInstallCache();
	if (InstallCacheStatus.GetErrorCode() == EIoErrorCode::PendingFork)
	{
		UE_LOG(LogIoStoreOnDemand, Log, TEXT("Deferring initialization of install cache until post server fork"))
		OnServerPostForkHandle = FCoreDelegates::OnPostFork.AddLambda(
			[this](EForkProcessRole ProcessRole)
			{
				if (ProcessRole == EForkProcessRole::Child)
				{
					if (FIoStatus Status = InitializeInstallCache(); !Status.IsOk())
					{
						if (Status.GetErrorCode() == EIoErrorCode::Disabled)
						{
							UE_LOG(LogIoStoreOnDemand, Log, TEXT("Install cache disabled"));
						}
						else
						{
							UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to initialize install cache, reason '%s'"), *Status.ToString());
						}
					}
				}
			});
		InstallCacheStatus = FIoStatus::Ok;
	}
	else if (InstallCacheStatus.GetErrorCode() == EIoErrorCode::Disabled)
	{
		UE_LOG(LogIoStoreOnDemand, Log, TEXT("Install cache disabled"));
	}

	return InstallCacheStatus;
}

FIoStatus FOnDemandIoStore::InitializePostHotfix()
{
	const TCHAR* CommandLine = FCommandLine::Get();

	TIoStatusOr<FOnDemandEndpointConfig> EndpointConfigStatus = Config::TryParseEndpointConfig(CommandLine);
	if (EndpointConfigStatus.IsOk() == false)
	{
		// Temporary solution: Delete the ias cache directory if the game hasn't been configured to use IAS
		if (FPaths::HasProjectPersistentDownloadDir())
		{
			TStringBuilder<256> CachePath;
			CachePath << FPaths::ProjectPersistentDownloadDir();
			FPathViews::Append(CachePath, TEXTVIEW("ias"));

			IFileManager& Ifm = IFileManager::Get();
			if (Ifm.DirectoryExists(CachePath.ToString()))
			{
				Ifm.DeleteDirectory(CachePath.ToString(), false, true);
			}
		}

		return EndpointConfigStatus.Status();
	}

	FOnDemandEndpointConfig EndpointConfig = EndpointConfigStatus.ConsumeValueOrDie();

	{
		bool bFirstAttempt = false;
		if (FIoStatus CertStatus = LoadDefaultHttpCertificates(bFirstAttempt); !CertStatus.IsOk())
		{
			if (EndpointConfig.RequiresTls())
			{
				FIoStatus Status = FIoStatusBuilder(EIoErrorCode::ReadError)
					<< TEXT("Endpoint requires TLS but certificates failed to load due to '")
					<< CertStatus.ToString()
					<< TEXT("'");
				return Status;
			}
		}
	}

	if (FIoStatus Status = InitializeStreamingBackend(EndpointConfig); Status.IsOk() == false)
	{
		return Status;
	}

	bool bUsePerContainerTocsConfigValue = false;
	if (GConfig)
	{
		GConfig->GetBool(TEXT("Ias"), TEXT("UsePerContainerTocs"), bUsePerContainerTocsConfigValue, GEngineIni);
	}
	bool bUsePerContainerTocsParam = false;
#if !UE_BUILD_SHIPPING
	bUsePerContainerTocsParam = FParse::Param(CommandLine, TEXT("Ias.UsePerContainerTocs"));
#endif

	const bool bUsePerContainerTocs = bUsePerContainerTocsConfigValue || bUsePerContainerTocsParam;
#if !UE_BUILD_SHIPPING
	UE_LOG(LogIas, Log, TEXT("Using per container TOCs=%s"), bUsePerContainerTocs ? TEXT("True") : TEXT("False"));
#endif

	TOptional<FOnDemandMountArgs> MountArgs;
	if (EndpointConfig.TocFilePath.IsEmpty() == false)
	{
		if (bUsePerContainerTocs == false)
		{
			MountArgs.Emplace(FOnDemandMountArgs
			{
				.MountId = EndpointConfig.TocFilePath,
				.FilePath = EndpointConfig.TocFilePath,
				.Options = EOnDemandMountOptions::StreamOnDemand
			});
		}
	}
	else if (!EndpointConfig.ServiceUrls.IsEmpty() && !EndpointConfig.TocPath.IsEmpty())
	{
		TIoStatusOr<FOnDemandHostGroup> HostGroup = FOnDemandHostGroup::Create(EndpointConfig.ServiceUrls);
		if (HostGroup.IsOk() == false)
		{
			return HostGroup.Status();
		}
		MountArgs.Emplace(FOnDemandMountArgs
		{
			.MountId = EndpointConfig.ServiceUrls[0] / EndpointConfig.TocPath,
			.TocRelativeUrl = EndpointConfig.TocPath,
			.HostGroup = HostGroup.ConsumeValueOrDie(),
			.Options = EOnDemandMountOptions::StreamOnDemand
		});
	}

#if !UE_BUILD_SHIPPING
	TOptional<FOnDemandInstallArgs> InstallArgs;
	if (FParse::Param(FCommandLine::Get(), TEXT("Iad.InstallAllContent")))
	{
		TIoStatusOr<FOnDemandHostGroup> HostGroup = FOnDemandHostGroup::Create(EndpointConfig.ServiceUrls);
		check(HostGroup.IsOk());

		if (MountArgs)
		{
			MountArgs.GetValue().HostGroup = HostGroup.ConsumeValueOrDie(); 
			MountArgs.GetValue().Options = EOnDemandMountOptions::InstallOnDemand;
			MountArgs.GetValue().TocRelativeUrl = EndpointConfig.TocPath;

			static FOnDemandContentHandle ContentHandle = FOnDemandContentHandle::Create(TEXT("AllContent"));
			InstallArgs.Emplace();
			InstallArgs->MountId = MountArgs.GetValue().MountId;
			InstallArgs->ContentHandle = ContentHandle;
		}
	}
#endif

	if (MountArgs)
	{
		Mount(MoveTemp(MountArgs.GetValue()), [](FOnDemandMountResult MountResult)
		{
			UE_CLOG(!MountResult.Status.IsOk(), LogIas, Error,
				TEXT("Failed to mount TOC for '%s', reason '%s'"), *MountResult.MountId, *MountResult.Status.ToString());
		});
#if !UE_BUILD_SHIPPING
		if (InstallArgs)
		{
			FEventRef InstallDone;
			Install(MoveTemp(InstallArgs.GetValue()), [&InstallDone](FOnDemandInstallResult InstallResult)
			{
				UE_CLOG(!InstallResult.Status.IsOk(), LogIoStoreOnDemand, Error,
					TEXT("Failed to install content, reason '%s'"), *InstallResult.Status.ToString());
				InstallDone->Trigger();
			});
			InstallDone->Wait();
		}
#endif
	}

	return FIoStatus::Ok;
}

FIoStatus FOnDemandIoStore::InitializeStreamingBackend(const FOnDemandEndpointConfig& EndpointConfig)
{
	TUniquePtr<IIasCache> StreamingCache;
	FIasCacheConfig CacheConfig = Config::GetStreamingCacheConfig(FCommandLine::Get());

	if (CacheConfig.DiskQuota > 0)
	{
		if (FPaths::HasProjectPersistentDownloadDir())
		{
			FString CacheDir = FPaths::ProjectPersistentDownloadDir();
			StreamingCache = MakeIasCache(*CacheDir, CacheConfig);

			UE_CLOG(!StreamingCache.IsValid(), LogIas, Warning, TEXT("File cache disabled - streaming only (init-fail)"));
		}
		else
		{
			UE_LOG(LogIas, Warning, TEXT("File cache disabled - streaming only (project has no persistent download dir enabled for this platform)"));
		}
	}
	else
	{
		UE_LOG(LogIas, Log, TEXT("File cache disabled - streaming only (zero-quota)"));
	}

	StreamingBackend = MakeOnDemandIoDispatcherBackend(EndpointConfig, *this, MoveTemp(StreamingCache));
	if (StreamingBackend.IsValid() == false)
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Failed to create streaming backend"));
	}

	StreamingBackend->SetBulkOptionalEnabled(EnumHasAnyFlags(StreamingOptions, EOnDemandStreamingOptions::OptionalBulkDataDisabled) == false);

	int32 BackendPriority = -10;
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("Ias")))
	{
		UE_LOG(LogIas, Log, TEXT("Setting streaming backend priority higher than file system backend"));
		BackendPriority = 10;
	}
#endif
	FIoDispatcher::Get().Mount(StreamingBackend.ToSharedRef(), BackendPriority);

	return FIoStatus::Ok;
}

void FOnDemandIoStore::Mount(FOnDemandMountArgs&& Args, FOnDemandMountCompleted&& OnCompleted)
{
	FSharedMountRequest MountRequest = MakeShared<FMountRequest>();
	MountRequest->Args = MoveTemp(Args);
	MountRequest->OnCompleted = MoveTemp(OnCompleted);

	UE_LOG(LogIoStoreOnDemand, Log, TEXT("Enqueing mount request, MountId='%s'"), *MountRequest->Args.MountId);
	{
		UE::TUniqueLock Lock(RequestMutex);
		MountRequests.Add(MoveTemp(MountRequest));
	}

	TryEnterTickLoop();
}

FOnDemandInstallRequest FOnDemandIoStore::Install(
	FOnDemandInstallArgs&& Args,
	FOnDemandInstallCompleted&& OnCompleted,
	FOnDemandInstallProgressed&& OnProgress)
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/OnDemandIoStore"));
	
#if UE_ENABLE_IAD_REQUEST_THREAD
	FSharedInternalInstallRequest InstallRequest = Installer->Enqueue(
		MoveTemp(Args),
		MoveTemp(OnCompleted),
		MoveTemp(OnProgress));

	return FOnDemandInstallRequest(AsWeak(), InstallRequest);
#else
	FSharedInternalInstallRequest InstallRequest = MakeShared<FOnDemandInternalInstallRequest, ESPMode::ThreadSafe>(
			MoveTemp(Args),
			MoveTemp(OnCompleted),
			MoveTemp(OnProgress));

	{
		UE::TUniqueLock Lock(RequestMutex);
		InstallRequests.Add(InstallRequest);
	}

	TryEnterTickLoop();

	return FOnDemandInstallRequest(AsWeak(), InstallRequest);
#endif
}

void FOnDemandIoStore::Purge(FOnDemandPurgeArgs&& Args, FOnDemandPurgeCompleted&& OnCompleted)
{
	// TODO: redirect to installer?

	LLM_SCOPE_BYNAME(TEXT("FileSystem/OnDemandIoStore"));
	FSharedPurgeRequest PurgeRequest	= MakeShared<FPurgeRequest>();
	PurgeRequest->Args					= MoveTemp(Args);
	PurgeRequest->OnCompleted			= MoveTemp(OnCompleted);

	{
		UE::TUniqueLock Lock(RequestMutex);
		PurgeRequests.Add(MoveTemp(PurgeRequest));
	}

	TryEnterTickLoop();
}

void FOnDemandIoStore::Defrag(FOnDemandDefragArgs&& Args, FOnDemandDefragCompleted&& OnCompleted)
{
	// TODO: redirect to installer?

	LLM_SCOPE_BYNAME(TEXT("FileSystem/OnDemandIoStore"));
	FSharedDefragRequest DefragRequest	= MakeShared<FDefragRequest>();
	DefragRequest->Args					= MoveTemp(Args);
	DefragRequest->OnCompleted			= MoveTemp(OnCompleted);

	{
		UE::TUniqueLock Lock(RequestMutex);
		DefragRequests.Add(MoveTemp(DefragRequest));
	}

	TryEnterTickLoop();
}

FIoStatus FOnDemandIoStore::Unmount(FStringView MountId)
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/OnDemandIoStore"));
	UE_LOG(LogIoStoreOnDemand, Log, TEXT("Unmounting '%s'"), *WriteToString<256>(MountId));

	bool bPendingMount = false;

	{
		UE::TUniqueLock Lock(RequestMutex);
		bPendingMount = Algo::AnyOf(MountRequests, 
			[MountId](const FSharedMountRequest& Request) { return Request->Args.MountId == MountId; });
	}

	if (bPendingMount)
	{
		return FIoStatusBuilder(EIoErrorCode::InvalidParameter) << TEXT("Mount requests pending for MountId");
	}

	{
		TUniqueLock Lock(ContainerMutex);

		bool bRemoved = false;
		Containers.SetNum(Algo::RemoveIf(Containers, [this, &MountId, &bRemoved](const FSharedOnDemandContainer& Container)
		{
			if (Container->MountId == MountId)
			{
				ensureMsgf(Container->ChunkEntryReferences.IsEmpty(), 
					TEXT("Container is still referenced when unmounting, ContainerName='%s', MountId='%s'"), 
					*Container->Name, *Container->MountId);

				UE_LOG(LogIoStoreOnDemand, Log, TEXT("Unmounting container, ContainerName='%s', MountId='%s'"),
					*Container->Name, *Container->MountId);

				bRemoved = true;

				const FString ContainerName = Container->UniqueName();
				PendingContainerHeaders.Remove(ContainerName);

				return true;
			}

			return false;
		}));

		if (bRemoved)
		{
			PackageStoreBackend->NeedsUpdate();
		}
	}

	return EIoErrorCode::Ok;
}

TIoStatusOr<uint64> FOnDemandIoStore::GetInstallSize(const FOnDemandGetInstallSizeArgs& Args) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandIoStore::GetInstallSize);

	TSet<FSharedOnDemandContainer> ContainersForInstallation;
	TSet<FPackageId> PackageIdsToInstall;

	if (FIoStatus Status = GetContainersAndPackagesForInstall(
		Args.MountId,
		Args.TagSets,
		Args.PackageIds,
		ContainersForInstallation,
		PackageIdsToInstall); !Status.IsOk())
	{
		return Status;
	}

	Private::EBuildInstallDataOptions BuildInstallDataOptions = Private::EBuildInstallDataOptions::None;
	if (EnumHasAnyFlags(Args.Options, EOnDemandGetInstallSizeOptions::IncludeSoftReferences))
	{
		BuildInstallDataOptions |= Private::EBuildInstallDataOptions::IncludeSoftReferences;
	}

	Private::FInstallData InstallData;
	TSet<FPackageId> Missing;

	FIoStatus Status = Private::BuildInstallData(ContainersForInstallation, PackageIdsToInstall, BuildInstallDataOptions, InstallData, Missing);
	if (Status.IsOk() == false)
	{
		return Status;
	}

	const uint64 RetSize = Algo::TransformAccumulate(InstallData,
		[](const Private::FInstallData::ElementType& Pair) { return Pair.Value.TotalSize; },
		uint64(0));

	return RetSize;
}

FIoStatus FOnDemandIoStore::GetInstallSizesByMountId(const FOnDemandGetInstallSizeArgs& Args, TMap<FString, uint64>& OutSizesByMountId) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandIoStore::GetInstallSizesByMountId);

	TSet<FSharedOnDemandContainer> ContainersForInstallation;
	TSet<FPackageId> PackageIdsToInstall;

	if (FIoStatus Status = GetContainersAndPackagesForInstall(
		Args.MountId,
		Args.TagSets,
		Args.PackageIds,
		ContainersForInstallation,
		PackageIdsToInstall); !Status.IsOk())
	{
		return Status;
	}

	Private::EBuildInstallDataOptions BuildInstallDataOptions = Private::EBuildInstallDataOptions::None;
	if (EnumHasAnyFlags(Args.Options, EOnDemandGetInstallSizeOptions::IncludeSoftReferences))
	{
		BuildInstallDataOptions |= Private::EBuildInstallDataOptions::IncludeSoftReferences;
	}

	Private::FInstallData InstallData;
	TSet<FPackageId> Missing;

	FIoStatus Status = Private::BuildInstallData(ContainersForInstallation, PackageIdsToInstall, BuildInstallDataOptions, InstallData, Missing);
	if (Status.IsOk() == false)
	{
		return Status;
	}

	for (const TPair<FSharedOnDemandContainer, Private::FContainerInstallData>& Pair : InstallData)
	{
		OutSizesByMountId.FindOrAdd(Pair.Key->MountId, 0) += Pair.Value.TotalSize;
	}

	return EIoErrorCode::Ok;
}

FOnDemandChunkInfo FOnDemandIoStore::GetStreamingChunkInfo(const FIoChunkId& ChunkId)
{
	const EOnDemandContainerFlags ContainerFlags = EOnDemandContainerFlags::Mounted | EOnDemandContainerFlags::StreamOnDemand;

	TUniqueLock Lock(ContainerMutex);

	for (FSharedOnDemandContainer& Container : Containers)
	{
		if (!EnumHasAllFlags(Container->Flags, ContainerFlags))
		{
			continue;
		}

		if (const FOnDemandChunkEntry* Entry = Container->FindChunkEntry(ChunkId))
		{
			return FOnDemandChunkInfo(Container, *Entry);
		}
	}

	return FOnDemandChunkInfo();
}

FOnDemandChunkInfo FOnDemandIoStore::GetInstalledChunkInfo(const FIoChunkId& ChunkId, EIoErrorCode& OutErrorCode)
{
	const EOnDemandContainerFlags ContainerFlags = EOnDemandContainerFlags::Mounted | EOnDemandContainerFlags::InstallOnDemand;

	TUniqueLock Lock(ContainerMutex);

	for (FSharedOnDemandContainer& Container : Containers)
	{
		if (!EnumHasAllFlags(Container->Flags, ContainerFlags))
		{
			continue;
		}

		int32 EntryIndex = INDEX_NONE;
		if (const FOnDemandChunkEntry* Entry = Container->FindChunkEntry(ChunkId, &EntryIndex))
		{
			if (Container->IsReferenced(EntryIndex))
			{
				OutErrorCode = EIoErrorCode::Ok;
				return FOnDemandChunkInfo(Container, *Entry);
			}

			OutErrorCode = EIoErrorCode::NotInstalled;
			return FOnDemandChunkInfo();
		}
	}

	OutErrorCode = EIoErrorCode::UnknownChunkID;
	return FOnDemandChunkInfo();
}

#if !UE_BUILD_SHIPPING
TArray<FIoChunkId> FOnDemandIoStore::DebugFindStreamingChunkIds(int32 NumToFind)
{
	TArray<FIoChunkId> IdsContainer;
	IdsContainer.Reserve(NumToFind);

	TUniqueLock Lock(ContainerMutex);

	for (FSharedOnDemandContainer& Container : Containers)
	{
		if (EnumHasAllFlags(Container->Flags, EOnDemandContainerFlags::Mounted | EOnDemandContainerFlags::StreamOnDemand))
		{
			for(const FIoChunkId& Id : Container->ChunkIds)
			{
				IdsContainer.Add(Id);

				if (IdsContainer.Num() == NumToFind)
				{
					return IdsContainer;
				}
			}
		}
	}

	return IdsContainer;
}
#endif

FIoStatus FOnDemandIoStore::InitializeInstallCache()
{
	if (FForkProcessHelper::IsForkRequested() && !FForkProcessHelper::IsForkedChildProcess())
	{
		return FIoStatusBuilder(EIoErrorCode::PendingFork) << TEXT("Install cache waiting for fork");
	}

	TIoStatusOr<FOnDemandInstallCacheConfig> CacheConfig = Config::TryParseInstallCacheConfig(FCommandLine::Get());
	if (CacheConfig.IsOk() == false)
	{
		return CacheConfig.Status();
	}

	InstallCache = MakeOnDemandInstallCache(*this, CacheConfig.ConsumeValueOrDie());
	if (InstallCache.IsValid())
	{
		int32 BackendPriority = -5; // Lower than file (zero) but higher than streaming backend (-10)
#if !UE_BUILD_SHIPPING
		if (FParse::Param(FCommandLine::Get(), TEXT("Iad")))
		{
			// Bump the priority to be higher then the file system backend
			BackendPriority = 5;
		}
#endif
		FIoDispatcher::Get().Mount(InstallCache.ToSharedRef(), BackendPriority);
		PackageStoreBackend = MakeOnDemandPackageStoreBackend(AsShared().ToWeakPtr());
		FPackageStore::Get().Mount(PackageStoreBackend.ToSharedRef());
	}
	else
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to initialize install cache"));
		return FIoStatusBuilder(EIoErrorCode::InvalidParameter) << TEXT("Failed to initialize install cache");
	}

#if !(UE_BUILD_SHIPPING|UE_BUILD_TEST)
	FString ParamValue;
	if (FParse::Value(FCommandLine::Get(), TEXT("-Iad.Fill="), ParamValue))
	{
		ParamValue.TrimStartAndEndInline();
		int64 FillSize = -1;
		LexFromString(FillSize, ParamValue);

		if (FillSize > 0)
		{
			if (ParamValue.EndsWith(TEXT("GB")))
			{
				FillSize = FillSize << 30;
			}
			if (ParamValue.EndsWith(TEXT("MB")))
			{
				FillSize = FillSize << 20;
			}

			UE_LOG(LogIoStoreOnDemand, Log, TEXT("Filling install cache with %.2lf MiB of dummy data"), double(FillSize) / 1024.0 / 1024.0);

			FIoStatus	Status = FIoStatus::Ok;
			uint64		Seed = 1;
			while (FillSize >= 0 && Status.IsOk())
			{
				const uint64		ChunkSize = 256 << 10;
				FIoBuffer			Chunk(ChunkSize);
				TArrayView<uint64>	Values(reinterpret_cast<uint64*>(Chunk.GetData()), ChunkSize / sizeof(uint64));

				for (uint64& Value : Values)
				{
					Value = Seed;
				}

				const FIoHash ChunkHash = FIoHash::HashBuffer(Chunk.GetView());
				Status = InstallCache->PutChunk(MoveTemp(Chunk), ChunkHash);
				Seed++;
				FillSize -= ChunkSize;
			}

			if (Status.IsOk())
			{
				Status = InstallCache->Flush();
			}

			UE_CLOG(!Status.IsOk(), LogIoStoreOnDemand, Warning, TEXT("Failed to fill install cache with dummy data"));
		}
	}
#endif

	return EIoErrorCode::Ok;
}

void FOnDemandIoStore::TryEnterTickLoop()
{
	bool bEnterTickLoop = false;
	{
		UE::TUniqueLock Lock(RequestMutex);
		bTickRequested = true;
		if (bTicking == false)
		{
			bTicking = bEnterTickLoop = true;
		}
	}

	if (bEnterTickLoop == false)
	{
		UE_LOG(LogIoStoreOnDemand, Verbose, TEXT("I/O store already ticking"));
		return;
	}

	if (FPlatformProcess::SupportsMultithreading() && GIOThreadPool != nullptr)
	{
		TickFuture = AsyncPool(*GIOThreadPool, [this] { TickLoop(); }, nullptr, EQueuedWorkPriority::Low);
	}
	else
	{
		TickLoop();
	}
}

void FOnDemandIoStore::TickLoop()
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/OnDemandIoStore"));
	ON_SCOPE_EXIT { UE_LOG(LogIoStoreOnDemand, Verbose, TEXT("Exiting I/O store tick loop")); };

	UE_LOG(LogIoStoreOnDemand, Verbose, TEXT("Entering I/O store tick loop"));
	for (;;)
	{
		const bool bTicked = Tick();
		if (bTicked == false)
		{
			UE::TUniqueLock Lock(RequestMutex);
			if (bTickRequested == false)
			{
				bTicking = false;
				break;
			}
			bTickRequested = false;
		}
	}
}

bool FOnDemandIoStore::Tick()
{
	TArray<FSharedMountRequest> LocalMountRequests;
	{
		UE::TUniqueLock Lock(RequestMutex);
		LocalMountRequests = MountRequests;
	}

	bool bTicked = LocalMountRequests.IsEmpty() == false;

	// Tick mount request(s)
	for (FSharedMountRequest& Request : LocalMountRequests)
	{
		FIoStatus MountStatus = TickMountRequest(*Request);

		{
			UE::TUniqueLock Lock(RequestMutex);
			MountRequests.Remove(Request);
		}

		CompleteMountRequest(*Request, 
			FOnDemandMountResult
			{
				.MountId = MoveTemp(Request->Args.MountId),
				.Status = MoveTemp(MountStatus),
				.DurationInSeconds = Request->DurationInSeconds
			});
	}

	TArray<FSharedPurgeRequest> LocalPurgeRequests;
	TArray<FSharedDefragRequest> LocalDefragRequests;
	{
		UE::TUniqueLock Lock(RequestMutex);
		LocalPurgeRequests = MoveTemp(PurgeRequests);
		PurgeRequests.Empty();
		LocalDefragRequests = MoveTemp(DefragRequests);
		DefragRequests.Empty();
	}
	
	// Tick purge requests
	for (FSharedPurgeRequest& Request : LocalPurgeRequests)
	{
		const bool bDefrag = EnumHasAnyFlags(Request->Args.Options, EOnDemandPurgeOptions::Defrag);
		const uint64* BytesToPurge = Request->Args.BytesToPurge.GetPtrOrNull();

		const double StartTime = FPlatformTime::Seconds();
		FOnDemandPurgeResult PurgeResult;
		PurgeResult.Status = InstallCache->PurgeAllUnreferenced(bDefrag, BytesToPurge);
		PurgeResult.DurationInSeconds = FPlatformTime::Seconds() - StartTime;

		CompletePurgeRequest(*Request, MoveTemp(PurgeResult));
	}

	// Tick defrag requests
	if (LocalDefragRequests.IsEmpty() == false)
	{
		for (FSharedDefragRequest& Request : LocalDefragRequests)
		{
			const uint64* BytesToFree = Request->Args.BytesToFree.GetPtrOrNull();
			
			const double StartTime = FPlatformTime::Seconds();
			FOnDemandDefragResult DefragResult;
			DefragResult.Status = InstallCache->DefragAll(BytesToFree);
			DefragResult.DurationInSeconds = FPlatformTime::Seconds() - StartTime;

			CompleteDefragRequest(*Request, MoveTemp(DefragResult));
		}
	}

	FSharedInternalInstallRequest InstallRequest;
	{
		UE::TUniqueLock Lock(RequestMutex);
		if (InstallRequests.IsEmpty() == false)
		{
			InstallRequests.StableSort(FOnDemandInternalInstallRequest::SortByPriority);
			InstallRequest = InstallRequests.Pop(EAllowShrinking::No);
		}
	}

	// Tick install request(s)
	if (InstallRequest.IsValid())
	{
		// Process the install request if the error code is unknown otherwise the request has been cancelled and completed
		EIoErrorCode Expected = EIoErrorCode::Unknown;
		if (InstallRequest->ErrorCode.compare_exchange_strong(Expected, EIoErrorCode::Ok))
		{
			FOnDemandInstallResult Result = TickInstallRequest(*InstallRequest);
			CompleteInstallRequest(InstallRequest, MoveTemp(Result));
		}
		else
		{
			UE_LOG(LogIoStoreOnDemand, Log, TEXT("Skipping cancelled install request, %s"), *LexToString(*InstallRequest));
		}

		bTicked = true;
	}

	return bTicked;
}

FIoStatus FOnDemandIoStore::TickMountRequest(FMountRequest& MountRequest)
{
	UE_LOG(LogIoStoreOnDemand, Verbose, TEXT("Ticking mount request, MountId='%s'"), *MountRequest.Args.MountId);

	bool bWasLoaded = false;
	if (FIoStatus CertStatus = LoadDefaultHttpCertificates(bWasLoaded); CertStatus.IsOk() == false) 
	{
		if (bWasLoaded)
		{
			UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to load certificates, reason '%s'"), *CertStatus.ToString());
		}
	}

	const double StartTime = FPlatformTime::Seconds();
	ON_SCOPE_EXIT
	{
		MountRequest.DurationInSeconds = FPlatformTime::Seconds() - StartTime;
	};

	FOnDemandMountArgs& Args = MountRequest.Args;

	if (Args.MountId.IsEmpty())
	{
		return FIoStatusBuilder(EIoErrorCode::InvalidParameter) << TEXT("Invalid mount ID");
	}

	EIoErrorCode MountResult = EIoErrorCode::Ok;
	TArray<FString> ExistingContainers;

	// Find containers matching the mount ID
	{
		UE::TUniqueLock Lock(ContainerMutex);
		for (const FSharedOnDemandContainer& Container : Containers)
		{
			if (Container->MountId != Args.MountId)
			{
				continue;
			}
			
			ExistingContainers.Add(Container->Name);
			
			if (EnumHasAnyFlags(Container->Flags, EOnDemandContainerFlags::PendingEncryptionKey))
			{
				MountResult = EIoErrorCode::PendingEncryptionKey;
			}

			if (EnumHasAnyFlags(Container->Flags, EOnDemandContainerFlags::PendingHostGroup))
			{
				MountResult = EIoErrorCode::PendingHostGroup;
			}
		}
	}

	// Containers haven't been created yet, do it now
	TArray<FSharedOnDemandContainer> RequestedContainers;
	const FStringView TocPath = FPathViews::GetExtension(Args.TocRelativeUrl).IsEmpty() ? Args.TocRelativeUrl : FPathViews::GetPath(Args.TocRelativeUrl);

	if (Args.Toc)
	{
		CreateContainersFromToc(Args.MountId, TocPath, *Args.Toc, ExistingContainers, RequestedContainers);
	}
	else if (Args.FilePath.IsEmpty() == false)
	{
		UE_LOG(LogIoStoreOnDemand, Log, TEXT("Loading TOC from file '%s'"), *Args.FilePath);

		// TODO: Enable validation when the sentinal is included in all serialization paths
		const bool bValidate = false;
		TIoStatusOr<FOnDemandToc> TocStatus = FOnDemandToc::LoadFromFile(Args.FilePath, bValidate);
		if (!TocStatus.IsOk())
		{
			return TocStatus.Status();
		}

		Args.Toc = MakeUnique<FOnDemandToc>(TocStatus.ConsumeValueOrDie());

		CreateContainersFromToc(Args.MountId, TocPath, *Args.Toc, ExistingContainers, RequestedContainers);
	}
	else if (Args.HostGroup.IsEmpty() == false && Args.TocRelativeUrl.IsEmpty() == false)
	{
		TStringBuilder<512> Url;
		Url.Append(Args.HostGroup.PrimaryHost());
		if (Args.TocRelativeUrl[0] != TEXT('/'))
		{
			Url.AppendChar(TEXT('/'));
		}
		Url.Append(Args.TocRelativeUrl);

		UE_LOG(LogIoStoreOnDemand, Log, TEXT("Loading TOC from URL '%s'"), Url.ToString());

		auto AnsiUrl = StringCast<ANSICHAR>(Url.GetData(), Url.Len());
		TIoStatusOr<FMultiEndpointHttpClientResponse> Response = FMultiEndpointHttpClient::Get(AnsiUrl, FMultiEndpointHttpClientConfig
		{ 
			.MaxRetryCount	= 2,
			.Redirects		= EHttpRedirects::Follow
		});

		if (!Response.IsOk())
		{
			FIoStatus Status = FIoStatusBuilder(EIoErrorCode::ReadError) << TEXT("Failed to fetch TOC from URL");
			return Status;
		}

		FMemoryReaderView Ar(Response.ValueOrDie().Body.GetView());
		Args.Toc = MakeUnique<FOnDemandToc>();
		Ar << *Args.Toc;

		if (Ar.IsError() || Ar.IsCriticalError())
		{
			Args.Toc.Reset();
			FIoStatus Status = FIoStatusBuilder(EIoErrorCode::ReadError) << TEXT("Failed to serialize TOC from HTTP response");
			return Status;
		}

		CreateContainersFromToc(Args.MountId, TocPath, *Args.Toc, ExistingContainers, RequestedContainers);
	}
	
	TAnsiStringBuilder<512> ChunkUrlBuilder;
	TMap<FString, FIoBuffer> RequestedContainerHeaders;

	for (const FSharedOnDemandContainer& Container : RequestedContainers)
	{
		if (EnumHasAnyFlags(Args.Options, EOnDemandMountOptions::StreamOnDemand))
		{
			if (!EnumHasAnyFlags(Container->Flags, EOnDemandContainerFlags::StreamOnDemand))
			{
				UE_LOG(LogIoStoreOnDemand, Log, TEXT("Overriding container flag 'StreamOnDemand' from mount option"));
				EnumAddFlags(Container->Flags, EOnDemandContainerFlags::StreamOnDemand);
			}

			//TODO: Remove this special case for streaming containers
			Container->HostGroupName	= FName("DefaultOnDemand");
			Container->HostGroup		= FHostGroupManager::Get().Find(Container->HostGroupName);
		}
		else if (EnumHasAnyFlags(Args.Options, EOnDemandMountOptions::InstallOnDemand))
		{
			if (!EnumHasAnyFlags(Container->Flags, EOnDemandContainerFlags::InstallOnDemand))
			{
				UE_LOG(LogIoStoreOnDemand, Log, TEXT("Overriding container flag 'InstallOnDemand' from mount option"));
				EnumAddFlags(Container->Flags, EOnDemandContainerFlags::InstallOnDemand);
			}

			if (EnumHasAnyFlags(Args.Options, EOnDemandMountOptions::WithSoftReferences))
			{
				EnumAddFlags(Container->Flags, EOnDemandContainerFlags::WithSoftReferences);
			}

			UE_CLOG(Container->HostGroupName != Args.HostGroupName, LogIoStoreOnDemand, Log, TEXT("Overriding container host group '%s' with '%s' from mount option"),
				*Container->HostGroupName.ToString(), *Args.HostGroupName.ToString());

			Container->HostGroupName	= Args.HostGroupName;
			Container->HostGroup		= FHostGroupManager::Get().Find(Container->HostGroupName);

			if (Container->HostGroup.IsResolved() == false && Args.HostGroup.IsEmpty() == false)
			{
				TIoStatusOr<FIASHostGroup> NewHostGroup = FHostGroupManager::Get().Register(Container->HostGroupName, Args.HostGroup.Hosts());
				if (NewHostGroup.IsOk())
				{
					Container->HostGroup = NewHostGroup.ConsumeValueOrDie();
					{
						const FOnDemandHostGroup& HostGroup = Container->HostGroup.GetUnderlyingHostGroup();
						TConstArrayView<FAnsiString> Hosts	= HostGroup.Hosts();
						TStringBuilder<128> Sb;

						UE_LOG(LogIoStoreOnDemand, Log, TEXT("Created new host group '%s'"), *Container->HostGroupName.ToString());
						for (int32 HostIndex = 0; HostIndex < Hosts.Num(); ++HostIndex) 
						{
							Sb.Reset();
							Sb << Hosts[HostIndex];
							if (HostIndex == HostGroup.PrimaryHostIndex())
							{
								Sb << TEXT(" (primary)");
							}
							UE_LOG(LogIoStoreOnDemand, Log, TEXT("\t%s"), Sb.ToString()); 
						}
					}
				}
				else
				{
					return NewHostGroup.Status();
				}
			}

			if (Container->HostGroup.IsResolved() == false)
			{
				//TODO: Handle new host group being registered
				EnumAddFlags(Container->Flags, EOnDemandContainerFlags::PendingHostGroup);
				MountResult = EIoErrorCode::PendingHostGroup;
				UE_LOG(LogIoStoreOnDemand, Log, TEXT("Deferring container '%s' until host group '%s' becomes available"),
					*Container->Name, *Container->HostGroupName.ToString());
			}
		}

		if (EnumHasAnyFlags(Container->Flags, EOnDemandContainerFlags::Encrypted) &&
			Container->EncryptionKey.IsValid() == false)
		{
			FGuid KeyGuid;
			ensure(FGuid::Parse(Container->EncryptionKeyGuid, KeyGuid));
			if (FEncryptionKeyManager::Get().TryGetKey(KeyGuid, Container->EncryptionKey) == false)
			{
				EnumAddFlags(Container->Flags, EOnDemandContainerFlags::PendingEncryptionKey);
				MountResult = EIoErrorCode::PendingEncryptionKey;
				UE_LOG(LogIoStoreOnDemand, Log, TEXT("Deferring container '%s' until encryption key '%s' becomes available"),
					*Container->Name, *Container->EncryptionKeyGuid);
			}
		}

		// Try fetch and deserialize the container header if the container is used for installing content.
		if (EnumHasAnyFlags(Container->Flags, EOnDemandContainerFlags::InstallOnDemand))
		{
			const FIoChunkId ChunkId			= CreateContainerHeaderChunkId(Container->ContainerId);
			const FOnDemandChunkInfo ChunkInfo	= FOnDemandChunkInfo::Find(Container, ChunkId);

			if (ChunkInfo.IsValid())
			{
				const FOnDemandTocContainerEntry* ContainerEntry = Args.Toc->Containers.FindByPredicate(
						[&Container](const FOnDemandTocContainerEntry& E) { return E.ContainerId == Container->ContainerId; });
				UE_CLOG(ContainerEntry == nullptr, LogIoStoreOnDemand, Error, TEXT("Failed to find TOC container entry for container '%s'"), *Container->Name);

				if (ContainerEntry != nullptr)
				{
					FIoBuffer HeaderBuffer;
					if (ContainerEntry->Header.IsEmpty() == false)
					{
						HeaderBuffer = FIoBuffer(FIoBuffer::Wrap, ContainerEntry->Header.GetData(), ContainerEntry->Header.Num());
					}
					else
					{
						if (EnumHasAnyFlags(Container->Flags, EOnDemandContainerFlags::PendingHostGroup))
						{
							continue;
						}

						if (Container->HostGroup.IsResolved() == false)
						{
							return FIoStatusBuilder(EIoErrorCode::InvalidParameter) << TEXT("No valid endpoint(s)");
						}

						UE_LOG(LogIoStoreOnDemand, Warning, TEXT("Fetching container header, ContainerName='%s', ChunkId='%s'"),
								*Container->Name, *LexToString(ChunkId));

						const FAnsiStringView PrimaryHost = Container->HostGroup.GetUnderlyingHostGroup().PrimaryHost();
						const uint32 RetryCount = 2;
						TIoStatusOr<FMultiEndpointHttpClientResponse> Response = FMultiEndpointHttpClient::Get(
								Private::GetChunkUrl(PrimaryHost, *Container, ChunkInfo.ChunkEntry(), ChunkUrlBuilder).ToView(),
								FMultiEndpointHttpClientConfig{.MaxRetryCount = RetryCount});

						if (Response.IsOk() == false)
						{
							return Response.Status();
						}
						HeaderBuffer = Response.ConsumeValueOrDie().Body;
					}

					if (EnumHasAnyFlags(Container->Flags, EOnDemandContainerFlags::PendingEncryptionKey))
					{
						HeaderBuffer.EnsureOwned();
						RequestedContainerHeaders.Add(Container->UniqueName(), HeaderBuffer);
						continue;
					}

					TIoStatusOr<FSharedContainerHeader> Header = Private::DeserializeContainerHeader(
							ChunkInfo,
							HeaderBuffer.GetView(),
							EnumHasAnyFlags(Container->Flags, EOnDemandContainerFlags::WithSoftReferences));

					if (Header.IsOk() == false)
					{
						return Header.Status();
					}
					Container->Header = Header.ConsumeValueOrDie();
				}
			}
		}

		if (EnumHasAnyFlags(Container->Flags, EOnDemandContainerFlags::PendingEncryptionKey | EOnDemandContainerFlags::PendingHostGroup))
		{
			continue;
		}

		TStringBuilder<128> Sb;
		Sb << Container->Flags;
		UE_LOG(LogIoStoreOnDemand, Log, TEXT("Mounting container '%s', Entries=%d, Flags='%s', HostGroup='%s'"),
			*Container->Name, Container->ChunkEntries.Num(), Sb.ToString(), *Container->HostGroupName.ToString());
		EnumAddFlags(Container->Flags, EOnDemandContainerFlags::Mounted);
		Container->EncryptionKeyGuid.Empty();
	}

	{
		UE::TUniqueLock Lock(ContainerMutex);
		Containers.Append(MoveTemp(RequestedContainers));
		PendingContainerHeaders.Append(MoveTemp(RequestedContainerHeaders));
	}

	PackageStoreBackend->NeedsUpdate();

	return MountResult; 
}

void FOnDemandIoStore::CompleteMountRequest(FMountRequest& Request, FOnDemandMountResult&& MountResult)
{
	if (!Request.OnCompleted)
	{
		return;
	}

	if (EnumHasAnyFlags(Request.Args.Options, EOnDemandMountOptions::CallbackOnGameThread))
	{
		ExecuteOnGameThread(
			UE_SOURCE_LOCATION,
			[OnCompleted = MoveTemp(Request.OnCompleted), MountResult = MoveTemp(MountResult)]() mutable
			{
				OnCompleted(MoveTemp(MountResult));
			});
	}
	else
	{
		FOnDemandMountCompleted OnCompleted = MoveTemp(Request.OnCompleted);
		OnCompleted(MoveTemp(MountResult));
	}
}

FOnDemandInstallResult FOnDemandIoStore::TickInstallRequest(FOnDemandInternalInstallRequest& InstallRequest)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandIoStore::InstallContent);

	UE_LOG(LogIoStoreOnDemand, Log, TEXT("Ticking install request, ContentHandle='%s'"),
		*LexToString(InstallRequest.Args.ContentHandle));

	FOnDemandInstallResult OutResult;
	FIoStatus& Status					= OutResult.Status;
	FOnDemandInstallProgress& Progress	= OutResult.Progress;

	const double StartTime = FPlatformTime::Seconds();
	ON_SCOPE_EXIT
	{
		OutResult.DurationInSeconds = FPlatformTime::Seconds() - StartTime;
	};

	auto CheckAndSetCancelled = [&InstallRequest, &Status]() -> bool
	{
		if (InstallRequest.IsCancelRequested())
		{
			Status = FIoStatus(EIoErrorCode::Cancelled);
			return true;
		}

		return false;
	};

	if (InstallRequest.Args.ContentHandle.IsValid() == false)
	{
		Status = FIoStatusBuilder(EIoErrorCode::InvalidParameter) << TEXT("Invalid content handle");
		return OutResult;
	}

	if (InstallCache.IsValid() == false)
	{
		Status = FIoStatusBuilder(EIoErrorCode::InvalidParameter) << TEXT("Install cache not initialized");
		return OutResult;
	}

	check(InstallCache.IsValid() && PackageStoreBackend.IsValid()); 

	TAnsiStringBuilder<512> ChunkUrl;
	TSet<FSharedOnDemandContainer> ContainersForInstallation;
	TSet<FPackageId> PackageIdsToInstall;

#if !UE_BUILD_SHIPPING
	if (!GIoStoreBreakOnRequest.IsEmpty())
	{
		if (FCString::Strstr(*InstallRequest.Args.DebugName, *GIoStoreBreakOnRequest))
		{
			UE_DEBUG_BREAK();
		}
	}
#endif

	if (Status = GetContainersAndPackagesForInstall(
		InstallRequest.Args.MountId,
		InstallRequest.Args.TagSets,
		InstallRequest.Args.PackageIds,
		ContainersForInstallation,
		PackageIdsToInstall); !Status.IsOk())
	{
		return OutResult;
	}

	// Its OK for PackageIdsToInstall to be empty at this point. Any chunks not referenced by a package must still be installed.

	// Find all I/O chunks fo the specified list of packages
	Private::EBuildInstallDataOptions BuildInstallDataOptions = Private::EBuildInstallDataOptions::None;
	if (EnumHasAnyFlags(InstallRequest.Args.Options, EOnDemandInstallOptions::InstallSoftReferences))
	{
		BuildInstallDataOptions |= Private::EBuildInstallDataOptions::IncludeSoftReferences;
	}

	Private::FInstallData InstallData;
	TSet<FPackageId> Missing;

	Status = Private::BuildInstallData(ContainersForInstallation, PackageIdsToInstall, BuildInstallDataOptions, InstallData, Missing);
	if (Status.IsOk() == false)
	{
		return OutResult;
	}

	// Check the other I/O backends for missing package chunks
	uint32 MissingCount = 0;
	for (const FPackageId& PackageId : Missing)
	{
		const FIoChunkId ChunkId = CreatePackageDataChunkId(PackageId);
		if (FIoDispatcher::Get().DoesChunkExist(ChunkId) == false)
		{
			UE_CLOG(MissingCount == 0, LogIoStoreOnDemand, Warning, TEXT("Failed to resolve the following chunk(s) for content handle '%s':"),
				*LexToString(InstallRequest.Args.ContentHandle));

			UE_LOG(LogIoStoreOnDemand, Warning, TEXT("ChunkId='%s'"), *LexToString(ChunkId));
			MissingCount++;
		}
	}

	if (MissingCount > 0 && GIoStoreOnDemandTreatMissingChunksAsError)
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Install request failed to due missing chunk(s), ContentHandle='%s'"),
			*LexToString(InstallRequest.Args.ContentHandle));
		Status = FIoStatus(EIoErrorCode::UnknownChunkID);
		return OutResult;
	}

	if (CheckAndSetCancelled())
	{
		return OutResult;
	}

	// Purge
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandIoStore::PurgeInstallCache);

		TSet<FIoHash> ChunksToInstall;
		for (const auto& Kv : InstallData)
		{
			FOnDemandContainer&						Container = *Kv.Key;
			const Private::FContainerInstallData&	Data = Kv.Value;

			for (const TPair<uint32, Private::EChunkCacheState>& ChunkPair : Data.ResolvedChunks)
			{
				const int32 EntryIndex = ChunkPair.Key;

				const FOnDemandChunkEntry& Entry = Container.ChunkEntries[EntryIndex];
				ChunksToInstall.Add(Entry.Hash);
			}
		}

		if (Status = InstallCache->Purge(MoveTemp(ChunksToInstall)); Status.IsOk() == false)
		{
			return OutResult;
		}
	}

	if (CheckAndSetCancelled())
	{
		return OutResult;
	}

	// Download all chunks
	const int32 MaxConcurrentRequests = 16;
	int32 ConcurrentRequests = 0;

	FMultiEndpointHttpClientConfig HttpConfig;
	HttpConfig.MaxConnectionCount = 8;
	HttpConfig.MaxRetryCount = 2;
	HttpConfig.LogCategory = &LogIoStoreOnDemand;

	TUniquePtr<FMultiEndpointHttpClient> HttpClient = FMultiEndpointHttpClient::Create(MoveTemp(HttpConfig));
	if (HttpClient.IsValid() == false)
	{
		Status = FIoStatusBuilder(EIoErrorCode::InvalidCode) << TEXT("Failed to initialize HTTP client");
		return OutResult;
	}

	uint64 TotalChunkCount		= 0;
	uint64 TotalBytes			= 0;
	uint64 ToDownloadChunkCount	= 0;
	uint64 ToDownloadBytes		= 0;
	
	for (Private::FInstallData::ElementType& Kv : InstallData)
	{
		const FOnDemandContainer& Container		= *Kv.Key;
		Private::FContainerInstallData& Data	= Kv.Value;

		for (TPair<uint32, Private::EChunkCacheState>& ChunkPair : Data.ResolvedChunks)
		{
			const int32 EntryIndex						= ChunkPair.Key;
			Private::EChunkCacheState& ChunkCacheState	= ChunkPair.Value;

			const FIoChunkId& ChunkId = Container.ChunkIds[EntryIndex];
			const FOnDemandChunkEntry& ChunkEntry = Container.ChunkEntries[EntryIndex];

			++TotalChunkCount;
			TotalBytes += ChunkEntry.EncodedSize;

			if (InstallCache->IsChunkCached(ChunkEntry.Hash))
			{
				ChunkCacheState = Private::EChunkCacheState::Cached;
				continue;
			}

			ChunkCacheState = Private::EChunkCacheState::NotCached;

			++ToDownloadChunkCount;
			ToDownloadBytes += ChunkEntry.EncodedSize;
		}
	}

	Progress.TotalContentSize = TotalBytes;
	Progress.TotalInstallSize = ToDownloadBytes;

	ProgressInstallRequest(InstallRequest, Progress);

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandIoStore::InstallContent::HttpRequests);
		for (const Private::FInstallData::ElementType& Kv : InstallData)
		{
			const FOnDemandContainer& Container			= *Kv.Key;
			const Private::FContainerInstallData& Data	= Kv.Value;

			for (const TPair<uint32, Private::EChunkCacheState>& ChunkPair : Data.ResolvedChunks)
			{
				const int32 EntryIndex							= ChunkPair.Key;
				const Private::EChunkCacheState ChunkCacheState	= ChunkPair.Value;

				const FIoChunkId& ChunkId						= Container.ChunkIds[EntryIndex];
				const FOnDemandChunkEntry& ChunkEntry			= Container.ChunkEntries[EntryIndex];

				if (ChunkCacheState == Private::EChunkCacheState::Cached)
				{
					continue;
				}

				++ConcurrentRequests;

				HttpClient->Get(
					Container.HostGroup.GetUnderlyingHostGroup(),
					Private::GetChunkUrl(Container, ChunkEntry, ChunkUrl).ToView(),
					[this, &InstallRequest, &OutResult, ChunkId, ChunkEntry, &ConcurrentRequests]
					(FMultiEndpointHttpClientResponse&& HttpResponse)
					{
						ConcurrentRequests--;

						FIoStatus& Status					= OutResult.Status;
						FOnDemandInstallProgress& Progress	= OutResult.Progress;

						if (!Status.IsOk())
						{
							// a different request already failed, don't stomp the status if this one succeeded
							return;
						}
						
						if (!HttpResponse.IsOk())
						{
							Status = FIoStatus(EIoErrorCode::ReadError) << 
								FString::Printf(TEXT("HTTP Status %u, "), HttpResponse.StatusCode) << 
								HttpResponse.Reason;
							return;
						}

						FIoBuffer& Chunk		= HttpResponse.Body;
						const FIoHash ChunkHash	= FIoHash::HashBuffer(Chunk.GetView());
						if (ChunkHash != ChunkEntry.Hash)
						{
							Status = FIoStatus(EIoErrorCode::ReadError, TEXTVIEW("Hash mismatch"));
							return;
						}
						Status = InstallCache->PutChunk(MoveTemp(Chunk), ChunkHash);
						if (!Status.IsOk())
						{
							return;
						}

						// TODO: Is this good enough progress or should it be fine grained bytes from the HttpClient?
						Progress.CurrentInstallSize += ChunkEntry.EncodedSize;
						ProgressInstallRequest(InstallRequest, Progress);
					});

				while (ConcurrentRequests >= MaxConcurrentRequests)
				{
					HttpClient->Tick();
				}

				if ((Status.IsOk() == false) || CheckAndSetCancelled())
				{
					// TODO: Should there be a way to flush/cancel the HTTPClient?
					while (HttpClient->Tick())
						;

					return OutResult;
				}
			}
		}

		while (HttpClient->Tick())
			;
	}

	if (Status.IsOk() == false)
	{
		return OutResult;
	}
	
	if (Status = InstallCache->Flush(); Status.IsOk() == false)
	{
		return OutResult;
	}

	if (CheckAndSetCancelled())
	{
		return OutResult;
	}

	const TSharedPtr<FOnDemandInternalContentHandle>& ContentHandle = InstallRequest.Args.ContentHandle.Handle;
	if (ContentHandle->IoStore.IsValid() == false)
	{
		// First time this content handle is used
		ContentHandle->IoStore = AsWeak(); 
	}

	for (const auto& Kv : InstallData)
	{
		FOnDemandContainer& Container				= *Kv.Key;
		const Private::FContainerInstallData& Data	= Kv.Value;

		{
			UE::TUniqueLock Lock(ContainerMutex);
			FOnDemandChunkEntryReferences& References = Container.FindOrAddChunkEntryReferences(*ContentHandle);
			for (const TPair<uint32, Private::EChunkCacheState>& ChunkPair : Data.ResolvedChunks)
			{
				const int32 EntryIndex = ChunkPair.Key;
				References.Indices[EntryIndex] = true;
			}
		}
	}

	if (InstallData.IsEmpty() == false)
	{
		// Referencers were added so the package store must be refreshed
		PackageStoreBackend->NeedsUpdate(EOnDemandPackageStoreUpdateMode::ReferencedPackages);
	}

	double DurationInSeconds = FPlatformTime::Seconds() - StartTime;
	#if !UE_BUILD_SHIPPING
	if (GIoStoreOnDemandRestrictKibsPerSecond > 0.0f)
	{
		
		float MinSleepTime = ((float)(TotalBytes)) / (GIoStoreOnDemandRestrictKibsPerSecond * 1024.0f);
		float SleepTime = MinSleepTime - (float)(DurationInSeconds);
		if (SleepTime > 0.0f)
		{
			FPlatformProcess::SleepNoStats(SleepTime);
			DurationInSeconds = FPlatformTime::Seconds() - StartTime;
		}
	}
	if (GIoStoreOnDemandMinInstallDurationSeconds > 0.0f)
	{
		if (float SleepTime = GIoStoreOnDemandMinInstallDurationSeconds - float(DurationInSeconds); SleepTime > 0.0f)
		{
			FPlatformProcess::SleepNoStats(SleepTime);
			DurationInSeconds = FPlatformTime::Seconds() - StartTime;
		}
	}
	#endif
	UE_LOG(LogIoStoreOnDemand, Log, TEXT("Downloaded %llu (%.2lf MiB) of total %llu (%.2lf MiB) requested chunk(s), Duration=%.2lfs, ContentHandle='%s'"),
		ToDownloadChunkCount, double(ToDownloadBytes) / 1024.0 / 1024.0, TotalChunkCount, double(TotalBytes) / 1024.0 / 1024.0, DurationInSeconds, *LexToString(*ContentHandle));

	return OutResult;
}

void FOnDemandIoStore::CompleteInstallRequest(FSharedInternalInstallRequest Request, FOnDemandInstallResult&& InstallResult)
{
	FOnDemandInstallRequest::EStatus Status = FOnDemandInstallRequest::EStatus::None;
	switch (InstallResult.Status.GetErrorCode())
	{
		case EIoErrorCode::Ok:
			Status = FOnDemandInstallRequest::Ok;
			break;
		case EIoErrorCode::Cancelled:
			Status = FOnDemandInstallRequest::Cancelled;
			break;
		default:
			Status = FOnDemandInstallRequest::Error;
			break;
	}

	if (!Request->OnCompleted)
	{
		Request->Status.store(Status);
	}
	else if (EnumHasAnyFlags(Request->Args.Options, EOnDemandInstallOptions::CallbackOnGameThread))
	{
		ExecuteOnGameThread(
			UE_SOURCE_LOCATION,
			[Request, InstallResult = MoveTemp(InstallResult), Status]() mutable
			{
				FOnDemandInstallCompleted OnCompleted = MoveTemp(Request->OnCompleted);
				OnCompleted(MoveTemp(InstallResult));
				Request->Status.store(Status);
			});
	}
	else
	{
		FOnDemandInstallCompleted OnCompleted = MoveTemp(Request->OnCompleted);
		OnCompleted(MoveTemp(InstallResult));
		Request->Status.store(Status);
	}
}

void FOnDemandIoStore::ProgressInstallRequest(const FOnDemandInternalInstallRequest& Request, const FOnDemandInstallProgress& Progress)
{
	if (!Request.OnProgress)
	{
		return;
	}

	if (EnumHasAnyFlags(Request.Args.Options, EOnDemandInstallOptions::CallbackOnGameThread))
	{
		ExecuteOnGameThread(
			UE_SOURCE_LOCATION,
			[&Request, Progress]()
			{
				Request.OnProgress(Progress);
			});
	}
	else
	{
		Request.OnProgress(Progress);
	}
}

void FOnDemandIoStore::CompletePurgeRequest(FPurgeRequest& Request, FOnDemandPurgeResult&& Result)
{
	if (!Request.OnCompleted)
	{
		return;
	}

	if (EnumHasAnyFlags(Request.Args.Options, EOnDemandPurgeOptions::CallbackOnGameThread))
	{
		ExecuteOnGameThread(
			UE_SOURCE_LOCATION,
			[OnCompleted = MoveTemp(Request.OnCompleted), Result = MoveTemp(Result)]() mutable
			{
				OnCompleted(MoveTemp(Result));
			});
	}
	else
	{
		FOnDemandPurgeCompleted OnCompleted = MoveTemp(Request.OnCompleted);
		OnCompleted(MoveTemp(Result));
	}
}

void FOnDemandIoStore::CompleteDefragRequest(FDefragRequest& Request, FOnDemandDefragResult&& Result)
{
	if (!Request.OnCompleted)
	{
		return;
	}

	if (EnumHasAnyFlags(Request.Args.Options, EOnDemandDefragOptions::CallbackOnGameThread))
	{
		ExecuteOnGameThread(
			UE_SOURCE_LOCATION,
			[OnCompleted = MoveTemp(Request.OnCompleted), Result = MoveTemp(Result)]() mutable
			{
				OnCompleted(MoveTemp(Result));
			});
	}
	else
	{
		FOnDemandDefragCompleted OnCompleted = MoveTemp(Request.OnCompleted);
		OnCompleted(MoveTemp(Result));
	}
}

void FOnDemandIoStore::OnEncryptionKeyAdded(const FGuid& Id, const FAES::FAESKey& Key)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandIoStore::OnEncryptionKeyAdded);

	TUniqueLock Lock(ContainerMutex);

	bool bAddedContainerHeaders = false;

	for (FSharedOnDemandContainer& Container : Containers)
	{
		if (EnumHasAnyFlags(Container->Flags, EOnDemandContainerFlags::PendingEncryptionKey) == false)
		{
			continue;
		}

		FGuid KeyGuid;
		ensure(FGuid::Parse(Container->EncryptionKeyGuid, KeyGuid));

		if (FEncryptionKeyManager::Get().TryGetKey(KeyGuid, Container->EncryptionKey) == false)
		{
			continue;
		}

		UE_LOG(LogIoStoreOnDemand, Log, TEXT("Mounting container (found encryption key) '%s', Entries=%d, Flags='%s'"),
				*Container->Name, Container->ChunkEntries.Num(), *LexToString(Container->Flags));

		EnumRemoveFlags(Container->Flags, EOnDemandContainerFlags::PendingEncryptionKey);
		
		Container->EncryptionKeyGuid.Empty();

		const FString ContainerName		= Container->UniqueName();
		const uint32 ContainerNameHash	= GetTypeHash(ContainerName);

		if (FIoBuffer* EncodedHeader = PendingContainerHeaders.FindByHash(ContainerNameHash, ContainerName))
		{
			const FIoChunkId ChunkId			= CreateContainerHeaderChunkId(Container->ContainerId);
			const FOnDemandChunkInfo ChunkInfo	= FOnDemandChunkInfo::Find(Container, ChunkId);

			if (ensure(ChunkInfo.IsValid()))
			{
				TIoStatusOr<FSharedContainerHeader> Header = Private::DeserializeContainerHeader(
					ChunkInfo,
					EncodedHeader->GetView(),
					EnumHasAnyFlags(Container->Flags, EOnDemandContainerFlags::WithSoftReferences));

				if (ensure(Header.IsOk()))
				{
					Container->Header = Header.ConsumeValueOrDie();
					bAddedContainerHeaders = true;
				}
				else
				{
					UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to deserialize header when mounting container '%s', Entries=%d, Flags='%s'"),
						*Container->Name, Container->ChunkEntries.Num(), *LexToString(Container->Flags));
				}
			}

			PendingContainerHeaders.RemoveByHash(ContainerNameHash, ContainerName);
		}
	}

	if (bAddedContainerHeaders)
	{
		PackageStoreBackend->NeedsUpdate();
	}
}

void FOnDemandIoStore::CreateContainersFromToc(
	FStringView MountId,
	FStringView TocPath,
	FOnDemandToc& Toc,
	const TArray<FString>& ExistingContainers,
	TArray<FSharedOnDemandContainer>& Out)
{
	static FName AssetClassName(TEXT("OnDemandIoStore"));
	LLM_SCOPE_BYNAME(TEXT("FileSystem/OnDemandIoStore"));
	LLM_TAGSET_SCOPE(FName(MountId), ELLMTagSet::Assets);
	LLM_TAGSET_SCOPE(AssetClassName, ELLMTagSet::AssetClasses);
	UE_TRACE_METADATA_SCOPE_ASSET_FNAME(FName(MountId), AssetClassName, FName(TocPath));
	const FOnDemandTocHeader& Header = Toc.Header;
	const FName CompressionFormat(Header.CompressionFormat);

	TStringBuilder<128> Sb;
	FStringView ChunksDirectory;
	{
		if (TocPath.IsEmpty() == false)
		{
			//Algo::Transform(TocPath, AppendChars(Sb), FChar::ToLower);
			FPathViews::Append(Sb, TocPath);
		}
		else
		{
			// Algo::Transform(Toc.Header.ChunksDirectory, AppendChars(Sb), FChar::ToLower);
			FPathViews::Append(Sb, Toc.Header.ChunksDirectory);
		}
		FPathViews::Append(Sb, TEXT("chunks"));

		ChunksDirectory = Sb;
		if (ChunksDirectory.StartsWith('/'))
		{
			ChunksDirectory.RemovePrefix(1);
		}
		if (ChunksDirectory.EndsWith('/'))
		{
			ChunksDirectory.RemoveSuffix(1);
		}
	}

	const EOnDemandTocFlags TocFlags = static_cast<EOnDemandTocFlags>(Toc.Header.Flags);
	for (FOnDemandTocContainerEntry& ContainerEntry : Toc.Containers)
	{
		if (ExistingContainers.Contains(ContainerEntry.ContainerName))
		{
			continue;
		}

		FSharedOnDemandContainer Container = MakeShared<FOnDemandContainer>();
		Container->Name					= MoveTemp(ContainerEntry.ContainerName);
		Container->MountId				= MountId;
		Container->ChunksDirectory		= StringCast<ANSICHAR>(ChunksDirectory.GetData(), ChunksDirectory.Len());
		Container->EncryptionKeyGuid	= MoveTemp(ContainerEntry.EncryptionKeyGuid);
		Container->BlockSize			= Header.BlockSize;
		Container->BlockSizes			= MoveTemp(ContainerEntry.BlockSizes);
		Container->BlockHashes			= MoveTemp(ContainerEntry.BlockHashes);
		Container->ContainerId			= ContainerEntry.ContainerId;
		Container->HostGroupName		= Toc.Header.HostGroupName.IsEmpty() ? FOnDemandHostGroup::DefaultName : FName(Toc.Header.HostGroupName);

		Container->CompressionFormats.Reserve(1);
		Container->CompressionFormats.Add(CompressionFormat);

		const EIoContainerFlags ContainerFlags = static_cast<EIoContainerFlags>(ContainerEntry.ContainerFlags);
		if (EnumHasAnyFlags(ContainerFlags, EIoContainerFlags::Encrypted))
		{
			EnumAddFlags(Container->Flags, EOnDemandContainerFlags::Encrypted);
		}
		if (EnumHasAnyFlags(TocFlags, EOnDemandTocFlags::InstallOnDemand))
		{
			EnumAddFlags(Container->Flags, EOnDemandContainerFlags::InstallOnDemand);
		}
		else if (EnumHasAnyFlags(TocFlags, EOnDemandTocFlags::StreamOnDemand))
		{
			EnumAddFlags(Container->Flags, EOnDemandContainerFlags::StreamOnDemand);
		}

		//TODO: Sort before uploading
		ContainerEntry.Entries.Sort([](const FOnDemandTocEntry& Lhs, const FOnDemandTocEntry& Rhs)
		{
			return Lhs.ChunkId < Rhs.ChunkId;
		});

		const int32	EntryCount		= ContainerEntry.Entries.Num();
		const uint64 TotalEntrySize = (sizeof(FIoChunkId) + sizeof(FOnDemandTocEntry)) * EntryCount;
		Container->ChunkEntryData	= MakeUnique<uint8[]>(TotalEntrySize);
		Container->ChunkIds			= MakeArrayView<FIoChunkId>(reinterpret_cast<FIoChunkId*>(Container->ChunkEntryData.Get()), EntryCount);
		Container->ChunkEntries		= MakeArrayView<FOnDemandChunkEntry>(
			reinterpret_cast<FOnDemandChunkEntry*>(Container->ChunkIds.GetData() + EntryCount), EntryCount);

		for (int32 EntryIndex = 0; EntryIndex < EntryCount; EntryIndex++)
		{
			const FOnDemandTocEntry& TocEntry = ContainerEntry.Entries[EntryIndex];

			Container->ChunkIds[EntryIndex]		= TocEntry.ChunkId;
			Container->ChunkEntries[EntryIndex]	= FOnDemandChunkEntry
			{
				.Hash					= TocEntry.Hash,
				.RawSize				= uint32(TocEntry.RawSize),
				.EncodedSize			= uint32(TocEntry.EncodedSize),
				.BlockOffset			= TocEntry.BlockOffset,
				.BlockCount				= TocEntry.BlockCount,
				.CompressionFormatIndex	= 0
			};
		}

		const uint32 ContainerIndex = Out.Num();
		for (FOnDemandTocTagSet& TagSet : Toc.TagSets)
		{
			for (FOnDemandTocTagSetPackageList& ContainerPackageIndices : TagSet.Packages)
			{
				if (ContainerPackageIndices.ContainerIndex == ContainerIndex)
				{
					FOnDemandTagSet& NewTagSet = Container->TagSets.AddDefaulted_GetRef();
					NewTagSet.Tag = TagSet.Tag;
					NewTagSet.PackageIndicies = MoveTemp(ContainerPackageIndices.PackageIndicies);
					break;
				}
			}
		}

		// Do not count output container memory as being allocated for utocs
		LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::Assets);
		LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::AssetClasses);
		UE_TRACE_METADATA_CLEAR_SCOPE();
		Out.Add(MoveTemp(Container));
	}
}

FIoStatus FOnDemandIoStore::GetContainersAndPackagesForInstall(
	FStringView MountId,
	const TArray<FString>& TagSets,
	const TArray<FPackageId>& PackageIds,
	TSet<FSharedOnDemandContainer>& OutContainersForInstallation, 
	TSet<FPackageId>& OutPackageIdsToInstall) const
{
	OutContainersForInstallation.Reset();
	{
		UE::TUniqueLock Lock(ContainerMutex);

		OutContainersForInstallation.Reserve(Containers.Num());
		for (const FSharedOnDemandContainer& Container : Containers)
		{
			if (Container->HasAnyFlags(EOnDemandContainerFlags::InstallOnDemand) == false)
			{
				continue;
			}

			if (Container->HasAnyFlags(EOnDemandContainerFlags::PendingEncryptionKey))
			{
				check(Container->HasAnyFlags(EOnDemandContainerFlags::Mounted) == false);
				if (MountId == Container->MountId)
				{
					check(EnumHasAnyFlags(Container->Flags, EOnDemandContainerFlags::Mounted) == false);
					FIoStatus Status = FIoStatusBuilder(EIoErrorCode::PendingEncryptionKey)
						<< TEXT("Trying to install content from encrypted container '")
						<< Container->Name
						<< TEXT("'");
					return Status;
				}

				continue;
			}
			check(Container->HasAnyFlags(EOnDemandContainerFlags::Mounted));
			OutContainersForInstallation.Add(Container);
		}
	}

	// It's not allowed to install all content
	if (MountId.IsEmpty() && TagSets.IsEmpty() && PackageIds.IsEmpty())
	{
		OutContainersForInstallation.Reset();
		FIoStatus Status = FIoStatusBuilder(EIoErrorCode::InvalidCode)
			<< TEXT("Trying to install content from all mounted containers");
		return Status;
	}

	const bool bInstallAllPackages = TagSets.IsEmpty() && PackageIds.IsEmpty();
	if (bInstallAllPackages)
	{
		check(MountId.IsEmpty() == false);
		for (const FSharedOnDemandContainer& Container : OutContainersForInstallation)
		{
			if (Container->Header.IsValid() == false || MountId != Container->MountId)
			{
				continue;
			}
			UE_LOG(LogIoStoreOnDemand, Log, TEXT("Installing all %d package(s) from container '%s'"),
				Container->ChunkIds.Num(), *Container->UniqueName());

			OutPackageIdsToInstall.Append(Container->Header->PackageIds);
		}

		return FIoStatus::Ok;
	}

	// Add packages from matching tags
	for (const FSharedOnDemandContainer& Container : OutContainersForInstallation)
	{
		if (Container->Header.IsValid() == false || (!MountId.IsEmpty() && MountId != Container->MountId))
		{
			continue;
		}

		for (const FString& Tag : TagSets)
		{
			const int32 NumBeforeTag = OutPackageIdsToInstall.Num();
			for (const FOnDemandTagSet& TagSet : Container->TagSets)
			{
				if (TagSet.Tag == Tag)
				{
					UE_LOG(LogIoStoreOnDemand, Log, TEXT("Installing %d package(s) with tag '%s' from container '%s'"),
						TagSet.PackageIndicies.Num(), *TagSet.Tag, *Container->UniqueName());

					OutPackageIdsToInstall.Reserve(TagSet.PackageIndicies.Num());
					for (const uint32 PackageIndex : TagSet.PackageIndicies)
					{
						const FPackageId PackageId = Container->Header->PackageIds[IntCastChecked<int32>(PackageIndex)];
						OutPackageIdsToInstall.Add(PackageId);
					}
				}
			}
			UE_LOG(LogIoStoreOnDemand, Log, TEXT("Installing total %d package(s) with tag '%s'"), OutPackageIdsToInstall.Num() - NumBeforeTag, *Tag)
		}
	}

	// Finally add any specified package ID(s) 
	OutPackageIdsToInstall.Append(PackageIds);

	return FIoStatus::Ok;
}

void FOnDemandIoStore::ReleaseContent(FOnDemandInternalContentHandle& ContentHandle)
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/OnDemandIoStore"));
	UE_LOG(LogIoStoreOnDemand, Log, TEXT("Releasing content handle, %s"), *LexToString(ContentHandle));

	UE::TUniqueLock Lock(ContainerMutex);

	for (FSharedOnDemandContainer& Container : Containers)
	{
		if (EnumHasAnyFlags(Container->Flags, EOnDemandContainerFlags::StreamOnDemand))
		{
			continue;
		}

		Container->ChunkEntryReferences.SetNum(
			Algo::RemoveIf(
				Container->ChunkEntryReferences,
				[ContentHandleId = ContentHandle.HandleId()](const FOnDemandChunkEntryReferences& Refs)
				{ 
					return Refs.ContentHandleId == ContentHandleId;
				}));
	}

	// Package store needs to be aware of install state
	PackageStoreBackend->NeedsUpdate(EOnDemandPackageStoreUpdateMode::ReferencedPackages);
}

void FOnDemandIoStore::GetReferencedContent(TArray<FSharedOnDemandContainer>& OutContainers, TArray<TBitArray<>>& OutChunkEntryIndices, bool bPackageStore)
{
	UE::TUniqueLock Lock(ContainerMutex);
	for (FSharedOnDemandContainer& Container : Containers)
	{
		if (EnumHasAnyFlags(Container->Flags, EOnDemandContainerFlags::StreamOnDemand))
		{
			continue;
		}

		if (Container->HasAnyFlags(EOnDemandContainerFlags::PendingEncryptionKey))
		{
			continue;
		}

		if (bPackageStore && Container->Header.IsValid() == false)
		{
			// Package store doesn't care about containers without packages
			continue;
		}

		TBitArray<> Indices = Container->GetReferencedChunkEntries();
		if (Indices.IsEmpty() && bPackageStore)
		{
			// Package store wants to know about about containers with packages even if there are not references yet
			Indices.SetNum(Container->ChunkEntries.Num(), false);
		}

		if (Indices.IsEmpty() == false)
		{
			OutContainers.Add(Container);
			OutChunkEntryIndices.Add(MoveTemp(Indices));
		}
	}
}

void FOnDemandIoStore::GetReferencedContentByHandle(TMap<FOnDemandWeakContentHandle, TArray<FOnDemandContainerChunkEntryReferences>>& OutReferencesByHandle) const
{
	UE::TUniqueLock Lock(ContainerMutex);
	for (const FSharedOnDemandContainer& Container : Containers)
	{
		for (const FOnDemandChunkEntryReferences& Refs : Container->ChunkEntryReferences)
		{
			FOnDemandWeakContentHandle WeakHandle = FOnDemandWeakContentHandle::FromUnsafeHandle(Refs.ContentHandleId);
			TArray<FOnDemandContainerChunkEntryReferences>& Entries = OutReferencesByHandle.FindOrAdd(WeakHandle);
			Entries.Add(FOnDemandContainerChunkEntryReferences
			{
				.Container	= Container,
				.Indices	= Refs.Indices
			});
		}
	}
}

void FOnDemandIoStore::CancelInstallRequest(FSharedInternalInstallRequest InstallRequest)
{
	check(InstallRequest.IsValid());

#if UE_ENABLE_IAD_REQUEST_THREAD
	Installer->Cancel(InstallRequest);
#else
	// Cancel the request if the error code is unknown otherwise the request will be completed in the tick loop 
	EIoErrorCode Expected = EIoErrorCode::Unknown;
	if (InstallRequest->ErrorCode.compare_exchange_strong(Expected, EIoErrorCode::Cancelled))
	{
		UE_LOG(LogIoStoreOnDemand, Log, TEXT("Cancelling install request, %s"), *LexToString(*InstallRequest));
		FOnDemandInstallResult InstallResult
		{
			.Status				= FIoStatus(EIoErrorCode::Cancelled),
			.DurationInSeconds 	= FPlatformTime::Seconds() - InstallRequest->StartTime
		};
		CompleteInstallRequest(InstallRequest, MoveTemp(InstallResult));
	}
#endif
}

void FOnDemandIoStore::UpdateInstallRequestPriority(FSharedInternalInstallRequest InstallRequest, int32 NewPriority)
{
#if UE_ENABLE_IAD_REQUEST_THREAD
	Installer->UpdatePriority(InstallRequest, NewPriority);
#else
	{
		UE::TUniqueLock Lock(RequestMutex);
		InstallRequest->Args.Priority = NewPriority;
	}
#endif
}

FOnDemandCacheUsage FOnDemandIoStore::GetCacheUsage(const FOnDemandGetCacheUsageArgs& Args) const
{
	if (EnumHasAnyFlags(Args.Options, EOnDemandGetCacheUsageOptions::DumpHandlesToLog))
	{
		TMap<FOnDemandWeakContentHandle, TArray<FOnDemandContainerChunkEntryReferences>> RefsByHandle;
		GetReferencedContentByHandle(RefsByHandle);

		for (const TPair<FOnDemandWeakContentHandle, TArray<FOnDemandContainerChunkEntryReferences>>& Kv : RefsByHandle)
		{
			const FOnDemandWeakContentHandle& WeakHandle = Kv.Key;
			const TArray<FOnDemandContainerChunkEntryReferences>& ContainerReferences = Kv.Value;

			uint64 ReferencedBytesByHandle = 0;
			for (const FOnDemandContainerChunkEntryReferences& Refs : ContainerReferences)
			{
				for (int32 EntryIndex = 0; const FOnDemandChunkEntry & ChunkEntry : Refs.Container->ChunkEntries)
				{
					if (Refs.Indices[EntryIndex])
					{
						ReferencedBytesByHandle += ChunkEntry.EncodedSize;
					}
					EntryIndex++;
				}
			}

			if (ReferencedBytesByHandle > 0)
			{
				UE_LOG(LogIoStoreOnDemand, Log, TEXT("HandleId=0x%llX, DebugName='%s', ReferencedBytes=%.2lf KiB"),
					WeakHandle.HandleId, *WeakHandle.DebugName, double(ReferencedBytesByHandle) / 1024.0);
			}
		}
	}

	FOnDemandCacheUsage CacheUsage;
	if (InstallCache.IsValid())
	{
		CacheUsage.InstallCache = InstallCache->GetCacheUsage();
	}

	if (StreamingBackend.IsValid())
	{
		CacheUsage.StreamingCache = StreamingBackend->GetCacheUsage();
	}

	return CacheUsage;
}

bool FOnDemandIoStore::IsOnDemandStreamingEnabled() const
{
	return StreamingBackend != nullptr;
}

void FOnDemandIoStore::SetStreamingOptions(EOnDemandStreamingOptions Options) 
{
	StreamingOptions = Options;
	if (StreamingBackend.IsValid())
	{
		StreamingBackend->SetBulkOptionalEnabled(EnumHasAnyFlags(Options, EOnDemandStreamingOptions::OptionalBulkDataDisabled) == false);
	}
}

void FOnDemandIoStore::ReportAnalytics(TArray<FAnalyticsEventAttribute>& OutAnalyticsArray) const
{
	if (StreamingBackend.IsValid())
	{
		return StreamingBackend->ReportAnalytics(OutAnalyticsArray);
	}
}

TUniquePtr<IAnalyticsRecording> FOnDemandIoStore::StartAnalyticsRecording() const
{
	if (StreamingBackend.IsValid())
	{
		return StreamingBackend->StartAnalyticsRecording();
	}

	return TUniquePtr<IAnalyticsRecording>();
}

} // namespace UE::IoStore

////////////////////////////////////////////////////////////////////////////////
FStringBuilderBase& operator<<(FStringBuilderBase& Sb, UE::IoStore::EOnDemandContainerFlags Flags)
{
	using namespace UE::IoStore;

	static const TCHAR* Names[]
	{
		TEXT("None"),
		TEXT("PendingEncryptionKey"),
		TEXT("Mounted"),
		TEXT("StreamOnDemand"),
		TEXT("InstallOnDemand"),
		TEXT("Encrypted"),
		TEXT("WithSoftReferences"),
		TEXT("PendingHostGroup")
	};

	if (Flags == EOnDemandContainerFlags::None)
	{
		Sb << TEXT("None");
		return Sb;
	}

	constexpr uint32 BitCount = 1 + FMath::CountTrailingZerosConstExpr(
		static_cast<std::underlying_type_t<EOnDemandContainerFlags>>(EOnDemandContainerFlags::Last));
	static_assert(UE_ARRAY_COUNT(Names) == BitCount + 1, "Please update names list");

	for (int32 Idx = 0; Idx < BitCount; ++Idx)
	{
		const EOnDemandContainerFlags FlagToTest = static_cast<EOnDemandContainerFlags>(1 << Idx);
		if (EnumHasAnyFlags(Flags, FlagToTest))
		{
			if (Sb.Len())
			{
				Sb << TEXT("|");
			}
			Sb << Names[Idx + 1];
		}
	}

	return Sb;
}

FString LexToString(UE::IoStore::EOnDemandContainerFlags Flags)
{
	TStringBuilder<128> Sb;
	Sb << Flags;
	return FString::ConstructFromPtrSize(Sb.ToString(), Sb.Len());
}

