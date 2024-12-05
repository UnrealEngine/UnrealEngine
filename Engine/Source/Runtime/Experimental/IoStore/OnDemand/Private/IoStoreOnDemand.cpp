// Copyright Epic Games, Inc. All Rights Reserved.

#include "IO/IoStoreOnDemand.h"

#include "Containers/StringView.h"
#include "HAL/FileManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "IO/IasCache.h"
#include "Misc/Base64.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/EncryptionKeyManager.h"
#include "Misc/Parse.h"
#include "Misc/PathViews.h"
#include "Modules/ModuleManager.h"
#include "OnDemandIoStore.h"
#include "OnDemandHttpClient.h"
#include "OnDemandIoDispatcherBackend.h"
#include "Statistics.h"
#include "String/LexFromString.h"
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
	FIoStoreOnDemandModule* IOStoreOnDemandModule = FModuleManager::Get().GetModulePtr<FIoStoreOnDemandModule>(TEXT("IoStoreOnDemand"));
	if(!IOStoreOnDemandModule)
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Could not find IoStoreOnDemand module"));
		return;
	}

	UE_LOG(LogIoStoreOnDemand, Display, TEXT("Purging on demand install cache"));
	IOStoreOnDemandModule->Purge(FOnDemandPurgeArgs(), [](const FOnDemandPurgeResult& Result)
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

////////////////////////////////////////////////////////////////////////////////
static void PrintCacheUsage()
{
	FIoStoreOnDemandModule* IOStoreOnDemandModule = FModuleManager::Get().GetModulePtr<FIoStoreOnDemandModule>(TEXT("IoStoreOnDemand"));
	if (!IOStoreOnDemandModule)
	{
		UE_LOG(LogIoStoreOnDemand, Error, TEXT("Could not find IoStoreOnDemand module"));
		return;
	}

	TIoStatusOr<FOnDemandCacheUsage> MaybeUsage = IOStoreOnDemandModule->GetCacheUsage();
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

	IoStoreOnDemand->Mount(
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
		IoStoreOnDemand->Mount(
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

	IoStoreOnDemand->Install(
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

/** Temp cvar to allow the fallback url to be hotfixed in case of problems */
static FString GDistributedEndpointFallbackUrl;
static FAutoConsoleVariableRef CVar_DistributedEndpointFallbackUrl(
	TEXT("ias.DistributedEndpointFallbackUrl"),
	GDistributedEndpointFallbackUrl,
	TEXT("CDN url to be used if a distributed endpoint cannot be reached (overrides IoStoreOnDemand.ini)")
);

////////////////////////////////////////////////////////////////////////////////
int64 ParseSizeParam(FStringView Value)
{
	Value = Value.TrimStartAndEnd();

	int64 Size = -1;
	LexFromString(Size, Value);
	if (Size >= 0)
	{
		if (Value.EndsWith(TEXT("GB"))) return Size << 30;
		if (Value.EndsWith(TEXT("MB"))) return Size << 20;
		if (Value.EndsWith(TEXT("KB"))) return Size << 10;
	}
	return Size;
}

////////////////////////////////////////////////////////////////////////////////
static int64 ParseSizeParam(const TCHAR* CommandLine, const TCHAR* Param)
{
	FString ParamValue;
	if (!FParse::Value(CommandLine, Param, ParamValue))
	{
		return -1;
	}

	return ParseSizeParam(ParamValue);
}

////////////////////////////////////////////////////////////////////////////////
static bool ParseEncryptionKeyParam(const FString& Param, FGuid& OutKeyGuid, FAES::FAESKey& OutKey)
{
	TArray<FString> Tokens;
	Param.ParseIntoArray(Tokens, TEXT(":"), true);

	if (Tokens.Num() == 2)
	{
		TArray<uint8> KeyBytes;
		if (FGuid::Parse(Tokens[0], OutKeyGuid) && FBase64::Decode(Tokens[1], KeyBytes))
		{
			if (OutKeyGuid != FGuid() && KeyBytes.Num() == FAES::FAESKey::KeySize)
			{
				FMemory::Memcpy(OutKey.Key, KeyBytes.GetData(), FAES::FAESKey::KeySize);
				return true;
			}
		}
	}
	
	return false;
}

////////////////////////////////////////////////////////////////////////////////
static bool ApplyEncryptionKeyFromString(const FString& GuidKeyPair)
{
	FGuid KeyGuid;
	FAES::FAESKey Key;

	if (ParseEncryptionKeyParam(GuidKeyPair, KeyGuid, Key))
	{
		// TODO: PAK and I/O store should share key manager
		FEncryptionKeyManager::Get().AddKey(KeyGuid, Key);
		FCoreDelegates::GetRegisterEncryptionKeyMulticastDelegate().Broadcast(KeyGuid, Key);

		return true;
	}
	else
	{
		return false;
	}
}

////////////////////////////////////////////////////////////////////////////////
static bool TryParseConfigContent(const FString& ConfigContent, const FString& ConfigFileName, FOnDemandEndpointConfig& OutEndpoint)
{
	if (ConfigContent.IsEmpty())
	{
		return false;
	}

	FConfigFile Config;
	Config.ProcessInputFileContents(ConfigContent, ConfigFileName);

	Config.GetString(TEXT("Endpoint"), TEXT("DistributionUrl"), OutEndpoint.DistributionUrl);
	if (!OutEndpoint.DistributionUrl.IsEmpty())
	{
		Config.GetString(TEXT("Endpoint"), TEXT("FallbackUrl"), OutEndpoint.FallbackUrl);

		if (!GDistributedEndpointFallbackUrl.IsEmpty())
		{
			OutEndpoint.FallbackUrl = GDistributedEndpointFallbackUrl;
		}
	}
	
	Config.GetArray(TEXT("Endpoint"), TEXT("ServiceUrl"), OutEndpoint.ServiceUrls);
	Config.GetString(TEXT("Endpoint"), TEXT("TocPath"), OutEndpoint.TocPath);

	if (OutEndpoint.DistributionUrl.EndsWith(TEXT("/")))
	{
		OutEndpoint.DistributionUrl = OutEndpoint.DistributionUrl.Left(OutEndpoint.DistributionUrl.Len() - 1);
	}

	for (FString& ServiceUrl : OutEndpoint.ServiceUrls)
	{
		if (ServiceUrl.EndsWith(TEXT("/")))
		{
			ServiceUrl.LeftInline(ServiceUrl.Len() - 1);
		}
	}

	if (OutEndpoint.TocPath.StartsWith(TEXT("/")))
	{
		OutEndpoint.TocPath.RightChopInline(1);
	}

	FString ContentKey;
	if (Config.GetString(TEXT("Endpoint"), TEXT("ContentKey"), ContentKey))
	{
		ApplyEncryptionKeyFromString(ContentKey);
	}

	return OutEndpoint.IsValid();
}

////////////////////////////////////////////////////////////////////////////////
static bool TryParseConfigFileFromPlatformPackage(FOnDemandEndpointConfig& OutConfig)
{
	const FString ConfigFileName = TEXT("IoStoreOnDemand.ini");
	const FString ConfigPath = FPaths::Combine(TEXT("Cloud"), ConfigFileName);
	
	if (FPlatformMisc::FileExistsInPlatformPackage(ConfigPath))
	{
		const FString ConfigContent = FPlatformMisc::LoadTextFileFromPlatformPackage(ConfigPath);
		return TryParseConfigContent(ConfigContent, ConfigFileName, OutConfig);
	}
	else
	{
		return false;
	}
}

////////////////////////////////////////////////////////////////////////////////
bool TryParseEndpointConfig(const TCHAR* CommandLine, FOnDemandEndpointConfig& OutConfig)
{
	OutConfig = FOnDemandEndpointConfig();
#if !UE_BUILD_SHIPPING
	FString UrlParam;
	if (FParse::Value(CommandLine, TEXT("Ias.TocUrl="), UrlParam))
	{
		FStringView UrlView(UrlParam);
		if (UrlView.StartsWith(TEXTVIEW("http://")) && UrlView.EndsWith(TEXTVIEW(".iochunktoc")))
		{
			int32 Delim = INDEX_NONE;
			if (UrlView.RightChop(7).FindChar(TEXT('/'), Delim))
			{
				OutConfig.ServiceUrls.Add(FString(UrlView.Left(7 +  Delim)));
				OutConfig.TocPath = UrlView.RightChop(OutConfig.ServiceUrls[0].Len() + 1);
			}
		}
	}
	else
#endif
	{
		if (TryParseConfigFileFromPlatformPackage(OutConfig))
		{
			TStringBuilder<256> TocFilePath;
			FPathViews::Append(TocFilePath, TEXT("Cloud"), FPaths::GetBaseFilename(OutConfig.TocPath));
			TocFilePath.Append(TEXT(".iochunktoc"));

			if (FPlatformMisc::FileExistsInPlatformPackage(*TocFilePath))
			{
				OutConfig.TocFilePath = TocFilePath;
			}
		}
	}

	return OutConfig.IsValid();
}

////////////////////////////////////////////////////////////////////////////////
static FIasCacheConfig GetIasCacheConfig(const TCHAR* CommandLine)
{
	FIasCacheConfig Ret;

	// Fetch values from .ini files
	auto GetConfigIntImpl = [CommandLine] (const TCHAR* ConfigKey, const TCHAR* ParamName, auto& Out)
	{
		int64 Value = -1;
		if (FString Temp; GConfig->GetString(TEXT("Ias"), ConfigKey, Temp, GEngineIni))
		{
			Value = ParseSizeParam(Temp);
		}
#if !UE_BUILD_SHIPPING
		if (int64 Override = ParseSizeParam(CommandLine, ParamName); Override >= 0)
		{
			Value = Override;
		}
#endif

		if (Value >= 0)
		{
			Out = decltype(Out)(Value);
		}

		return true;
	};

#define GetConfigInt(Name, Dest) \
	do { GetConfigIntImpl(TEXT("FileCache.") Name, TEXT("Ias.FileCache.") Name TEXT("="), Dest); } while (false)
	GetConfigInt(TEXT("WritePeriodSeconds"),	Ret.WriteRate.Seconds);
	GetConfigInt(TEXT("WriteOpsPerPeriod"),		Ret.WriteRate.Ops);
	GetConfigInt(TEXT("WriteBytesPerPeriod"),	Ret.WriteRate.Allowance);
	GetConfigInt(TEXT("DiskQuota"),				Ret.DiskQuota);
	GetConfigInt(TEXT("MemoryQuota"),			Ret.MemoryQuota);
	GetConfigInt(TEXT("JournalQuota"),			Ret.JournalQuota);
	GetConfigInt(TEXT("JournalMagic"),			Ret.JournalMagic);
	GetConfigInt(TEXT("DemandThreshold"),		Ret.Demand.Threshold);
	GetConfigInt(TEXT("DemandBoost"),			Ret.Demand.Boost);
	GetConfigInt(TEXT("DemandSuperBoost"),		Ret.Demand.SuperBoost);
#undef GetConfigInt

#if !UE_BUILD_SHIPPING
	if (FParse::Param(CommandLine, TEXT("Ias.DropCache")))
	{
		Ret.DropCache = true;
	}
	if (FParse::Param(CommandLine, TEXT("Ias.NoCache")))
	{
		Ret.DiskQuota = 0;
	}
#endif

	return Ret;
}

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
void FIoStoreOnDemandModule::SetBulkOptionalEnabled(bool bInEnabled)
{
	if (HttpIoDispatcherBackend.IsValid())
	{
		HttpIoDispatcherBackend->SetBulkOptionalEnabled(bInEnabled);
	}
	else
	{
		UE_LOG(LogIas, Log, TEXT("Deferring call to FIoStoreOnDemandModule::SetBulkOptionalEnabled(%s)"), bInEnabled ? TEXT("true") : TEXT("false"));
		DeferredBulkOptionalEnabled = bInEnabled;
	}
}

void FIoStoreOnDemandModule::SetEnabled(bool bInEnabled)
{
	if (HttpIoDispatcherBackend.IsValid())
	{
		HttpIoDispatcherBackend->SetEnabled(bInEnabled);
	}
	else
	{
		UE_LOG(LogIas, Log, TEXT("Deferring call to FIoStoreOnDemandModule::SetEnabled(%s)"), bInEnabled ? TEXT("true") : TEXT("false"));
		DeferredEnabled = bInEnabled;
	}
}

void FIoStoreOnDemandModule::AbandonCache()
{
	if (HttpIoDispatcherBackend.IsValid())
	{
		HttpIoDispatcherBackend->AbandonCache();
	}
	else
	{
		UE_LOG(LogIas, Log, TEXT("Deferring call to FIoStoreOnDemandModule::AbandonCache"));
		DeferredAbandonCache = true;
	}
}

bool FIoStoreOnDemandModule::IsEnabled() const
{
	return HttpIoDispatcherBackend.IsValid()? HttpIoDispatcherBackend->IsEnabled():DeferredAbandonCache.IsSet();
}

void FIoStoreOnDemandModule::ReportAnalytics(TArray<FAnalyticsEventAttribute>& OutAnalyticsArray) const
{
	if (HttpIoDispatcherBackend.IsValid())
	{
		HttpIoDispatcherBackend->ReportAnalytics(OutAnalyticsArray);
	}
}

TUniquePtr<IAnalyticsRecording> FIoStoreOnDemandModule::StartAnalyticsRecording() const
{
	if (HttpIoDispatcherBackend.IsValid())
	{
		return HttpIoDispatcherBackend->StartAnalyticsRecording();
	}
	else
	{
		return TUniquePtr<IAnalyticsRecording>();
	}
}

void FIoStoreOnDemandModule::Mount(FOnDemandMountArgs&& Args, FOnDemandMountCompleted&& OnCompleted)
{
	if (IoStore.IsValid() == false)
	{
		IoStore = MakeShared<FOnDemandIoStore>();
		if (FIoStatus Status = IoStore->Initialize(); !Status.IsOk())
		{
			UE_LOG(LogIas, Error, TEXT("Failed to initialize I/O store on-demand, reason '%s'"), *Status.ToString());
			IoStore.Reset();
			return OnCompleted(FOnDemandMountResult{ Args.MountId, Status });
		}
	}

	IoStore->Mount(MoveTemp(Args), MoveTemp(OnCompleted));
}

void FIoStoreOnDemandModule::Install(
	FOnDemandInstallArgs&& Args,
	FOnDemandInstallCompleted&& OnCompleted,
	FOnDemandInstallProgressed&& OnProgress /*= nullptr*/,
	const FOnDemandCancellationToken* CancellationToken)
{
	if (IoStore.IsValid() == false)
	{
		IoStore = MakeShared<FOnDemandIoStore>();
		if (FIoStatus Status = IoStore->Initialize(); !Status.IsOk())
		{
			UE_LOG(LogIas, Error, TEXT("Failed to initialize I/O store on-demand, reason '%s'"), *Status.ToString());
			IoStore.Reset();
			return OnCompleted(FOnDemandInstallResult{ .Status = Status });
		}
	}

	IoStore->Install(MoveTemp(Args), MoveTemp(OnCompleted), MoveTemp(OnProgress), CancellationToken);
}

void FIoStoreOnDemandModule::Purge(FOnDemandPurgeArgs&& Args, FOnDemandPurgeCompleted&& OnCompleted)
{
	if (IoStore.IsValid() == false)
	{
		IoStore = MakeShared<FOnDemandIoStore>();
		if (FIoStatus Status = IoStore->Initialize(); !Status.IsOk())
		{
			UE_LOG(LogIas, Error, TEXT("Failed to initialize I/O store on-demand, reason '%s'"), *Status.ToString());
			IoStore.Reset();
			return OnCompleted(FOnDemandPurgeResult{ .Status = Status });
		}
	}

	IoStore->Purge(MoveTemp(Args), MoveTemp(OnCompleted));
}

FIoStatus FIoStoreOnDemandModule::Unmount(FStringView MountId)
{
	if (IoStore.IsValid())
	{
		return IoStore->Unmount(MountId);
	}
	return FIoStatus(EIoErrorCode::InvalidCode, NotInitializedError);
}

TIoStatusOr<uint64> FIoStoreOnDemandModule::GetInstallSize(const FOnDemandGetInstallSizeArgs& Args) const
{
	if (IoStore)
	{
		return IoStore->GetInstallSize(Args);
	}

	return FIoStatus(EIoErrorCode::InvalidCode, NotInitializedError);
}

FIoStatus FIoStoreOnDemandModule::GetInstallSizesByMountId(const FOnDemandGetInstallSizeArgs& Args, TMap<FString, uint64>& OutSizesByMountId) const
{
	if (IoStore)
	{
		return IoStore->GetInstallSizesByMountId(Args, OutSizesByMountId);
	}

	return FIoStatus(EIoErrorCode::InvalidCode, NotInitializedError);
}

TIoStatusOr<FOnDemandCacheUsage> FIoStoreOnDemandModule::GetCacheUsage() const
{
	if (IoStore.IsValid() == false)
	{
		return FIoStatus(EIoErrorCode::InvalidCode, NotInitializedError);
	}

	FOnDemandCacheUsage CacheUsage = IoStore->GetCacheUsage();
	if (HttpIoDispatcherBackend.IsValid())
	{
		CacheUsage.StreamingCache = HttpIoDispatcherBackend->GetCacheUsage();
	}

	return CacheUsage;
}

void FIoStoreOnDemandModule::InitializeInternal()
{
	LLM_SCOPE_BYTAG(Ias);

#if WITH_EDITOR
	bool bEnabledInEditor = false;
	GConfig->GetBool(TEXT("Ias"), TEXT("EnableInEditor"), bEnabledInEditor, GEngineIni);

	if (!bEnabledInEditor)
	{
		return;
	}
#endif //WITH_EDITOR

	const TCHAR* CommandLine = FCommandLine::Get();
	
#if !UE_BUILD_SHIPPING
	if (FParse::Param(CommandLine, TEXT("NoIas")))
	{
		return;
	}
#endif

	if (IoStore.IsValid() == false)
	{
		IoStore = MakeShared<FOnDemandIoStore>();
		if (FIoStatus Status = IoStore->Initialize(); !Status.IsOk())
		{
			UE_LOG(LogIas, Warning, TEXT("Failed to initialize I/O store on demand, reason '%s'"), *Status.ToString());
			return;
		}
	}

	// Make sure we haven't called initialize before
	check(!HttpIoDispatcherBackend.IsValid());

	FOnDemandEndpointConfig EndpointConfig;
	if (TryParseEndpointConfig(CommandLine, EndpointConfig) == false)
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
		return;
	}

	{
		FString EncryptionKey;
		if (FParse::Value(CommandLine, TEXT("Ias.EncryptionKey="), EncryptionKey))
		{
			ApplyEncryptionKeyFromString(EncryptionKey);
		}
	}

	TUniquePtr<IIasCache> Cache;
	FIasCacheConfig CacheConfig = GetIasCacheConfig(CommandLine);

	CacheConfig.DropCache = DeferredAbandonCache.Get(CacheConfig.DropCache);
	if (CacheConfig.DiskQuota > 0)
	{
		if (FPaths::HasProjectPersistentDownloadDir())
		{
			FString CacheDir = FPaths::ProjectPersistentDownloadDir();
			Cache = MakeIasCache(*CacheDir, CacheConfig);

			UE_CLOG(!Cache.IsValid(), LogIas, Warning, TEXT("File cache disabled - streaming only (init-fail)"));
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

	bool bFirstAttempt = false;
	if (FIoStatus Status = LoadDefaultHttpCertificates(bFirstAttempt); !Status.IsOk())
	{
		if (EndpointConfig.RequiresTls())
		{
			UE_LOG(LogIas, Error, TEXT("Endpoint configuration requires TLS but certificates was not loaded, reason '%s'"),
				*Status.ToString());
			return;
		}
	}
	HttpIoDispatcherBackend = MakeOnDemandIoDispatcherBackend(EndpointConfig, *IoStore, MoveTemp(Cache));

	int32 BackendPriority = -10;
#if !UE_BUILD_SHIPPING
	if (FParse::Param(CommandLine, TEXT("Ias")))
	{
		// Bump the priority to be higher then the file system backend
		BackendPriority = 10;
	}
#endif

	// Setup any states changes issued before initialization
	if (DeferredEnabled.IsSet())
	{
		HttpIoDispatcherBackend->SetEnabled(*DeferredEnabled);
	}
	if (DeferredBulkOptionalEnabled.IsSet())
	{
		HttpIoDispatcherBackend->SetBulkOptionalEnabled(*DeferredBulkOptionalEnabled);
	}
	
	FIoDispatcher::Get().Mount(HttpIoDispatcherBackend.ToSharedRef(), BackendPriority);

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
		if (HostGroup.IsOk())
		{
			MountArgs.Emplace(FOnDemandMountArgs
			{
				.MountId = EndpointConfig.ServiceUrls[0] / EndpointConfig.TocPath,
				.TocRelativeUrl = EndpointConfig.TocPath,
				.HostGroup = HostGroup.ConsumeValueOrDie(),
				.Options = EOnDemandMountOptions::StreamOnDemand
			});
		}
		else
		{
			UE_LOG(LogIas, Error, TEXT("Failed to create host group, reason: '%s'"), *HostGroup.Status().ToString());
		}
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
		IoStore->Mount(
			MoveTemp(MountArgs.GetValue()),
			[](FOnDemandMountResult MountResult)
			{
				UE_CLOG(!MountResult.Status.IsOk(), LogIas, Error,
					TEXT("Failed to mount TOC for '%s', reason '%s'"), *MountResult.MountId, *MountResult.Status.ToString());
			});
#if !UE_BUILD_SHIPPING
		if (InstallArgs)
		{
			IoStore->Install(
				MoveTemp(InstallArgs.GetValue()),
				[](FOnDemandInstallResult InstallResult)
				{
					UE_CLOG(!InstallResult.Status.IsOk(), LogIoStoreOnDemand, Error,
						TEXT("Failed to install content, reason '%s'"), *InstallResult.Status.ToString());
				});
		}
#endif
	}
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

			UE_LOG(LogIas, Error, TEXT("WSAStartup failed due to: %s (%d)"), SystemErrorMsg, Result);
		}
	}
#endif //PLATFORM_WINDOWS

#if !UE_IAS_CUSTOM_INITIALIZATION
	InitializeInternal();
#endif // !UE_IAS_CUSTOM_INITIALIZATION
}

void FIoStoreOnDemandModule::ShutdownModule()
{
#if PLATFORM_WINDOWS
	if (bPlatformSpecificSetup)
	{
		if (WSACleanup() != 0)
		{
			const uint32 SystemError = FPlatformMisc::GetLastError();

			TCHAR SystemErrorMsg[MAX_SPRINTF] = { 0 };
			FPlatformMisc::GetSystemErrorMessage(SystemErrorMsg, sizeof(SystemErrorMsg), SystemError);

			UE_LOG(LogIas, Error, TEXT("WSACleanup failed due to: %s (%u)"), SystemErrorMsg, SystemError);
		}

		bPlatformSpecificSetup = false;
	}
#endif //PLATFORM_WINDOWS
}

#if UE_IAS_CUSTOM_INITIALIZATION

EOnDemandInitResult FIoStoreOnDemandModule::Initialize()
{
	InitializeInternal();

	return HttpIoDispatcherBackend.IsValid() ? EOnDemandInitResult::Success : EOnDemandInitResult::Disabled;
};

#endif // UE_IAS_CUSTOM_INITIALIZATION

} // namespace UE::IoStore

////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_MODULE(UE::IoStore::FIoStoreOnDemandModule, IoStoreOnDemand);
