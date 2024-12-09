// Copyright Epic Games, Inc. All Rights Reserved.

#include "IO/IoStoreOnDemand.h"

#include "Containers/StringView.h"
#include "HAL/FileManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "IO/IoStatus.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/PathViews.h"
#include "Modules/ModuleManager.h"
#include "OnDemandConfig.h"
#include "OnDemandIoStore.h"
#include "OnDemandHttpClient.h"
#include "OnDemandIoDispatcherBackend.h"
#include "Statistics.h"
#if !UE_BUILD_SHIPPING
#include "Misc/PackageName.h"
#endif //!UE_BUILD_SHIPPING

#if PLATFORM_WINDOWS
#	include <Windows/AllowWindowsPlatformTypes.h>
#		include <winsock2.h>
#	include <Windows/HideWindowsPlatformTypes.h>
#endif //PLATFORM_WINDOWS

DEFINE_LOG_CATEGORY(LogIoStoreOnDemand);
DEFINE_LOG_CATEGORY(LogIas);

namespace UE::IoStore
{

TSharedPtr<FOnDemandIoStore, ESPMode::ThreadSafe> GOnDemandIoStore;

///////////////////////////////////////////////////////////////////////////////
#if !UE_BUILD_SHIPPING
namespace Commands
{

////////////////////////////////////////////////////////////////////////////////
static TIoStatusOr<FOnDemandHostGroup> SplitHostAndTocUrl(FStringView Url, FStringView& OutTocRelativUrl)
{
	if (Url.StartsWith(TEXTVIEW("http")) == false)
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Invalid URL protocol"));
	}

	int32 Delim = INDEX_NONE;
	if (Url.FindChar(':', Delim) == false)
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Invalid URL"));
	}

	const int32 ProtocolDelim = Delim + 3;
	if (Url.RightChop(ProtocolDelim).FindChar('/', Delim) == false)
	{
		return FIoStatus(EIoErrorCode::InvalidParameter, TEXT("Failed to find host and TOC path delimiter"));
	}

	const FStringView Host	= Url.Left(ProtocolDelim + Delim);
	OutTocRelativUrl		= Url.RightChop(Host.Len());

	return FOnDemandHostGroup::Create(Host);
}

////////////////////////////////////////////////////////////////////////////////
static void PurgeInstallCache()
{
	if (UE::IoStore::IOnDemandIoStore* IoStore = UE::IoStore::TryGetOnDemandIoStore())
	{
		UE_LOG(LogIoStoreOnDemand, Display, TEXT("Purging on demand install cache"));
		IoStore->Purge(FOnDemandPurgeArgs(), [](const FOnDemandPurgeResult& Result)
		{
			if (Result.Status.IsOk())
			{
				UE_LOG(LogIoStoreOnDemand, Display, TEXT("Purged on demand install cache"));
			}
			else
			{
				UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed Purged on demand install cache: %s"), *Result.Status.ToString());
			}
		});
	}
	else
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Purge install cache failed, reason 'I/O store on-demand module not initialized'"));
	}
}

////////////////////////////////////////////////////////////////////////////////
static void PrintCacheUsage()
{
	if (UE::IoStore::IOnDemandIoStore* IoStore = UE::IoStore::TryGetOnDemandIoStore())
	{
		TIoStatusOr<FOnDemandCacheUsage> MaybeUsage = IoStore->GetCacheUsage();
		if (!MaybeUsage.IsOk())
		{
			UE_LOG(LogIoStoreOnDemand, Error, TEXT("iostore.CacheUsage failed: %s"), *MaybeUsage.Status().ToString());
			return;
		}

		const FOnDemandCacheUsage CacheUsage = MaybeUsage.ConsumeValueOrDie();
		UE_LOG(LogIoStoreOnDemand, Display, TEXT("iostore.CacheUsage"));
		TStringBuilder<512> Sb;
		Sb << TEXTVIEW("InstallCache: ") << CacheUsage.InstallCache << TEXTVIEW(", StreamingCache: ") << CacheUsage.StreamingCache;
		UE_LOG(LogIoStoreOnDemand, Display, TEXT("%s"), Sb.ToString());
	}
	else
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Print cache usage failed, reason 'I/O store on-demand module not initialized'"));
	}
}

