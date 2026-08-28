// Copyright Epic Games, Inc. All Rights Reserved.

#include "HAL/IPlatformFileManagedStorageWrapper.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "Algo/Accumulate.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Logging/StructuredLog.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CoreMisc.h"
#include "Misc/DelayedAutoRegister.h"
#include "Modules/ModuleManager.h"
#include "String/ParseTokens.h"
#include "String/RemoveFrom.h"
#include "String/Split.h"


DEFINE_LOG_CATEGORY(LogPlatformFileManagedStorage);

CSV_DEFINE_CATEGORY(ManagedStorage, true);

// Conditions under which Core.Build.cs adds ManagedStorageDebug to DynamicallyLoadedModuleNames.
#if WITH_ENGINE && !UE_BUILD_SHIPPING && !IS_PROGRAM
// Load the module that provides the persistent storage debug hud. It registers with the engine's debug draw
// service, which needs the show flag system, so this can't happen any earlier than the end of engine init.
static FDelayedAutoRegisterHelper GLoadManagedStorageDebugModule(EDelayedRegisterRunPhase::EndOfEngineInit, []()
{
	if (!FModuleManager::Get().LoadModule(TEXT("ManagedStorageDebug")))
	{
		UE_LOGF(LogPlatformFileManagedStorage, Warning,
			"Failed to load ManagedStorageDebug; the persistent storage debug hud will be unavailable.");
	}
});
#endif // WITH_ENGINE && !UE_BUILD_SHIPPING && !IS_PROGRAM

#if !UE_BUILD_SHIPPING
static FAutoConsoleCommand PersistentStorageCategoryStatsCommand
(
	TEXT("PersistentStorageCategoryStats"),
	TEXT("Get the stat of each persistent storage stats\n"),
	FConsoleCommandDelegate::CreateStatic([]()
{
	for (auto& CategoryStat : FPersistentStorageManager::Get().GenerateCategoryStats())
	{
		UE_LOGF(LogPlatformFileManagedStorage, Display, "%ls", *CategoryStat.Value.Print());
	}
})
);

static FAutoConsoleCommandWithOutputDevice DumpPersistentStorage(
	TEXT("DumpPersistentStorage"),
	TEXT("Dumps PersistentStorage"),
	FConsoleCommandWithOutputDeviceDelegate::CreateStatic([](FOutputDevice& Output)
		{
			if (!FPaths::HasProjectPersistentDownloadDir())
			{
				Output.Log(TEXT("No persistent download dir configured."));
				return;
			}

			IFileManager::Get().IterateDirectoryStatRecursively(*FPaths::ProjectPersistentDownloadDir(),
				[&Output](const TCHAR* FileOrDir, const FFileStatData& StatData)
				{
					if (StatData.bIsValid && !StatData.bIsDirectory)
					{
						Output.Logf(TEXT("%" INT64_FMT "\t %s"), StatData.FileSize, FileOrDir);
					}
					return true;
				}
			);
		}
	)
);