////////////////////////////////////////////////////////////////////////////////
static void MountUrl(const TArray<FString>& Args)
{
	FIoStoreOnDemandModule* IoStoreOnDemand = FModuleManager::Get().GetModulePtr<FIoStoreOnDemandModule>(TEXT("IoStoreOnDemand"));
	if (IoStoreOnDemand == nullptr)
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to load I/O store on-demand module."));
		return;
	}

	if (Args.Num() < 2)
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Not enough arguments."));
		return;
	}

	FString Url = Args[0];
	Url.TrimQuotesInline();

	FStringView TocRelativeUrl;
	TIoStatusOr<FOnDemandHostGroup> HostGroup = SplitHostAndTocUrl(Url, TocRelativeUrl);
	if (HostGroup.IsOk() == false)
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("%s"), *HostGroup.Status().ToString());
		return;
	}

	EOnDemandMountOptions Options = EOnDemandMountOptions::StreamOnDemand;
	const FString& Arg = Args[1];
	if (Arg.ToLower().Contains(TEXT("install")))
	{
		Options = EOnDemandMountOptions::InstallOnDemand; 
	}
	const FString& MountId = Args.Num() > 2 ? Args[2] : Url; 

	UE::IoStore::GetOnDemandIoStore().Mount(
		FOnDemandMountArgs
		{
			.MountId = MountId,
			.TocRelativeUrl = FString(TocRelativeUrl),
			.HostGroup = HostGroup.ConsumeValueOrDie(),
			.Options = Options
		},
		[](FOnDemandMountResult MountResult)
		{
			UE_CLOG(!MountResult.Status.IsOk(), LogIas, Error,
				TEXT("Failed to mount TOC for '%s', reason '%s'"), *MountResult.MountId, *MountResult.Status.ToString());
		});
}

////////////////////////////////////////////////////////////////////////////////
static void MountFile(const TArray<FString>& Args)
{
	FIoStoreOnDemandModule* IoStoreOnDemand = FModuleManager::Get().GetModulePtr<FIoStoreOnDemandModule>(TEXT("IoStoreOnDemand"));
	if (IoStoreOnDemand == nullptr)
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to load I/O store on-demand module."));
		return;
	}

	if (Args.Num() < 3)
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Not enough arguments."));
		return;
	}

	TArray<FOnDemandMountArgs> AllMountArgs;
	FString FilenameOrWildcard = Args[0];
	FilenameOrWildcard.TrimQuotesInline();
	TArray<FString> FilePaths;

	const FString ContentDir = FString::Printf(TEXT("%sPaks/"), *FPaths::ProjectContentDir());
	IFileManager& Ifm = IFileManager::Get();
	Ifm.IterateDirectoryRecursively(
		*ContentDir,
		[&FilenameOrWildcard, &FilePaths, &ContentDir](const TCHAR* FilenameOrDirectory, bool bIsDirectory)
		{
			if (bIsDirectory == false)
			{
				FString FilePath(FilenameOrDirectory);
				if (FPathViews::GetExtension(FilePath) == TEXT("uondemandtoc"))
				{
					FStringView Filename = FPathViews::GetBaseFilename(FilePath);
					if (Filename == FilenameOrWildcard || FString(Filename).MatchesWildcard(FilenameOrWildcard))
					{
						FilePaths.Add(FilenameOrDirectory);
					}
				}
			}
			return true;
		});

	if (FilePaths.IsEmpty())
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to find any on-demand TOC file(s) matching '%s'"), *FilenameOrWildcard);
		return;
	}

	EOnDemandMountOptions Options = EOnDemandMountOptions::StreamOnDemand;
	if (Args[1].ToLower().Contains(TEXT("install")))
	{
		Options = EOnDemandMountOptions::InstallOnDemand; 
	}

	FString HostPath = Args[2];
	HostPath.TrimQuotesInline();
	FStringView TocRelativeUrl;
	TIoStatusOr<FOnDemandHostGroup> HostGroup = SplitHostAndTocUrl(HostPath, TocRelativeUrl);
	if (HostGroup.IsOk() == false)
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("%s"), *HostGroup.Status().ToString());
		return;
	}

	const FString& MountId = Args.Num() > 3 ? Args[3] : FilePaths[0];
	for (const FString& FilePath : FilePaths)
	{
		FOnDemandMountArgs& MountArgs	= AllMountArgs.AddDefaulted_GetRef();
		MountArgs.FilePath				= FilePath;
		MountArgs.HostGroup				= HostGroup.ConsumeValueOrDie();
		MountArgs.TocRelativeUrl		= TocRelativeUrl;
		MountArgs.MountId				= MountId;
	}

	if (AllMountArgs.IsEmpty())
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to parse mount arguments"));
		return;
	}

	for (FOnDemandMountArgs& MountArgs : AllMountArgs)
	{
		MountArgs.Options = Options;
		UE::IoStore::GetOnDemandIoStore().Mount(
			MoveTemp(MountArgs),
			[](FOnDemandMountResult MountResult)
			{
				UE_CLOG(!MountResult.Status.IsOk(), LogIas, Error,
					TEXT("Failed to mount TOC for '%s', reason '%s'"), *MountResult.MountId, *MountResult.Status.ToString());
			});
	}
}

////////////////////////////////////////////////////////////////////////////////
static void InstallPackage(const TArray<FString>& Args)
{
	if (Args.Num() < 1)
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Not enough arguments."));
		return;
	}

	FIoStoreOnDemandModule* IoStoreOnDemand = FModuleManager::Get().GetModulePtr<FIoStoreOnDemandModule>(TEXT("IoStoreOnDemand"));
	if (IoStoreOnDemand == nullptr)
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to load I/O store on-demand module."));
		return;
	}

	FString PackageName = Args[0];
	PackageName.TrimQuotesInline();
	FPackageId PackageId;
	if (FPackageName::IsValidLongPackageName(PackageName))
	{
		PackageId = FPackageId::FromName(FName(*PackageName));
	}

	if (PackageId.IsValid() == false)
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Invalid package name '%s'"), *PackageName);
		return;
	}

	static FOnDemandContentHandle DefaultContentHandle = FOnDemandContentHandle::Create(TEXT("ConsoleCommand"));

	FOnDemandInstallArgs InstallArgs;
	InstallArgs.PackageIds.Add(PackageId);
	InstallArgs.ContentHandle = DefaultContentHandle;

	UE::IoStore::GetOnDemandIoStore().Install(
		MoveTemp(InstallArgs),
		[PackageName = MoveTemp(PackageName)](FOnDemandInstallResult InstallResult)
		{
			if (InstallResult.Status.IsOk())
			{
				UE_LOG(LogIoStoreOnDemand, Log, TEXT("Successfully installed package '%s'"), *PackageName);
			}
			else
			{
				UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to install package '%s', reason '%s'"),
					*PackageName, *InstallResult.Status.ToString());
			}
		});
}

////////////////////////////////////////////////////////////////////////////////
static FAutoConsoleCommand PurgeCacheCommand(
	TEXT("iostore.PurgeInstallCache"),
	TEXT("Purge On Demand Install Cache"),
	FConsoleCommandDelegate::CreateStatic(PurgeInstallCache),
	ECVF_Cheat);

static FAutoConsoleCommand PrintCacheUsageCommand(
	TEXT("iostore.CacheUsage"),
	TEXT("print cache usage"),
	FConsoleCommandDelegate::CreateStatic(PrintCacheUsage),
	ECVF_Cheat);

static FAutoConsoleCommand MountUrlCommand(
	TEXT("iostore.MountUrl"),
	TEXT("<URL> <Install|Stream> <MountId>"),
	FConsoleCommandWithArgsDelegate::CreateStatic(MountUrl));

static FAutoConsoleCommand MountFileCommand(
	TEXT("iostore.MountFile"),
	TEXT("<Filename|Wildcard> <Install|Stream> <HostPath> <MountId>"),
	FConsoleCommandWithArgsDelegate::CreateStatic(MountFile));

static FAutoConsoleCommand InstallPackageCommand(
	TEXT("iostore.InstallPackage"),
	TEXT("<PackageName>"),
	FConsoleCommandWithArgsDelegate::CreateStatic(InstallPackage));

} // namespace Commands
#endif // !UE_BUILD_SHIPPING

////////////////////////////////////////////////////////////////////////////////
FString GIasOnDemandTocExt = TEXT(".uondemandtoc");

static const TCHAR* NotInitializedError = TEXT("I/O store on-demand not initialized");

////////////////////////////////////////////////////////////////////////////////
FStringBuilderBase& operator<<(FStringBuilderBase& Sb, const FOnDemandInstallCacheUsage& CacheUsage)
{
	Sb.Appendf(TEXT("MaxSize=%.2lf MiB, TotalSize=%.2lf MiB, ReferencedBlockSize=%.2lf MiB"),
		double(CacheUsage.MaxSize) / 1024.0 / 1024.0,
		double(CacheUsage.TotalSize) / 1024.0 / 1024.0,
		double(CacheUsage.ReferencedBlockSize) / 1024.0 / 1024.0);

	return Sb;
}

////////////////////////////////////////////////////////////////////////////////
FStringBuilderBase& operator<<(FStringBuilderBase& Sb, const FOnDemandStreamingCacheUsage& CacheUsage)
{
	Sb.Appendf(TEXT("MaxSize=%.2lf MiB, TotalSize=%.2lf MiB"),
		double(CacheUsage.MaxSize) / 1024.0 / 1024.0, double(CacheUsage.TotalSize) / 1024.0 / 1024.0);
	return Sb;
}