static FAutoConsoleCommandWithWorldArgsAndOutputDevice VerifyPersistentStorageCategory(
	TEXT("VerifyPersistentStorageCategory"),
	TEXT("VerifyPersistentStorageCategory <Category>"),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([](const TArray<FString>& Args, UWorld*, FOutputDevice& Output)
		{
			if (Args.Num() < 1)
			{
				Output.Log(ELogVerbosity::Error, TEXT("A category must be specified"));
				return;
			}

			TOptional<FPersistentStorageCategory::CategoryStat> MaybeStat = FPersistentStorageManager::Get().GetCategoryStat(Args[0]);
			if (!MaybeStat)
			{
				Output.Logf(ELogVerbosity::Error, TEXT("Category %s not found"), *Args[0]);
				return;
			}

			Output.Logf(TEXT("%s"), *MaybeStat->Print());

			Output.Log(TEXT("Note: results may not be accurate if category is modified during verification."));

			bool bVerified = true;
			int64 TotalTrackedFileSize = Algo::TransformAccumulate(MaybeStat->FileSizes, &TPair<FString, int64>::Value, int64(0));
			if (TotalTrackedFileSize != MaybeStat->UsedSize)
			{
				Output.Logf(ELogVerbosity::Error, TEXT("TotalTrackedFileSize %" INT64_FMT " does not match UsedSize %" INT64_FMT), TotalTrackedFileSize, MaybeStat->UsedSize);
				bVerified = false;
			}

			int64 TotalSizeOnDisk = 0;
			for (const FString& RootDir : FPersistentStorageManager::Get().GetRootDirectories())
			{
				IFileManager::Get().IterateDirectoryStatRecursively(*RootDir,
					[&MaybeStat, &TotalSizeOnDisk](const TCHAR* FileOrDir, const FFileStatData& StatData)
					{
						if (StatData.bIsValid && !StatData.bIsDirectory)
						{
							for (const FString& Dir : MaybeStat->Directories)
							{
								if (ManagedStorageInternal::IsUnderDirectory(FileOrDir, Dir))
								{
									TotalSizeOnDisk += StatData.FileSize;
									break;
								}
							}
						}
						return true;
					});
			}

			if (TotalSizeOnDisk != MaybeStat->UsedSize)
			{
				Output.Logf(ELogVerbosity::Error, TEXT("TotalSizeOnDisk %" INT64_FMT " does not match UsedSize %" INT64_FMT), TotalSizeOnDisk, MaybeStat->UsedSize);
				bVerified = false;
			}

			if (bVerified)
			{
				Output.Log(TEXT("Category Verified!"));
			}
		}
	)
);

static FAutoConsoleCommand CreateDummyFileInPersistentStorageCommand(
	TEXT("CreateDummyFileInPersistentStorage"),
	TEXT("Create a dummy file with specified size in specified persistent storage folder"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
{
	if (Args.Num() < 2)
	{
		UE_LOGF(LogPlatformFileManagedStorage, Error, "Not enough parameters to run console command CreateDummyFileInPersistentStorage");
		return;
	}

	// Args[0]: FilePath
	// Args[1]: Size
	const FString& DummyFilePath = Args[0];
	if (!FPaths::IsUnderDirectory(DummyFilePath, FPaths::ProjectPersistentDownloadDir()))
	{
		UE_LOGF(LogPlatformFileManagedStorage, Error, "Failed to write dummy file %ls.  File path is not under %ls",
			*DummyFilePath, *FPaths::ProjectPersistentDownloadDir());
		return;
	}

	int32 FileSize;;
	LexFromString(FileSize, *Args[1]);
	int32 BufferSize = 16 * 1024;
	TArray<uint8> DummyBuffer;
	DummyBuffer.SetNum(BufferSize);

	TUniquePtr<FArchive> Ar = TUniquePtr<FArchive>(IFileManager::Get().CreateFileWriter(*DummyFilePath, 0));
	if (!Ar)
	{
		UE_LOGF(LogPlatformFileManagedStorage, Error, "Failed to write dummy file %ls.", *DummyFilePath);
		return;
	}

	int32 RemainingBytesToWrite = FileSize;
	while (RemainingBytesToWrite > 0)
	{
		int32 SizeToWrite = FMath::Min(RemainingBytesToWrite, BufferSize);
		Ar->Serialize(const_cast<uint8*>(DummyBuffer.GetData()), SizeToWrite);
		RemainingBytesToWrite -= SizeToWrite;
	}

	if(!Ar->Close())
	{
		UE_LOGF(LogPlatformFileManagedStorage, Error, "There was an error writing to file %ls.", *DummyFilePath);
	}
}),
ECVF_Default);
#endif // !UE_BUILD_SHIPPING