////////////////////////////////////////////////////////////////////////////////
FIoStatus FIoStoreOnDemandModule::InitializeStreamingBackend()
{
	LLM_SCOPE_BYTAG(Ias);

	if (GOnDemandIoStore.IsValid() == false)
	{
		return FIoStatus(EIoErrorCode::InvalidCode, TEXT("I/O store on-demand module has not been initialized"));
	}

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

	if (FIoStatus Status = GOnDemandIoStore->InitializeStreamingBackend(EndpointConfig); Status.IsOk() == false)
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
	UE_LOG(LogIas, Log, TEXT("Using per container TOCs=%s"), bUsePerContainerTocs ? TEXT("True") : TEXT("False"));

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
	if (FParse::Param(FCommandLine::Get(), TEXT("Iad")))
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
		GOnDemandIoStore->Mount(
			MoveTemp(MountArgs.GetValue()),
			[](FOnDemandMountResult MountResult)
			{
				UE_CLOG(!MountResult.Status.IsOk(), LogIas, Error,
					TEXT("Failed to mount TOC for '%s', reason '%s'"), *MountResult.MountId, *MountResult.Status.ToString());
			});
#if !UE_BUILD_SHIPPING
		if (InstallArgs)
		{
			GOnDemandIoStore->Install(
				MoveTemp(InstallArgs.GetValue()),
				[](FOnDemandInstallResult InstallResult)
				{
					UE_CLOG(!InstallResult.Status.IsOk(), LogIoStoreOnDemand, Error,
						TEXT("Failed to install content, reason '%s'"), *InstallResult.Status.ToString());
				});
		}
#endif
	}

	return FIoStatus::Ok;
}

void FIoStoreOnDemandModule::StartupModule()
{
#if PLATFORM_WINDOWS
	{
		WSADATA WsaData;
		int Result = WSAStartup(MAKEWORD(2, 2), &WsaData);
		if (Result == 0)
		{
			bPlatformSpecificSetup = true;
		}
		else
		{
			TCHAR SystemErrorMsg[MAX_SPRINTF] = { 0 };
			FPlatformMisc::GetSystemErrorMessage(SystemErrorMsg, sizeof(SystemErrorMsg), Result);

			UE_LOG(LogIoStoreOnDemand, Error, TEXT("WSAStartup failed due to: %s (%d)"), SystemErrorMsg, Result);
		}
	}
#endif //PLATFORM_WINDOWS

	GOnDemandIoStore = MakeShared<FOnDemandIoStore>();
	if (FIoStatus Status = GOnDemandIoStore->Initialize(); !Status.IsOk())
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to initialize I/O store on demand, reason '%s'"), *Status.ToString());
		GOnDemandIoStore.Reset();
		return;
	}

#if !UE_IAS_CUSTOM_INITIALIZATION
	if (FIoStatus Status = InitializeStreamingBackend(); !Status.IsOk())
	{
		if (Status.GetErrorCode() == EIoErrorCode::Disabled || Status.GetErrorCode() == EIoErrorCode::NotFound)
		{
			UE_LOG(LogIoStoreOnDemand, Log, TEXT("Individual asset streaming disabled, reason '%s'"), *Status.ToString());
		}
		else 
		{
			UE_LOG(LogIoStoreOnDemand, Error, TEXT("Failed to initialize individual asset streaming, reason '%s'"), *Status.ToString());
		}
		return;
	}
	else
	{
		UE_LOG(LogIoStoreOnDemand, Log, TEXT("Individual asset streaming enabled"));
	}
#endif // !UE_IAS_CUSTOM_INITIALIZATION
}

void FIoStoreOnDemandModule::ShutdownModule()
{
	GOnDemandIoStore.Reset();
#if PLATFORM_WINDOWS
	if (bPlatformSpecificSetup)
	{
		if (WSACleanup() != 0)
		{
			const uint32 SystemError = FPlatformMisc::GetLastError();

			TCHAR SystemErrorMsg[MAX_SPRINTF] = { 0 };
			FPlatformMisc::GetSystemErrorMessage(SystemErrorMsg, sizeof(SystemErrorMsg), SystemError);

			UE_LOG(LogIoStoreOnDemand, Error, TEXT("WSACleanup failed due to: %s (%u)"), SystemErrorMsg, SystemError);
		}

		bPlatformSpecificSetup = false;
	}
#endif //PLATFORM_WINDOWS
}

#if UE_IAS_CUSTOM_INITIALIZATION
FIoStatus FIoStoreOnDemandModule::InitializePostHotfix()
{
	return InitializeStreamingBackend();
}
#endif 

////////////////////////////////////////////////////////////////////////////////
IOnDemandIoStore* TryGetOnDemandIoStore()
{
	return GOnDemandIoStore.Get();
}

////////////////////////////////////////////////////////////////////////////////
IOnDemandIoStore& GetOnDemandIoStore()
{
	check(GOnDemandIoStore.IsValid());
	return *GOnDemandIoStore.Get();
}

} // namespace UE::IoStore

////////////////////////////////////////////////////////////////////////////////
IMPLEMENT_MODULE(UE::IoStore::FIoStoreOnDemandModule, IoStoreOnDemand);