namespace ManagedStorageInternal
{
	bool IsUnderDirectory(const FString& Path, const FString& Directory)
	{
		// ConvertRelativePathToFull() should have been called on any path being passed to this function, but on many platforms BaseDir is TEXT("")
		// 	   which makes all paths stay relative to it anyway so its possible we may have relative paths at this point.
		//check(!FPaths::IsRelative(Path));
		//check(!FPaths::IsRelative(Directory));

		int32 DirectoryLen = Directory.Len();
		if (Directory.EndsWith(TEXT("/")))
		{
			DirectoryLen -= 1;
		}

		int Compare = FCString::Strnicmp(*Path, *Directory, DirectoryLen);

		return Compare == 0 && (Path.Len() == Directory.Len() || Path[DirectoryLen] == TEXT('/'));
	}

	// TODO: Ideally, this would just forward the path through if it was already well formed, but FPaths::IsRelative 
	// isn't sufficient to skip calling ConvertToAbsolutePathForExternalAppForWrite because some platforms do other transformations.
	// Also there is no forwarding version of ConvertToAbsolutePathForExternalAppForWrite. We either need to implement
	// IsAbsolutePathForExternalAppForWrite() or make an overload of ConvertToAbsolutePathForExternalAppForWrite() that forwards.
	// FString MakeAbsPath(FString&& Path)

	FString MakeAbsPath(const TCHAR* Path)
	{
		FString AbsPath = IPlatformFile::GetPlatformPhysical().ConvertToAbsolutePathForExternalAppForWrite(Path);

		// ConvertRelativePathToFull will do additional normalization that platform conversion may not
		return FPaths::ConvertRelativePathToFull(MoveTemp(AbsPath));
	}
}

void FManagedStorageScopeFileLock::Unlock()
{
	if (pFileCS)
	{
		pFileCS->Unlock();
		FPersistentStorageManager::Get().Categories.GetCategories()[ManagedFile.Category].GetLockRegistry().ReleaseLock(ManagedFile.FullFilename);
		pFileCS = nullptr;
	}
}

void FManagedStorageScopeFileLock::Lock()
{
	if (ManagedFile)
	{
		pFileCS = FPersistentStorageManager::Get().Categories.GetCategories()[ManagedFile.Category].GetLockRegistry().GetLock(ManagedFile.FullFilename);
		pFileCS->Lock();
	}
}

FPersistentStorageCategory::FPersistentStorageCategory(FString InCategoryName, TArray<FString> InDirectories, const int64 InQuota, const int64 InOptionalQuota)
	: CategoryName(MoveTemp(InCategoryName))
	, Directories(MoveTemp(InDirectories))
	, StorageQuota(InQuota)
	, OptionalStorageQuota(InOptionalQuota)
#if CSV_PROFILER_STATS
	, CsvStatUsedQuota(*FString::Printf(TEXT("UsedMB_%s"), *CategoryName))
#endif
{
	ensureAlways(OptionalStorageQuota < StorageQuota || StorageQuota <= 0); // optional storage quota should be a subset of the total storage quota
}

#if CSV_PROFILER_STATS
auto BytesToCsvMiB = [](int64 NumBytes) -> double
	{
		// Negative values are the "unlimited" quota sentinel and pass through unscaled
		return NumBytes < 0 ? double(NumBytes) : double(NumBytes) / (1024.0 * 1024.0);
	};
#endif

void FPersistentStorageCategory::UpdateCSVValues() const
{
#if CSV_PROFILER_STATS
	FCsvProfiler::RecordCustomStat(
		CsvStatUsedQuota, CSV_CATEGORY_INDEX(ManagedStorage),
		BytesToCsvMiB(GetUsedSize()), ECsvCustomStatOp::Set);
#endif
}

void FPersistentStorageCategory::UpdateCSVMetadata() const
{
#if CSV_PROFILER_STATS
	const int64 Quota = GetCategoryQuota();
	const int64 OptionalQuota = GetCategoryOptionalQuota();

	int64 CategoryBudget = -1;
	if (Quota > -1)
	{
		CategoryBudget = Quota;
	}
	else if (OptionalQuota > 0)
	{
		CategoryBudget = OptionalQuota;
	}

	if (CategoryBudget > -1)
	{
		CSV_METADATA(*FString::Printf(TEXT("ManagedStorage_BudgetMB_%s"), *CategoryName), *FString::Printf(TEXT("%.2f"), BytesToCsvMiB(CategoryBudget)));
	}
#endif
}

namespace UE::PersistentStorageManager::CVars
{
	static TAutoConsoleVariable<FString> CVar_CategoryQuotaMB(
		TEXT("ManagedStorage.CategoryQuotaMB"),
		FString(),
		TEXT("Format: 'Category1=128;Category2=64;...'"),
		ECVF_SaveForNextBoot
	);

	static TAutoConsoleVariable<FString> CVar_CategoryOptionalQuotaMB(
		TEXT("ManagedStorage.CategoryOptionalQuotaMB"),
		FString(),
		TEXT("Format: 'Category1=128;Category2=64;...'"),
		ECVF_SaveForNextBoot
	);

	static TMap<FString, int64> GetQuotasFromCVar(const TAutoConsoleVariable<FString>& CVar)
	{
		TMap<FString, int64> ReturnValue;
		const FString Str = CVar.GetValueOnAnyThread();
		UE::String::ParseTokens(Str, TEXT(';'),
			[&ReturnValue](FStringView Token)
			{
				FStringView Key;
				FStringView Val;
				if (!UE::String::SplitFirstChar(Token, TEXT('='), Key, Val))
				{
					UE_LOGFMT(LogPlatformFileManagedStorage, Error, "CVar contains bad token: {Token}, skipping", Token);
					return;
				}

				int64 QuotaMB = 0;
				if (!LexTryParseString(QuotaMB, *TStringBuilder<16>(InPlace, Val))) // Needs a CStr, bleh
				{
					UE_LOGFMT(LogPlatformFileManagedStorage, Error, "CVar contains non-numeric QuotaMB value: {Val}, skipping", Val);
					return;
				}

				ReturnValue.Add(FString(Key), QuotaMB);
			},
			UE::String::EParseTokensOptions::SkipEmpty | UE::String::EParseTokensOptions::Trim
		);

		return ReturnValue;
	}
}

bool FPersistentStorageManager::bReady = false;

uint32 FPersistentStorageManager::Init_WaitCount = 0;
UE::FConditionVariable FPersistentStorageManager::Init_ConditionVariable;
UE::FMutex FPersistentStorageManager::Init_Mutex;

FPersistentStorageManager& FPersistentStorageManager::Get()
{
	check(IsReady());
	static FPersistentStorageManager Singleton;
	return Singleton;
}

FPersistentStorageManager::FPersistentStorageManager()
	: bInitialized(false)
	, Categories(InitCategories())
{
	RootDirectories.Init(Categories.GetCategories());

#if CSV_PROFILER_STATS
	FCsvProfiler::Get()->OnCSVProfileEndFrame().AddRaw(this, &FPersistentStorageManager::UpdateCSVValues);
	FCsvProfiler::Get()->OnCSVProfileEndRequested().AddRaw(this, &FPersistentStorageManager::UpdateCSVMetadata);
#endif
}

FPersistentStorageManager::~FPersistentStorageManager()
{
#if CSV_PROFILER_STATS
	FCsvProfiler::Get()->OnCSVProfileEndFrame().RemoveAll(this);
	FCsvProfiler::Get()->OnCSVProfileEndRequested().RemoveAll(this);
#endif
}

void FPersistentStorageManager::CheckPhysicalSpace() const
{
	FString PersistentDownloadDir = ManagedStorageInternal::MakeAbsPath(FPaths::ProjectPersistentDownloadDir());

	uint64 CategoryTotal = 0;
	for (const FPersistentStorageCategory& Category : Categories.GetCategories())
	{
		// Optional Quota can't be less then 0 so this always produces a valid result
		CategoryTotal += FMath::Max(Category.GetCategoryQuota(), Category.GetCategoryOptionalQuota());
	}

	uint64 TotalDiskSpace = 0;
	{
		uint64 TotalDiskFreeSpace = 0; // unused
		// Dir may not exist yet. It must exist to call GetDiskTotalAndFreeSpace
		IPlatformFile::GetPlatformPhysical().CreateDirectoryTree(*PersistentDownloadDir);
		ensure(FPlatformMisc::GetDiskTotalAndFreeSpace(PersistentDownloadDir, TotalDiskSpace, TotalDiskFreeSpace));
	}

	if (CategoryTotal > TotalDiskSpace)
	{
		UE_LOGF(LogPlatformFileManagedStorage, Error, "Peristent storage Quotas (%" UINT64_FMT ") exceed available physical storage (%" UINT64_FMT ") for %ls", CategoryTotal, TotalDiskSpace, *PersistentDownloadDir);

		ensureMsgf(false, TEXT("Peristent storage Quotas (%" UINT64_FMT ") exceed available physical storage (%" UINT64_FMT ") for %s"), CategoryTotal, TotalDiskSpace, *PersistentDownloadDir);
	}
}

void FPersistentStorageManager::UpdateCSVValues() const
{
#if CSV_PROFILER_STATS
	if (!FCsvProfiler::IsCapturing())
	{
		return;
	}

	for (const FPersistentStorageCategory& Category : Categories.GetCategories())
	{
		Category.UpdateCSVValues();
	}
#endif
}

void FPersistentStorageManager::UpdateCSVMetadata() const
{
#if CSV_PROFILER_STATS
	for (const FPersistentStorageCategory& Category : Categories.GetCategories())
	{
		Category.UpdateCSVMetadata();
	}
#endif
}

FPersistentStorageManager::FCategoryInfo FPersistentStorageManager::InitCategories()
{
	check(GConfig);

	TArray<FPersistentStorageCategory> Categories;
	int32 DefaultCategory = -1;

	TMap<FString, FString> CustomDirectoryReplace;
	CustomDirectoryReplace.Add(TEXT("[persistent]"), ManagedStorageInternal::MakeAbsPath(FPaths::ProjectPersistentDownloadDir()));
	CustomDirectoryReplace.Add(TEXT("[saved]"), ManagedStorageInternal::MakeAbsPath(FPaths::ProjectSavedDir()));

	for (TPair<FString, FString>& Pair : CustomDirectoryReplace)
	{
		if (!Pair.Value.EndsWith(TEXT("/")))
		{
			Pair.Value += TEXT("/");
		}
	}

	struct FParsedCategory
	{
		FStringView Name;
		TArray<FStringView> Directories;
		int64 QuotaMB = -1; // default to infinite quota
		int64 OptionalQuotaMB = 0; // default to no optional quota
		bool bParseOk = true;
	};

	// Takes on the pattern
	// (Name="CategoryName",QuotaMB=100,Directories=("Dir1","Dir2","Dir3"))
	TArray<FString> CategoryConfigs;
	GConfig->GetArray(TEXT("PersistentStorageManager"), TEXT("Categories"), CategoryConfigs, GEngineIni);

	TMap<FString, int64> CVarQuotas = UE::PersistentStorageManager::CVars::GetQuotasFromCVar(
		UE::PersistentStorageManager::CVars::CVar_CategoryQuotaMB);
	TMap<FString, int64> CVarOptionalQuotas = UE::PersistentStorageManager::CVars::GetQuotasFromCVar(
		UE::PersistentStorageManager::CVars::CVar_CategoryOptionalQuotaMB);

	Categories.Empty(CategoryConfigs.Num());
	for (const FString& Category : CategoryConfigs)
	{
		FStringView TrimmedCategory(Category);
		TrimmedCategory.TrimStartAndEndInline();
		TrimmedCategory = UE::String::RemoveFromStart(TrimmedCategory, TEXT("("));
		TrimmedCategory = UE::String::RemoveFromEnd(TrimmedCategory, TEXT(")"));

		FParsedCategory ParseCategory;

		const UE::String::EParseTokensOptions ParseTokensOptions = UE::String::EParseTokensOptions::SkipEmpty | UE::String::EParseTokensOptions::Trim;
		UE::String::ParseTokens(TrimmedCategory, TEXT(','), [&ParseCategory](FStringView Token)
		{
			FStringView Key;
			FStringView Value;
			if (!UE::String::SplitFirstChar(Token, TEXT('='), Key, Value))
			{
				return;
			}
			Key.TrimStartAndEndInline();
			Value.TrimStartAndEndInline();

			if (Key == TEXT("Name"))
			{
				Value = UE::String::RemoveFromStart(Value, TEXT("\""));
				Value = UE::String::RemoveFromEnd(Value, TEXT("\""));

				if (Value.Len() == 0)
				{
					UE_LOGF(LogPlatformFileManagedStorage, Error, "Found unnamed category in [PersistentStorageManager]:Categories");
					ParseCategory.bParseOk = false;
				}
				else
				{
					ParseCategory.Name = Value;
				}
			}
			else if (Key == TEXT("QuotaMB"))
			{
				TStringBuilder<64> Builder;
				if (!LexTryParseString(ParseCategory.QuotaMB, *(Builder << Value)))
				{
					UE_LOGF(LogPlatformFileManagedStorage, Error, "Found unparsable quota in [PersistentStorageManager]:Categories");
					ParseCategory.bParseOk = false;
				}
			}
			else if (Key == TEXT("OptionalQuotaMB"))
			{
				TStringBuilder<64> Builder;
				if (!LexTryParseString(ParseCategory.OptionalQuotaMB, *(Builder << Value)))
				{
					UE_LOGF(LogPlatformFileManagedStorage, Error, "Found unparsable optional quota in [PersistentStorageManager]:Categories");
					ParseCategory.bParseOk = false;
				}
			}
			else if (Key == TEXT("Directories"))
			{
				if (Value.StartsWith(TEXT("(")))
				{
					// Value is a list and we need to find the end
					const TCHAR* ValueBegin = Value.GetData();
					// Extend to end of string which we know is null terminated
					const int32 EndIndex = FStringView(ValueBegin).Find(TEXT(")"));
					if (EndIndex == INDEX_NONE)
					{
						UE_LOGF(LogPlatformFileManagedStorage, Error, "Found unparsable directory list in [PersistentStorageManager]:Categories");
						ParseCategory.bParseOk = false;
					}
					else
					{
						Value = FStringView(ValueBegin, EndIndex + 1);

						// Split Directories
						Value = UE::String::RemoveFromStart(Value, TEXT("("));
						Value = UE::String::RemoveFromEnd(Value, TEXT(")"));

						UE::String::ParseTokens(Value, TEXT(','), ParseCategory.Directories, ParseTokensOptions);
					}
				}
				else
				{
					// Value is a single directory
					ParseCategory.Directories.Add(Value);
				}

				for (FStringView& Dir : ParseCategory.Directories)
				{
					Dir = UE::String::RemoveFromStart(Dir, TEXT("\""));
					Dir = UE::String::RemoveFromEnd(Dir, TEXT("\""));
					Dir.TrimStartAndEndInline();
				}

				// Don't allow empty dirs that match everything
				ParseCategory.Directories.RemoveAll([](FStringView Dir) { return Dir.IsEmpty(); });
			}

		}, ParseTokensOptions);

		if (ParseCategory.bParseOk && ParseCategory.Name.IsEmpty())
		{
			// This can happen if the Name Key was never provided
			UE_LOGF(LogPlatformFileManagedStorage, Error, "Found unnamed category in [PersistentStorageManager]:Categories");
			ParseCategory.bParseOk = false;
		}

		if (ParseCategory.bParseOk)
		{
			TArray<FString> Directories;
			Directories.Empty(ParseCategory.Directories.Num());
			for (FStringView& ParseDir : ParseCategory.Directories)
			{
				FString DirectoryName(ParseDir);

				bool bUsedCustomDirectory = false;
				for (const TPair<FString, FString>& DirectoryMapping : CustomDirectoryReplace)
				{
					if (DirectoryName.ReplaceInline(*DirectoryMapping.Key, *DirectoryMapping.Value) > 0)
					{
						bUsedCustomDirectory = true;
					}
				}

				if (bUsedCustomDirectory)
				{
					FPaths::NormalizeDirectoryName(DirectoryName);
				}
				else
				{
					// also normalizes
					DirectoryName = ManagedStorageInternal::MakeAbsPath(FPaths::ProjectPersistentDownloadDir() / DirectoryName);
				}

				Directories.Add(MoveTemp(DirectoryName));
			}

			if (int64* CVarQuotaMB = CVarQuotas.FindByHash(GetTypeHash(ParseCategory.Name), ParseCategory.Name))
			{
				ParseCategory.QuotaMB = *CVarQuotaMB;
				UE_LOGFMT(LogPlatformFileManagedStorage, Log, "Using CVar Quota for category {category}", ParseCategory.Name);
			}
			if (int64* CVarOptionalQuotaMB = CVarOptionalQuotas.FindByHash(GetTypeHash(ParseCategory.Name), ParseCategory.Name))
			{
				ParseCategory.OptionalQuotaMB = *CVarOptionalQuotaMB;
				UE_LOGFMT(LogPlatformFileManagedStorage, Log, "Using CVar Optional Quota for category {category}", ParseCategory.Name);
			}

			const int64 Quota = (ParseCategory.QuotaMB >= 0) ? ParseCategory.QuotaMB * 1024 * 1024 : -1;	// Quota being negative means infinite quota
			const int64 OptionalQuota = (ParseCategory.OptionalQuotaMB >= 0) ? ParseCategory.OptionalQuotaMB * 1024 * 1024 : 0;
			Categories.Emplace(FString(ParseCategory.Name), MoveTemp(Directories), Quota, OptionalQuota);
		}
	}

	FString DefaultCategoryName;
	GConfig->GetString(TEXT("PersistentStorageManager"), TEXT("DefaultCategoryName"), DefaultCategoryName, GEngineIni);
	DefaultCategory = Algo::IndexOfBy(Categories, DefaultCategoryName, [](const FPersistentStorageCategory& Cat) { return Cat.GetCategoryName(); });
	if (DefaultCategory == INDEX_NONE)
	{
		UE_LOGF(LogPlatformFileManagedStorage, Error, "Default category %ls doesn't exist", *DefaultCategoryName);
	}

	return FCategoryInfo(MoveTemp(Categories), DefaultCategory);
}

void FPersistentStorageManager::FRootDirInfo::Init(TArrayView<const FPersistentStorageCategory> InCategories)
{
	FString PersistentDownloadDir = ManagedStorageInternal::MakeAbsPath(FPaths::ProjectPersistentDownloadDir());

	for (const FPersistentStorageCategory& Category : InCategories)
	{
		for (const FString& Dir : Category.GetDirectories())
		{
			if (!ManagedStorageInternal::IsUnderDirectory(Dir, PersistentDownloadDir))
			{
				RootDirectories.Add(Dir);
			}
		}
	}

	// Must be last, see FRootDirInfo::GetPersistentDownloadDir
	RootDirectories.Add(MoveTemp(PersistentDownloadDir));

	SavedDir = ManagedStorageInternal::MakeAbsPath(FPaths::ProjectSavedDir());

	bAllowSavedDirPathsInDefaultCategory = ManagedStorageInternal::IsUnderDirectory(GetPersistentDownloadDir(), GetSavedDir());
}

FPersistentStorageManager::FCategoryInfo::FCategoryInfo(TArray<FPersistentStorageCategory>&& InCategories, int32 InDefaultCategory) 
	: Categories(MoveTemp(InCategories))
	, DefaultCategory(InDefaultCategory)
{
}
