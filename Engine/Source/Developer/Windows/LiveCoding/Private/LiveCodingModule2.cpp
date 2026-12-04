// Copyright Epic Games, Inc. All Rights Reserved.

#if LC_VERSION == 2

#include "LiveCodingModule2.h"
#include "LiveCodingLog.h"
#include "LiveCodingSettings.h"
#include "BuildSettings.h"
#include "Algo/Sort.h"
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/StringView.h"
#include "CoreGlobals.h"
#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#if WITH_EDITOR
	#include "Kismet2/ReloadUtilities.h"
#else
	#include "UObject/Reload.h"
#endif
#if WITH_ENGINE
	#include "Engine/Engine.h"
	#include "UObject/StrongObjectPtr.h"
	#include "UObject/UObjectIterator.h"
#endif

#include "Windows/AllowWindowsPlatformTypes.h"
#include "LPP_API_x64_CPP.h"
#include "Windows/HideWindowsPlatformTypes.h"

IMPLEMENT_MODULE(FLiveCodingModule, LiveCoding)

extern "C" __declspec(dllexport) void LppEpicUnrealEngineMarker()
{
}

#define LOCTEXT_NAMESPACE "LiveCodingModule"

LLM_DEFINE_TAG(LiveCoding);

namespace
{
	TAtomic<bool> GCompileActive = false;
	TAtomic<bool> GCompileFailed = false;
	TAtomic<bool> GPatchApplied = false;
	TAtomic<uint8> GCompileResult = static_cast<uint8>(ELiveCodingCompileResult::NoChanges);
	TAtomic<FLiveCodingModule*> GLiveCodingModule = nullptr;
	FCriticalSection GCompileStateCriticalSection;

	// Snapshotted into GScheduledReloadGeneration per request so the reinstancing block in Tick()
	// can reject a late, misattributed reload from a superseded request.
	TAtomic<int32> GCompileGeneration = 0;

	// The generation active at the moment Agent->ScheduleReload() was called for this request.
	TAtomic<int32> GScheduledReloadGeneration = -1;

	constexpr const TCHAR* BrokerExecutableName = TEXT("LPP_Broker.exe");
	constexpr DWORD BrokerStartupTimeoutMs = 15000;
	constexpr DWORD ListenerShutdownTimeoutMs = 20000;

	bool BeginCompileRequest()
	{
		FScopeLock Lock(&GCompileStateCriticalSection);
		if (GCompileActive.Load())
		{
			return false;
		}

		GCompileFailed = false;
		GPatchApplied = false;
		GCompileResult = static_cast<uint8>(ELiveCodingCompileResult::InProgress);

		++GCompileGeneration;
		GCompileActive = true;
		return true;
	}

	void FinishCompileRequest()
	{
		ELiveCodingCompileResult Result;
		{
			// A request failed by FailCompileRequest can still receive Live++'s end hook later. Only the first
			// completion owns the result so a late callback cannot overwrite the failure.
			FScopeLock Lock(&GCompileStateCriticalSection);
			if (!GCompileActive.Load())
			{
				return;
			}

			Result = GCompileFailed.Load()
				? ELiveCodingCompileResult::Failure
				: (GPatchApplied.Load() ? ELiveCodingCompileResult::Success : ELiveCodingCompileResult::NoChanges);
			GCompileResult = static_cast<uint8>(Result);
			GCompileActive = false;
		}

		// Live++ hooks (e.g. GlobalHotReloadEndHook) can call this off the game thread;
		// GetOnCompileFinishedDelegate() listeners expect delivery on the game thread, same as
		// GetOnPatchCompleteDelegate() and GetOnActivatedDelegate().
		AsyncTask(ENamedThreads::GameThread, [Result]()
		{
			if (FLiveCodingModule* Module = GLiveCodingModule.Load())
			{
				Module->GetOnCompileFinishedDelegate().Broadcast(Result);
			}
		});
	}

	bool ReturnCompileResult(ELiveCodingCompileResult Result, ELiveCodingCompileResult* OutResult)
	{
		if (OutResult)
		{
			*OutResult = Result;
		}
		return Result == ELiveCodingCompileResult::Success || Result == ELiveCodingCompileResult::NoChanges || Result == ELiveCodingCompileResult::InProgress;
	}
}

#if !WITH_EDITOR
class FNullReload : public IReload
{
public:
	FNullReload()
	{
		BeginReload(EActiveReloadType::LiveCoding, *this);
	}

	~FNullReload()
	{
		EndReload();
	}

	virtual EActiveReloadType GetType() const override
	{
		return EActiveReloadType::LiveCoding;
	}

	virtual const TCHAR* GetPrefix() const override
	{
		return TEXT("LIVECODING");
	}

	virtual void NotifyFunctionRemap(FNativeFuncPtr NewFunctionPointer, FNativeFuncPtr OldFunctionPointer) override
	{
	}

	virtual void NotifyChange(UClass* New, UClass* Old) override
	{
	}

	virtual void NotifyChange(UEnum* New, UEnum* Old) override
	{
	}

	virtual void NotifyChange(UScriptStruct* New, UScriptStruct* Old) override
	{
	}

	virtual void NotifyChange(UPackage* New, UPackage* Old) override
	{
	}

	virtual bool GetEnableReinstancing(bool bHasChanged) const override
	{
		if (bHasChanged && !bReportedUnsupportedTypeChange)
		{
			bReportedUnsupportedTypeChange = true;
			bHasReinstancingOccurred = true;
			static const TCHAR* Message = TEXT("Object structure changes detected. Live Coding re-instancing isn't supported in builds without the editor");
			UE_LOGF(LogLiveCoding, Error, "%ls", Message);
#if WITH_ENGINE
			if (GEngine)
			{
				GEngine->AddOnScreenDebugMessage(uint64(uintptr_t(this)), 5.0f, FColor::Red, Message);
			}
#endif
		}
		return false;
	}

	bool HasReinstancingOccurred() const
	{
		return bHasReinstancingOccurred;
	}

	virtual void Reinstance() override
	{
	}

	virtual UObject* GetReinstancedCDO(UObject* CDO) override
	{
		return CDO;
	}

	virtual const UObject* GetReinstancedCDO(const UObject* CDO) override
	{
		return CDO;
	}

	virtual const TMap<UClass*, UClass*>& GetReinstancedClasses() override
	{
		static const TMap<UClass*, UClass*> Empty;
		return Empty;
	}

	virtual const TArray<UClass*>& GetNewClasses() override
	{
		static const TArray<UClass*> Empty;
		return Empty;
	}

private:
	mutable bool bReportedUnsupportedTypeChange = false;
	mutable bool bHasReinstancingOccurred = false;
};
#endif

template <typename ReloadType>
static bool CompleteReloadOnGameThread(ReloadType& Reload, ILiveCodingModule::FOnPatchCompleteDelegate& OnPatchCompleteDelegate)
{
	check(IsInGameThread());

#if WITH_COREUOBJECT && WITH_ENGINE
	// Match the established LPP1 flow. Keep newly created objects alive until the old
	// instances and classes have been collected, since reinstancing deliberately skips GC.
	TArray<UObject*> StartingObjects;
	if (Reload.GetEnableReinstancing(false))
	{
		StartingObjects.Reserve(1024);
		for (TObjectIterator<UObject> It(EObjectFlags::RF_NoFlags); It; ++It)
		{
			StartingObjects.Add(*It);
		}
		Algo::Sort(StartingObjects);
	}

	// Patched generated-code initializers populated the deferred UObject registries while
	// this Reload object was active. Processing them detects UHT version/layout changes and
	// invokes FReload's class, struct, enum, CDO and instance reinstancing machinery.
	ProcessNewlyLoadedUObjects();

#if WITH_EDITOR
	Reload.Finalize(false);
#endif

	TArray<TStrongObjectPtr<UObject>> NewObjects;
	if (Reload.GetEnableReinstancing(false))
	{
		// Exclude objects already marked as garbage (for example temporary FVTableHelper objects created by
		// UClass::HotReloadPrivateStaticClass) so TStrongObjectPtr::AddRef() does not promote them into GRoots
		// and cause CollectGarbage() to run AddReferencedObjects on partially constructed objects.
		for (TObjectIterator<UObject> It(EObjectFlags::RF_NoFlags, EInternalObjectFlags::Garbage); It; ++It)
		{
			if (Algo::BinarySearch(StartingObjects, *It) == INDEX_NONE && !It->GetClass()->HasAnyClassFlags(CLASS_NewerVersionExists))
			{
				NewObjects.Emplace(*It);
			}
		}

		// Old reinstanced classes must never recreate their CDO using the now-patched
		// constructor and their obsolete Blueprint/reflection layout.
		static UObject* DummyDefaultObject = UObject::StaticClass()->GetDefaultObject(false);
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (Class->GetName().StartsWith(TEXT("LIVECODING_")) || Class->GetName().StartsWith(TEXT("REINST_")))
			{
				Class->SetDefaultObject(DummyDefaultObject);
			}
		}
	}

	// Give systems a chance to release stale references before destructors from the old
	// code/layout run, then collect obsolete instances and classes.
	FCoreUObjectDelegates::ReloadCompleteDelegate.Broadcast(EReloadCompleteReason::None);
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
	NewObjects.Empty();
#endif

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::LiveCodingReload);
	OnPatchCompleteDelegate.Broadcast();
	return Reload.HasReinstancingOccurred();
}

struct FLiveCodingVfsEntry
{
	FString Role;
	FString VirtualPath;
	FString LocalPath;
};

static void NormalizeVfsDirectory(FString& Path)
{
	FPaths::NormalizeDirectoryName(Path);
	FPaths::MakePlatformFilename(Path);
}

static FString NormalizeVfsFile(FString Path)
{
	if (!Path.IsEmpty())
	{
		Path = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeFilename(Path);
		FPaths::MakePlatformFilename(Path);
	}
	return Path;
}

static FString InferVfsRole(const FString& VirtualPath)
{
	const FString Name = FPaths::GetCleanFilename(VirtualPath);
	if (Name.Equals(TEXT("Root"), ESearchCase::IgnoreCase))
	{
		return TEXT("Root");
	}
	if (Name.Equals(TEXT("MSVC"), ESearchCase::IgnoreCase))
	{
		return TEXT("Compiler");
	}
	if (Name.Equals(TEXT("WinSDK"), ESearchCase::IgnoreCase))
	{
		return TEXT("WinSDK");
	}
	return FString();
}

static void AddVfsEntry(TArray<FLiveCodingVfsEntry>& Entries, FLiveCodingVfsEntry Entry, bool bAuthoritative)
{
	NormalizeVfsDirectory(Entry.VirtualPath);
	NormalizeVfsDirectory(Entry.LocalPath);
	if (Entry.VirtualPath.IsEmpty() || Entry.LocalPath.IsEmpty())
	{
		return;
	}

	for (FLiveCodingVfsEntry& Existing : Entries)
	{
		if (Existing.VirtualPath.Equals(Entry.VirtualPath, ESearchCase::IgnoreCase))
		{
			if (bAuthoritative)
			{
				Existing = MoveTemp(Entry);
			}
			else if (Existing.Role.IsEmpty())
			{
				Existing.Role = Entry.Role;
			}
			return;
		}
	}
	Entries.Add(MoveTemp(Entry));
}

static TArray<FLiveCodingVfsEntry> ParseVfsEntries(const TCHAR* VfsEntries)
{
	TArray<FLiveCodingVfsEntry> Result;
	TArray<FString> Fields;
	FString(VfsEntries).ParseIntoArray(Fields, TEXT(";"), true);
	for (int32 Index = 0; Index + 1 < Fields.Num(); Index += 2)
	{
		AddVfsEntry(Result, { InferVfsRole(Fields[Index]), MoveTemp(Fields[Index]), MoveTemp(Fields[Index + 1]) }, false);
	}
	return Result;
}

static FString SerializeVfsEntries(const TArray<FLiveCodingVfsEntry>& Entries)
{
	FString Result;
	for (const FLiveCodingVfsEntry& Entry : Entries)
	{
		if (!Result.IsEmpty())
		{
			Result += TEXT(";");
		}
		Result += Entry.VirtualPath;
		Result += TEXT(";");
		Result += Entry.LocalPath;
	}
	return Result;
}

static const FLiveCodingVfsEntry* FindVfsEntryByRole(const TArray<FLiveCodingVfsEntry>& Entries, const TCHAR* Role)
{
	return Entries.FindByPredicate([Role](const FLiveCodingVfsEntry& Entry)
	{
		return Entry.Role.Equals(Role, ESearchCase::IgnoreCase);
	});
}

static const FLiveCodingVfsEntry* FindVfsEntryByVirtualName(const TArray<FLiveCodingVfsEntry>& Entries, const FString& Name)
{
	return Entries.FindByPredicate([&Name](const FLiveCodingVfsEntry& Entry)
	{
		return FPaths::GetCleanFilename(Entry.VirtualPath).Equals(Name, ESearchCase::IgnoreCase);
	});
}

// Returns the project folder at the same path relative to EngineDirectory as EngineLocalPath (under Intermediate/External when bExternal), or empty if it isn't under EngineDirectory.
static FString MakeProjectPathFromEnginePath(const FString& EngineLocalPath, FString EngineDirectory, const FString& ProjectDirectory, const bool bExternal)
{
	NormalizeVfsDirectory(EngineDirectory);
	FString LocalPath = EngineLocalPath;
	NormalizeVfsDirectory(LocalPath);

	const FString EnginePrefix = EngineDirectory + TEXT("\\");
	if (!LocalPath.StartsWith(EnginePrefix, ESearchCase::IgnoreCase))
	{
		return FString();
	}

	FString RelativePath = LocalPath.RightChop(EnginePrefix.Len());
	if (bExternal)
	{
		const FString IntermediatePrefix = TEXT("Intermediate\\");
		if (!RelativePath.StartsWith(IntermediatePrefix, ESearchCase::IgnoreCase))
		{
			return FString();
		}
		RelativePath = TEXT("Intermediate\\External\\") + RelativePath.RightChop(IntermediatePrefix.Len());
	}
	return ProjectDirectory / RelativePath;
}

static TArray<FLiveCodingVfsEntry> BuildVfsEntries()
{
	TArray<FLiveCodingVfsEntry> BuildEntries = ParseVfsEntries(BuildSettings::GetVfsPathsWide());
	TArray<FLiveCodingVfsEntry> Result;

	// Shared engine modules intentionally contain only target-independent BuildSettings.
	// Match LPP1 by prepending the actual runtime project so project compilands win over
	// an enclosing engine root and projects on any drive map to the same VFS namespace.
	const FString ProjectFile = NormalizeVfsFile(FPaths::GetProjectFilePath());
	if (!ProjectFile.IsEmpty())
	{
		const FLiveCodingVfsEntry* RootEntry = FindVfsEntryByRole(BuildEntries, TEXT("Root"));
		const FString VfsRoot = RootEntry ? FPaths::GetPath(RootEntry->VirtualPath) : TEXT("Z:\\UEVFS");
		const FString ProjectDirectory = FPaths::GetPath(ProjectFile);

		// UBT names project roots after the project folder, or uses the generic folder names when it starts with Clang (CppRootPaths.cs)
		const FString ProjectFolderName = FPaths::GetCleanFilename(ProjectDirectory);
		const bool bUsesGenericProjectNames = ProjectFolderName.StartsWith(TEXT("Clang"), ESearchCase::CaseSensitive);
		const FString ProjectName = bUsesGenericProjectNames ? FString(TEXT("Project")) : ProjectFolderName;

		// Engine paths in BuildSettings are where it was built, so derive relative paths from that location, not the runtime engine dir
		const FString BuildEngineDirectory = RootEntry != nullptr ? RootEntry->LocalPath / TEXT("Engine") : FPaths::ConvertRelativePathToFull(FPaths::EngineDir());

		// The engine intermediate folder is the app name plus the intermediate environment suffix (e.g. NU), the app name being the folder above EngineGenerated's Inc
		const FLiveCodingVfsEntry* const EngineGeneratedEntry = FindVfsEntryByVirtualName(BuildEntries, TEXT("EngineGenerated"));
		const FLiveCodingVfsEntry* const EngineIntermediateEntry = FindVfsEntryByVirtualName(BuildEntries, TEXT("EngineIntermediate"));
		FString IntermediateSuffix;
		if (EngineGeneratedEntry != nullptr && EngineIntermediateEntry != nullptr)
		{
			const FString AppName = FPaths::GetCleanFilename(FPaths::GetPath(EngineGeneratedEntry->LocalPath));
			const FString EngineIntermediateFolderName = FPaths::GetCleanFilename(EngineIntermediateEntry->LocalPath);
			if (EngineIntermediateFolderName.StartsWith(AppName, ESearchCase::IgnoreCase))
			{
				IntermediateSuffix = EngineIntermediateFolderName.RightChop(AppName.Len());
			}
		}

		// Mirror UBT's project roots (CppRootPathFolder in CppRootPaths.cs, set in UEToolChain::SetUpGlobalEnvironment) from the
		// engine root of the same kind. UBA matches by prefix and these virtual names start with the project's, so they come before Project.
		struct FProjectVfsRootKind
		{
			const TCHAR* Name;
			bool bNamedAfterTarget; // The project's folder is named after the target, the engine's after the app
		};
		const FProjectVfsRootKind ProjectRootKinds[] = { { TEXT("Generated"), false }, { TEXT("Intermediate"), true } };

		for (const FProjectVfsRootKind& Kind : ProjectRootKinds)
		{
			const FLiveCodingVfsEntry* const EngineEntry = FindVfsEntryByVirtualName(BuildEntries, FString(TEXT("Engine")) + Kind.Name);
			if (EngineEntry == nullptr)
			{
				continue;
			}

			const FString EngineLocalPath = Kind.bNamedAfterTarget ? FPaths::GetPath(EngineEntry->LocalPath) / (FPlatformMisc::GetUBTTargetName() + IntermediateSuffix) : EngineEntry->LocalPath;
			for (const bool bExternal : { false, true })
			{
				const FString Suffix = FString(bExternal ? TEXT("External") : TEXT("")) + Kind.Name;
				AddVfsEntry(Result,
					{ TEXT("Project") + Suffix, VfsRoot / (ProjectName + Suffix), MakeProjectPathFromEnginePath(EngineLocalPath, BuildEngineDirectory, ProjectDirectory, bExternal) }, true);
			}
		}

		AddVfsEntry(Result,
			{ TEXT("Project"), VfsRoot / ProjectName, ProjectDirectory }, true);
	}

	for (FLiveCodingVfsEntry& Entry : BuildEntries)
	{
		AddVfsEntry(Result, MoveTemp(Entry), false);
	}
	return Result;
}

// Adds the system libraries (bare .lib names such as kernel32.lib) listed in a UBT link response file.
static void AddSystemLibrariesFromLinkResponseFile(const FString& ResponseFilePath, TSet<FString>& OutSystemLibraries)
{
	FString ResponseFile;
	if (!FFileHelper::LoadFileToString(ResponseFile, *ResponseFilePath))
	{
		return;
	}

	const TCHAR* Stream = *ResponseFile;
	FString Token;
	while (FParse::Token(Stream, Token, false))
	{
		const bool bHasPath = Token.Contains(TEXT("/")) || Token.Contains(TEXT("\\"));
		if (!bHasPath && Token.EndsWith(TEXT(".lib"), ESearchCase::IgnoreCase))
		{
			OutSystemLibraries.Add(Token);
		}
	}
}

static FString BuildRadLinkerCommandLine(const TArray<FLiveCodingVfsEntry>& VfsEntries)
{
	FString CommandLine;
	const FLiveCodingVfsEntry* CompilerEntry = FindVfsEntryByRole(VfsEntries, TEXT("Compiler"));
	const FLiveCodingVfsEntry* WinSdkEntry = FindVfsEntryByRole(VfsEntries, TEXT("WinSDK"));
	const FString MsvcRoot = CompilerEntry ? CompilerEntry->LocalPath : FString();
	const FString WinSdkRoot = WinSdkEntry ? WinSdkEntry->LocalPath : FString();

	const FString MsvcLibraryPath = MsvcRoot / TEXT("lib/x64");
	if (IFileManager::Get().DirectoryExists(*MsvcLibraryPath))
	{
		CommandLine += FString::Printf(TEXT("/LIBPATH:\"%s\" "), *MsvcLibraryPath);
	}

	TArray<FString> WinSdkVersions;
	IFileManager::Get().FindFiles(WinSdkVersions, *(WinSdkRoot / TEXT("Lib/*")), false, true);
	WinSdkVersions.Sort([](const FString& Left, const FString& Right) { return Left > Right; });
	for (const FString& Version : WinSdkVersions)
	{
		const FString UmLibraryPath = WinSdkRoot / TEXT("Lib") / Version / TEXT("um/x64");
		const FString UcrtLibraryPath = WinSdkRoot / TEXT("Lib") / Version / TEXT("ucrt/x64");
		if (IFileManager::Get().DirectoryExists(*UmLibraryPath) && IFileManager::Get().DirectoryExists(*UcrtLibraryPath))
		{
			CommandLine += FString::Printf(TEXT("/LIBPATH:\"%s\" /LIBPATH:\"%s\" "), *UmLibraryPath, *UcrtLibraryPath);
			break;
		}
	}

	// RAD Linker's PDB does not retain the original link command line. A patch which
	// introduces a new imported symbol therefore needs the import libraries belonging
	// to the DLLs loaded by this process. Resolve them from Unreal's standard per-module
	// intermediate layout at activation time. This is target-specific without adding
	// target metadata to UBT or enumerating unrelated platform binaries.
	const FString Platform = FPlatformMisc::GetUBTPlatform();
	const FString Architecture = FPlatformMisc::GetUBTArchitecture();

	// Binaries built in the target's configuration carry a -<Platform>-<Configuration> suffix; Development ones
	// (e.g. engine modules of a DebugGame target) don't. The executable's base name is UBT's intermediate app name.
	const FString TargetConfiguration = FModuleManager::GetUBTConfiguration();
	const FString TargetBinarySuffix = FString::Printf(TEXT("-%s-%s"), *Platform, *TargetConfiguration);
	FString Target = FPlatformProcess::ExecutableName();
	Target.RemoveFromEnd(TargetBinarySuffix, ESearchCase::IgnoreCase);

	// Live++ links patches with /NODEFAULTLIB and RAD Linker records imports as "Import:<dll>" modules rather than
	// import library paths, so the system libraries must be supplied here. Take them from each loaded module's UBT
	// link response file. The CRT libraries are never listed there: cl.exe requests them via /DEFAULTLIB directives.
	TSet<FString> SystemLibraries = { TEXT("ucrt.lib"), TEXT("vcruntime.lib"), TEXT("msvcrt.lib") };
	FString ImportLibraries;

	TArray<FModuleStatus> ModuleStatuses;
	FModuleManager::Get().QueryModules(ModuleStatuses);
	int32 ImportLibraryCount = 0;
	for (const FModuleStatus& ModuleStatus : ModuleStatuses)
	{
		if (!ModuleStatus.bIsLoaded || ModuleStatus.FilePath.IsEmpty())
		{
			continue;
		}

		FString ModulePath = FPaths::ConvertRelativePathToFull(ModuleStatus.FilePath);
		FPaths::NormalizeFilename(ModulePath);
		const int32 BinariesIndex = ModulePath.Find(TEXT("/Binaries/"), ESearchCase::IgnoreCase, ESearchDir::FromEnd);
		if (BinariesIndex == INDEX_NONE)
		{
			continue;
		}

		const FString ModuleBaseName = FPaths::GetBaseFilename(ModulePath);
		const FString ModuleConfiguration = ModuleBaseName.EndsWith(TargetBinarySuffix, ESearchCase::IgnoreCase)
			? TargetConfiguration
			: FString(LexToString(EBuildConfiguration::Development));
		const FString ModuleIntermediateDir = ModulePath.Left(BinariesIndex) / TEXT("Intermediate/Build") / Platform / Architecture /
			Target / ModuleConfiguration / ModuleStatus.Name;

		AddSystemLibrariesFromLinkResponseFile(ModuleIntermediateDir / (FPaths::GetCleanFilename(ModulePath) + TEXT(".rsp")), SystemLibraries);

		const FString ImportLibrary = ModuleIntermediateDir / (ModuleBaseName + TEXT(".lib"));
		if (IFileManager::Get().FileExists(*ImportLibrary))
		{
			ImportLibraries += FString::Printf(TEXT("\"%s\" "), *ImportLibrary);
			++ImportLibraryCount;
		}
	}
	UE_LOGF(LogLiveCoding, Display, "Live++ resolved %d system and %d loaded-module import libraries for RAD Linker.", SystemLibraries.Num(), ImportLibraryCount);

	for (const FString& SystemLibrary : SystemLibraries)
	{
		CommandLine += SystemLibrary + TEXT(" ");
	}

	// vcruntime.lib(softmemtag.obj) references memcpy only from its .00cfg data, which RAD Linker does not
	// resolve to the import thunk unless something else already pulled memcpy in.
	CommandLine += TEXT("/INCLUDE:memcpy ");
	CommandLine += ImportLibraries;

	return CommandLine;
}

static bool ShouldEnableLiveCodingModule(void*, const wchar_t* ModulePath)
{
	FString NormalizedPath(ModulePath);
	FPaths::NormalizeFilename(NormalizedPath);
	const FString ModuleName = FPaths::GetCleanFilename(NormalizedPath);

	static const TCHAR* ConsolePathSegments[] =
	{
		TEXT("/PS4/"), TEXT("/PS5/"), TEXT("/XB1/"), TEXT("/XSX/"),
		TEXT("/XboxCommon/"), TEXT("/Switch/"), TEXT("/Switch2/"),
		TEXT("/Nintendo/"), TEXT("/Sony/"),
	};
	for (const TCHAR* Segment : ConsolePathSegments)
	{
		if (NormalizedPath.Contains(Segment, ESearchCase::IgnoreCase))
		{
			return false;
		}
	}

	static const TCHAR* ConsoleModuleTokens[] =
	{
		TEXT("-PS4"), TEXT("-PS5"), TEXT("-XB1"), TEXT("-XSX"),
		TEXT("-XboxCommon"), TEXT("-Switch"), TEXT("-Switch2"),
	};
	for (const TCHAR* Token : ConsoleModuleTokens)
	{
		if (ModuleName.Contains(Token, ESearchCase::IgnoreCase))
		{
			return false;
		}
	}

	// Skips modules outside our own tree or project; unrelated third-party/OS modules can't be hot-patched.
	static const FString EngineRootDir = FPaths::ConvertRelativePathToFull(FPaths::RootDir());
	static const FString ProjectRootDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	if (!NormalizedPath.StartsWith(EngineRootDir, ESearchCase::IgnoreCase) &&
		!NormalizedPath.StartsWith(ProjectRootDir, ESearchCase::IgnoreCase))
	{
		return false;
	}

	// The broker keeps the full PDB data of every enabled module in memory, and test modules are rarely live-edited.
	static const bool bEnableTestModules = FParse::Param(FCommandLine::Get(), TEXT("LiveCodingTestModules"));
	if (!bEnableTestModules)
	{
		// File names are "<Target>-<Module>[-<Platform>-<Configuration>].dll".
		TArray<FString> NameParts;
		FPaths::GetBaseFilename(NormalizedPath).ParseIntoArray(NameParts, TEXT("-"));
		if (NameParts.Num() > 1)
		{
			const FString& BareModuleName = NameParts[1];
			static const TCHAR* TestModuleSuffixes[] =
			{
				TEXT("Test"), TEXT("Tests"), TEXT("TestSuite"),
			};
			for (const TCHAR* Suffix : TestModuleSuffixes)
			{
				if (BareModuleName.EndsWith(Suffix, ESearchCase::CaseSensitive))
				{
					return false;
				}
			}
		}
	}

	return true;
}

void GlobalHotReloadStartHook(lpp::LppGlobalHotReloadStartHookId)
{
	BeginCompileRequest();
}
LPP_GLOBAL_HOTRELOAD_START_HOOK(GlobalHotReloadStartHook);

void GlobalHotReloadEndHook(lpp::LppGlobalHotReloadEndHookId)
{
	FinishCompileRequest();
}
LPP_GLOBAL_HOTRELOAD_END_HOOK(GlobalHotReloadEndHook);

void PrecompileHook(lpp::LppPrecompileHookId, const wchar_t* const recompiledModulePath, unsigned int filesToCompileCount) { UE_LOGF(LogLiveCoding, Display, "Compiling %u file(s)...", filesToCompileCount); }
LPP_PRECOMPILE_HOOK(PrecompileHook);

void CompileSuccessHook(lpp::LppCompileSuccessHookId, const wchar_t* const recompiledModulePath, const wchar_t* const recompiledSourcePath) { UE_LOGF(LogLiveCoding, Display, "Compile success!"); } 
LPP_COMPILE_SUCCESS_HOOK(CompileSuccessHook);

void CompileErrorHook(lpp::LppCompileErrorHookId, const wchar_t* const recompiledModulePath, const wchar_t* const recompiledSourcePath, const wchar_t* const compilerOutput)
{
	GCompileFailed = true;
	UE_LOGF(LogLiveCoding, Error, "Compile error:");
	UE_LOGF(LogLiveCoding, Error, "%ls", WCHAR_TO_TCHAR(compilerOutput));
}
LPP_COMPILE_ERROR_HOOK(CompileErrorHook);


void LinkStartHook(lpp::LppLinkStartHookId, const wchar_t* const recompiledModulePath) { UE_LOGF(LogLiveCoding, Display, "Linking..."); }
LPP_LINK_START_HOOK(LinkStartHook);

void LinkSuccessHook(lpp::LppLinkSuccessHookId, const wchar_t* const recompiledModulePath) { UE_LOGF(LogLiveCoding, Display, "Link sucess!"); }
LPP_LINK_SUCCESS_HOOK(LinkSuccessHook);

void LinkErrorHook(lpp::LppLinkErrorHookId, const wchar_t* const recompiledModulePath, const wchar_t* const linkerOutput)
{
	GCompileFailed = true;
	UE_LOGF(LogLiveCoding, Error, "Link error:");
	UE_LOGF(LogLiveCoding, Error, "%ls", WCHAR_TO_TCHAR(linkerOutput));
}
LPP_LINK_ERROR_HOOK(LinkErrorHook);

//void PostcompileHook(lpp::LppPostcompileHookId, const wchar_t* const recompiledModulePath, unsigned int filesToCompileCount) { UE_LOGF(LogLiveCoding, Display, "Compile done..."); } 
//LPP_POSTCOMPILE_HOOK(PostcompileHook);

// The Broker only invokes PrePatchHook/PostPatchHook for the module actually being patched, so a
// plain edit to any module other than LiveCoding.dll never reaches this hook and leaves
// GPatchApplied unset. In practice that's every real edit - nobody iterates on LiveCoding.dll
// itself - so this is diagnostic logging only, not a path worth hardening further.
void PrePatchHook(lpp::LppHotReloadPrepatchHookId, const wchar_t* const recompiledModulePath, const wchar_t* const* const modifiedFiles, unsigned int modifiedFilesCount, const wchar_t* const* const modifiedClassLayouts, unsigned int modifiedClassLayoutsCount)
{
	UE_LOGF(LogLiveCoding, Display, "Patching %u file(s)...", modifiedFilesCount);
}
LPP_HOTRELOAD_PREPATCH_HOOK(PrePatchHook);

void PostPatchHook(lpp::LppHotReloadPostpatchHookId, const wchar_t* const recompiledModulePath, const wchar_t* const* const modifiedFiles, unsigned int modifiedFilesCount, const wchar_t* const* const modifiedClassLayouts, unsigned int modifiedClassLayoutsCount)
{
	GPatchApplied = true;
	UE_LOGF(LogLiveCoding, Display, "Patching done!");
}
LPP_HOTRELOAD_POSTPATCH_HOOK(PostPatchHook);


FLiveCodingModule::FLiveCodingModule()
{
}

FLiveCodingModule::~FLiveCodingModule()
{
}

enum class EBrokerWaitResult : uint8
{
	Ready,
	Exited,
	Failed,
};

uint32 StartBroker(HANDLE ShutdownEvent)
{
	// BrokerProcess may be null if the process could not be opened; the wait then only covers readiness.
	auto WaitForBrokerReady = [ShutdownEvent](HANDLE BrokerProcess) -> EBrokerWaitResult
	{
		HANDLE BrokerReadyEvent = CreateEventW(nullptr, 1, 0, L"LPP_BrokerReadyForConnections");
		if (!BrokerReadyEvent)
		{
			UE_LOGF(LogLiveCoding, Error, "CreateEventW failed while waiting for the LiveCoding Broker (error %u).", GetLastError());
			return EBrokerWaitResult::Failed;
		}

		const HANDLE WaitHandles[] = { ShutdownEvent, BrokerReadyEvent, BrokerProcess };
		const DWORD WaitHandleCount = BrokerProcess ? 3 : 2;
		const DWORD WaitResult = WaitForMultipleObjects(WaitHandleCount, WaitHandles, false, BrokerStartupTimeoutMs);
		CloseHandle(BrokerReadyEvent);
		if (WaitResult == WAIT_OBJECT_0)
		{
			return EBrokerWaitResult::Failed;
		}
		if (WaitResult == WAIT_OBJECT_0 + 2)
		{
			return EBrokerWaitResult::Exited;
		}
		if (WaitResult != WAIT_OBJECT_0 + 1)
		{
			UE_LOGF(LogLiveCoding, Error, "Timed out waiting for the LiveCoding Broker to accept connections (result %u).", WaitResult);
			return EBrokerWaitResult::Failed;
		}
		return EBrokerWaitResult::Ready;
	};

	// Check whether a Broker is already running before starting another process.
	// The Broker shuts down after an idle delay while holding the startup mutex, and resets its ready event first.
	// The mutex is released when its process exits, so a Broker found here can still be exiting: start a new one after it.
	FPlatformProcess::FProcEnumerator ProcessEnumerator;
	while (ProcessEnumerator.MoveNext())
	{
		const FString ProcessName = ProcessEnumerator.GetCurrent().GetName();
		if (ProcessName == BrokerExecutableName)
		{
			const uint32 ExistingProcessId = ProcessEnumerator.GetCurrent().GetPID();
			HANDLE ExistingProcess = OpenProcess(SYNCHRONIZE, false, ExistingProcessId);
			// ERROR_INVALID_PARAMETER means the process exited after the enumeration. Other errors, such as access denied,
			// leave a running Broker, so only its ready event can be waited on.
			const EBrokerWaitResult WaitResult = (!ExistingProcess && GetLastError() == ERROR_INVALID_PARAMETER)
				? EBrokerWaitResult::Exited
				: WaitForBrokerReady(ExistingProcess);
			if (ExistingProcess)
			{
				CloseHandle(ExistingProcess);
			}

			if (WaitResult != EBrokerWaitResult::Exited)
			{
				return WaitResult == EBrokerWaitResult::Ready ? ExistingProcessId : 0;
			}

			UE_LOGF(LogLiveCoding, Display, "The running LiveCoding Broker exited after being idle.");
			break;
		}
	}

	FString LivePlusPlusPath = FPaths::ConvertRelativePathToFull(FPaths::EngineDir() / TEXT("Binaries/") / FPlatformProcess::GetBinariesSubdirectory() / TEXT("LivePlusPlus"));

	UE_LOGF(LogLiveCoding, Display, "Starting LiveCoding Broker.");

	FString BrokerExe = LivePlusPlusPath / BrokerExecutableName;
	uint32 ProcessId;
	FProcHandle BrokerProcess = FPlatformProcess::CreateProc(*BrokerExe, TEXT(""), true, true, true, &ProcessId, 0, NULL, NULL, NULL);
	if (!BrokerProcess.IsValid())
	{
		UE_LOGF(LogLiveCoding, Error, "Failed to start broker '%ls'.", *BrokerExe);
		return 0;
	}
	FPlatformProcess::CloseProc(BrokerProcess);

	// The started process copies the Broker to %TEMP%\LPP, starts the copy and exits, so wait for readiness only and
	// return the PID of the copy. If no copy could be made, the started process is the Broker.
	if (WaitForBrokerReady(nullptr) != EBrokerWaitResult::Ready)
	{
		return 0;
	}

	FPlatformProcess::FProcEnumerator BrokerEnumerator;
	while (BrokerEnumerator.MoveNext())
	{
		const uint32 BrokerProcessId = BrokerEnumerator.GetCurrent().GetPID();
		if (BrokerProcessId != ProcessId && BrokerEnumerator.GetCurrent().GetName() == BrokerExecutableName)
		{
			return BrokerProcessId;
		}
	}
	return ProcessId;
}

static uint32 StartBrokerSerialized(HANDLE ShutdownEvent)
{
	HANDLE HotKeyMutex = CreateMutexW(nullptr, false, L"Global\\LiveCodingHotKeyMutex");
	if (!HotKeyMutex)
	{
		UE_LOGF(LogLiveCoding, Error, "CreateMutexW failed while serializing LiveCoding Broker startup (error %u).", GetLastError());
		return 0;
	}
	ON_SCOPE_EXIT { CloseHandle(HotKeyMutex); };

	const HANDLE WaitHandles[] = { ShutdownEvent, HotKeyMutex };
	const DWORD WaitResult = WaitForMultipleObjects(UE_ARRAY_COUNT(WaitHandles), WaitHandles, false, BrokerStartupTimeoutMs);
	if (WaitResult == WAIT_OBJECT_0)
	{
		return 0;
	}
	if (WaitResult != WAIT_OBJECT_0 + 1 && WaitResult != WAIT_ABANDONED_0 + 1)
	{
		UE_LOGF(LogLiveCoding, Error, "Failed to acquire the LiveCoding Broker startup mutex (result %u).", WaitResult);
		return 0;
	}
	ON_SCOPE_EXIT { ReleaseMutex(HotKeyMutex); };
	return StartBroker(ShutdownEvent);
}

static BOOL CALLBACK ShowBrokerWindow(HWND Window, LPARAM BrokerPid)
{
	DWORD WindowPid = 0;
	GetWindowThreadProcessId(Window, &WindowPid);
	if (WindowPid != static_cast<DWORD>(BrokerPid) || GetWindow(Window, GW_OWNER) != nullptr)
	{
		return true;
	}

	// The Broker also owns hidden Qt helper windows (tray icon messages, screen changes) that would show up blank.
	// Qt registers top-level widget windows under a "Qt<version>QWindowIcon" class.
	TCHAR ClassName[256];
	const int32 ClassNameLength = GetClassNameW(Window, ClassName, UE_ARRAY_COUNT(ClassName));
	if (FStringView(ClassName, ClassNameLength).EndsWith(TEXTVIEW("QWindowIcon")))
	{
		// SW_SHOWNORMAL restores the window if it is minimized or maximized; the Broker then applies its own "initial window
		// state" preference when it sees the window shown (MainWindow::ShowAndBringToFront).
		ShowWindow(Window, SW_SHOWNORMAL);
		SetForegroundWindow(Window);
		return false;
	}
	return true;
}

unsigned long STDCALL FLiveCodingModule::ListenerThreadProc(void* ModulePtr)
{
	FLiveCodingModule& Module = *(FLiveCodingModule*)ModulePtr;

	// The hot key is optional and Broker activation below does not depend on it.
	HWND hwnd = nullptr;
	if (Module.bListenForHotKey)
	{
		WNDCLASSA wc = { };
		wc.lpfnWndProc = DefWindowProcA;
		wc.hInstance = hInstance;
		wc.lpszClassName = "LiveCodingHiddenWindow";
		RegisterClassA(&wc);

		hwnd = CreateWindowExA(0, "LiveCodingHiddenWindow", "RawInputListener", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
		if (!hwnd)
		{
			UE_LOGF(LogLiveCoding, Warning, "CreateWindowEx failed when setting up listener for hot key (error %u); the hot key is unavailable.", GetLastError());
		}
		else
		{
			RAWINPUTDEVICE rid { 0x01, 0x06, RIDEV_INPUTSINK, hwnd };
			if (!RegisterRawInputDevices(&rid, 1, sizeof(rid)))
			{
				UE_LOGF(LogLiveCoding, Warning, "RegisterRawInputDevices failed when setting up listener for hot key (error %u); the hot key is unavailable.", GetLastError());
			}
		}
	}
	ON_SCOPE_EXIT
	{
		if (hwnd)
		{
			DestroyWindow(hwnd);
		}
		if (Module.bListenForHotKey)
		{
			UnregisterClassA("LiveCodingHiddenWindow", hInstance);
		}
	};

	auto ProcessBrokerActivation = [&Module]()
	{
		// Publish the in-progress state before consuming the pending state. Tick must
		// never observe both as false while this thread owns an activation request.
		Module.bBrokerStartupInProgress = true;
		if (!Module.bPendingBrokerActivation.Exchange(false))
		{
			Module.bBrokerStartupInProgress = false;
			return;
		}

		FBrokerActivationResult Result;
		Result.bRequestReload = Module.bPendingReloadRequest.Exchange(false);
		Result.bShowBroker = Module.bPendingShowBroker.Exchange(false);
		Result.BrokerPid = StartBrokerSerialized(static_cast<HANDLE>(Module.ListenerShutdownEvent));
		Module.BrokerActivationResults.Enqueue(Result);
		Module.bBrokerStartupInProgress = false;
	};

	// Shutdown comes first so it wins when both are signaled.
	const HANDLE WaitHandles[] = { static_cast<HANDLE>(Module.ListenerShutdownEvent), static_cast<HANDLE>(Module.ListenerActivateEvent) };
	bool bQuit = false;
	while (!bQuit)
	{
		// Messages are only pumped while the hot key window exists; when the hot key is not wanted, the thread makes no USER32 calls.
		const DWORD WaitResult = hwnd
			? MsgWaitForMultipleObjects(UE_ARRAY_COUNT(WaitHandles), WaitHandles, false, INFINITE, QS_ALLINPUT)
			: WaitForMultipleObjects(UE_ARRAY_COUNT(WaitHandles), WaitHandles, false, INFINITE);
		if (WaitResult == WAIT_OBJECT_0)
		{
			break;
		}
		if (WaitResult == WAIT_OBJECT_0 + 1)
		{
			ProcessBrokerActivation();
			continue;
		}
		if (!hwnd || WaitResult != WAIT_OBJECT_0 + UE_ARRAY_COUNT(WaitHandles))
		{
			UE_LOGF(LogLiveCoding, Error, "The Live Coding listener wait failed (result %u, error %u).", WaitResult, GetLastError());
			break;
		}

		MSG Message;
		while (PeekMessageW(&Message, nullptr, 0, 0, PM_REMOVE))
		{
			if (Message.message == WM_QUIT)
			{
				bQuit = true;
				break;
			}

			TranslateMessage(&Message);
			DispatchMessage(&Message);
			if (Message.message == WM_INPUT && (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_MENU) & 0x8000) && (GetAsyncKeyState(VK_F11) & 0x8000))
			{
				Module.OnHotKeyPressed();
			}
		}
	}
	return 0;
}

void FLiveCodingModule::OnHotKeyPressed()
{
	// Raw input is delivered on the listener thread. Unreal delegates and all module
	// lifecycle state are owned by the game thread.
	AsyncTask(ENamedThreads::GameThread, []()
	{
		if (FLiveCodingModule* Module = GLiveCodingModule.Load())
		{
			Module->RunAfterAutoStartPrompt([](FLiveCodingModule& M)
			{
				M.Activate(true, GetDefault<ULiveCodingSettings>()->bOpenWindowOnCompile);
			});
		}
	});
}

void FLiveCodingModule::StartupModule()
{
	LLM_SCOPE_BYTAG(LiveCoding);

	check(IsInGameThread());
	bShuttingDown = false;
	GLiveCodingModule = this;

	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		SettingsSection = SettingsModule->RegisterSettings("Editor", "General", "Live Coding",
			LOCTEXT("LiveCodingSettingsName", "Live Coding"),
			LOCTEXT("LiveCodintSettingsDescription", "Settings for recompiling C++ code while the engine is running."),
			GetMutableDefault<ULiveCodingSettings>()
		);
	}

	// Like Live Coding 1: -LiveCoding or -LiveCoding=true starts Live Coding regardless of the settings, and -LiveCoding=false disables automatic startup.
	bool bCommandLineEnable = true;
	const bool bHasCommandLineValue = FParse::Bool(FCommandLine::Get(), TEXT("-LiveCoding="), bCommandLineEnable);
	const bool bForceStart = bHasCommandLineValue ? bCommandLineEnable : FParse::Param(FCommandLine::Get(), TEXT("LiveCoding"));

	// The hot key needs the listener running from startup.
	// Commandlets opt in with -LiveCoding, since they often run without an interactive window station and cannot create its window.
	// Without the hot key, Activate() starts the listener on first use, so processes that never use Live Coding pay nothing for it.
	// A failure here is retried by the next Activate().
	bListenForHotKey = !IsRunningCommandlet() || bForceStart;
	if (bListenForHotKey)
	{
		StartListenerThread();

		// Automatic startup only applies to interactive sessions with Live Coding enabled, like Live Coding 1.
		const ULiveCodingSettings* Settings = GetDefault<ULiveCodingSettings>();
		if (bCommandLineEnable && !FApp::IsUnattended() && Settings->bEnabled && Settings->Startup != ELiveCodingStartupMode::Manual)
		{
			Activate(false, Settings->Startup == ELiveCodingStartupMode::Automatic);
		}
		else if (bForceStart)
		{
			// Started from the command line, so there is no first-use cost to warn about.
			bAutoStartPromptHandled = true;
			Activate(false, false);
		}
	}
}

void FLiveCodingModule::StartListenerThread()
{
	LLM_SCOPE_BYTAG(LiveCoding);
	check(IsInGameThread());

	auto CreateListenerEvent = [](void*& Event, const bool bManualReset)
	{
		if (!Event)
		{
			Event = CreateEventW(nullptr, bManualReset, false, nullptr);
			if (!Event)
			{
				UE_LOGF(LogLiveCoding, Error, "CreateEventW failed when setting up the Live Coding listener (error %u).", GetLastError());
			}
		}
		return Event != nullptr;
	};
	if (!CreateListenerEvent(ListenerShutdownEvent, true) || !CreateListenerEvent(ListenerActivateEvent, false))
	{
		return;
	}

	ListenerThread = CreateThread(NULL, 0, &FLiveCodingModule::ListenerThreadProc, this, 0, NULL);
	if (!ListenerThread)
	{
		UE_LOGF(LogLiveCoding, Error, "CreateThread failed when setting up the Live Coding listener (error %u).", GetLastError());
	}
}

void FLiveCodingModule::ShutdownModule()
{
	check(IsInGameThread());
	bShuttingDown = true;
	GLiveCodingModule = nullptr;

	if (ListenerShutdownEvent)
	{
		SetEvent(static_cast<HANDLE>(ListenerShutdownEvent));
	}

	if (ListenerThread)
	{
		const DWORD WaitResult = WaitForSingleObject(ListenerThread, ListenerShutdownTimeoutMs);
		if (WaitResult != WAIT_OBJECT_0)
		{
			// Continuing module teardown would leave the listener with a dangling module
			// pointer. All of its blocking waits observe ListenerShutdownEvent, so reaching
			// this guard indicates a broken invariant rather than a recoverable timeout.
			UE_LOGF(LogLiveCoding, Fatal, "Timed out shutting down the Live Coding listener thread (result %u).", WaitResult);
		}
		CloseHandle(ListenerThread);
		ListenerThread = nullptr;
	}

	if (ListenerShutdownEvent)
	{
		CloseHandle(static_cast<HANDLE>(ListenerShutdownEvent));
		ListenerShutdownEvent = nullptr;
	}
	if (ListenerActivateEvent)
	{
		CloseHandle(static_cast<HANDLE>(ListenerActivateEvent));
		ListenerActivateEvent = nullptr;
	}

	StopTicking();
	FTSTicker::RemoveTicker(AutoStartPromptTickerHandle);
	AutoStartPromptTickerHandle.Reset();
	bEnableRequested = false;
	bEnabledForSession = false;
	if (Agent)
	{
		lpp::LppDestroySynchronizedAgent(Agent);
		delete Agent;
		Agent = nullptr;
	}

	if (LiveCodingMutex)
	{
		CloseHandle(LiveCodingMutex);
		LiveCodingMutex = nullptr;
	}
}

void FLiveCodingModule::EnableByDefault(bool bEnable)
{
	// Persist the choice in the settings like Live Coding 1, so that it survives a restart and drives automatic startup.
	ULiveCodingSettings* Settings = GetMutableDefault<ULiveCodingSettings>();
	if (Settings->bEnabled != bEnable)
	{
		Settings->bEnabled = bEnable;
		if (SettingsSection.IsValid())
		{
			SettingsSection->Save();
		}
	}
	EnableForSession(bEnable);
}

bool FLiveCodingModule::IsEnabledByDefault() const
{
	// A session started from the hot key or -LiveCoding counts as enabled, so callers such as the
	// level editor compile button do not fall back to Hot Reload while Live Coding is running.
	// Once the Agent is loaded it stays loaded, and Hot Reload cannot be used with it, so this stays
	// true after the session is disabled.
	return GetDefault<ULiveCodingSettings>()->bEnabled || IsEnabledForSession() || HasStarted();
}

void FLiveCodingModule::EnableForSession(bool bEnable)
{
	if (bEnable)
	{
		Activate(false, false);
	}
	else
	{
		bEnableRequested = false;
		bEnabledForSession = false;
		FailCompileRequest(TEXT("Live Coding was disabled while a compile request was pending."));
	}
}

bool FLiveCodingModule::IsEnabledForSession() const
{
	// EnableForSession() starts the Broker asynchronously. Callers such as RiderLink check this
	// right after EnableForSession(true) and only then call Compile(), so report an activation
	// that is still in flight as enabled. A failed activation clears it on the next Tick.
	if (bEnabledForSession)
	{
		return true;
	}
	return bEnableRequested && (bPendingBrokerActivation.Load() || bBrokerStartupInProgress.Load() || !BrokerActivationResults.IsEmpty());
}

const FText& FLiveCodingModule::GetEnableErrorText() const
{
	return EnableErrorText;
}

bool FLiveCodingModule::AutomaticallyCompileNewClasses() const
{
	return false;
}

bool FLiveCodingModule::CanEnableForSession() const
{
#if !IS_MONOLITHIC
	FModuleManager& ModuleManager = FModuleManager::Get();
	if(ModuleManager.HasAnyOverridenModuleFilename())
	{
		return false;
	}
#endif
	return true;
}

bool FLiveCodingModule::HasStarted() const
{
	return Agent != nullptr;
}

void FLiveCodingModule::ShowConsole()
{
	RunAfterAutoStartPrompt([](FLiveCodingModule& M)
	{
		M.Activate(false, true);
	});
}

void FLiveCodingModule::Compile()
{
	// This overload is what the editor's compile button calls, so it is treated as a user action.
	RunAfterAutoStartPrompt([](FLiveCodingModule& M)
	{
		M.Compile(ELiveCodingCompileFlags::None, nullptr);
	});
}

bool FLiveCodingModule::Compile(ELiveCodingCompileFlags CompileFlags, ELiveCodingCompileResult* Result)
{
	if (IsCompiling())
	{
		return ReturnCompileResult(ELiveCodingCompileResult::CompileStillActive, Result);
	}

	if (!Activate(true, false))
	{
		return ReturnCompileResult(ELiveCodingCompileResult::NotStarted, Result);
	}

	if (!EnumHasAnyFlags(CompileFlags, ELiveCodingCompileFlags::WaitForCompletion))
	{
		return ReturnCompileResult(ELiveCodingCompileResult::InProgress, Result);
	}

	while (IsCompiling())
	{
		// A synchronous request on the game thread must service the synchronized-agent
		// rendezvous itself because OnEndFrame cannot run until this call returns.
		if (IsInGameThread())
		{
			Tick();
		}
		FPlatformProcess::Sleep(0.01f);
	}

	return ReturnCompileResult(static_cast<ELiveCodingCompileResult>(GCompileResult.Load()), Result);
}

bool FLiveCodingModule::IsCompiling() const
{
	return GCompileActive.Load();
}

bool FLiveCodingModule::Activate(bool bRequestReload, bool bShowBroker)
{
	check(IsInGameThread());
	if (bShuttingDown.Load())
	{
		return false;
	}

	// Checked here so every route (enable, compile, hot key, startup) refuses, like Live Coding 1.
	if (!CanEnableForSession())
	{
		EnableErrorText = LOCTEXT("NoLiveCodingCompileAfterHotReload", "Live Coding cannot be enabled while hot-reloaded modules are active. Please close the editor and build from your IDE before restarting.");
		UE_LOGF(LogLiveCoding, Error, "%ls", *EnableErrorText.ToString());
		return false;
	}
	EnableErrorText = FText::GetEmpty();

	if (!ListenerThread)
	{
		StartListenerThread();
		if (!ListenerThread)
		{
			return false;
		}
	}

	// Checked before any request state is published, so activating a listener that already exited fails instead of leaving the request pending.
	if (WaitForSingleObject(static_cast<HANDLE>(ListenerThread), 0) == WAIT_OBJECT_0)
	{
		UE_LOGF(LogLiveCoding, Error, "The Live Coding listener thread is not running.");
		return false;
	}

	if (bRequestReload && !BeginCompileRequest())
	{
		return false;
	}

	bEnableRequested = true;
	bRetriedAgentCreation = false;

	if (bRequestReload)
	{
		bPendingReloadRequest = true;
	}
	if (bShowBroker)
	{
		bPendingShowBroker = true;
	}
	bPendingBrokerActivation = true;
	EnsureTicking();

	// The event is owned by this module and only closed at shutdown, so signaling it cannot fail.
	verify(SetEvent(static_cast<HANDLE>(ListenerActivateEvent)));

	OnActivatedDelegate.Broadcast();

	return true;
}

void FLiveCodingModule::RunAfterAutoStartPrompt(TUniqueFunction<void(FLiveCodingModule&)>&& Action)
{
	check(IsInGameThread());
	if (!ShouldShowAutoStartPrompt())
	{
		Action(*this);
		return;
	}

	// Shown from the core ticker, so the modal dialog never runs inside the caller. Live Coding is started after the
	// answer, so the Broker window does not take the focus from the dialog.
	AutoStartPromptTickerHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("LiveCodingAutoStartPrompt"), 0.0f, [this, Action = MoveTemp(Action)](float) mutable
	{
		// A modal dialog opened inside a game thread task blocks the task queue, and its modal loop cannot process that queue again.
		if (FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread))
		{
			return true;
		}

		AutoStartPromptTickerHandle.Reset();
		ShowAutoStartPrompt();
		Action(*this);
		return false;
	});
}

bool FLiveCodingModule::ShouldShowAutoStartPrompt()
{
#if WITH_EDITOR
	// Live Coding starts on first use, which makes the first compile of each session slower.
	// The first time a user starts it (hot key, compile button or console), offer to start it automatically with the editor instead.
	// Only asked for those user actions, so tools that compile or enable Live Coding through the API are never blocked by the modal dialog.
	if (bAutoStartPromptHandled)
	{
		return false;
	}
	bAutoStartPromptHandled = true;

	// Not asked when Activate() is going to refuse anyway.
	const ULiveCodingSettings* Settings = GetDefault<ULiveCodingSettings>();
	return GIsEditor && !IsRunningCommandlet() && !FApp::IsUnattended() && !UE::IsRunningUnattendedScript() && !GIsAutomationTesting && !Settings->bAutoStartPromptShown
		&& !(Settings->bEnabled && Settings->Startup != ELiveCodingStartupMode::Manual) && CanEnableForSession();
#else
	return false;
#endif
}

void FLiveCodingModule::ShowAutoStartPrompt()
{
#if WITH_EDITOR
	check(IsInGameThread());

	// FMessageDialog returns the default without asking in unattended runs, so do not record an answer then.
	if (FApp::IsUnattended() || UE::IsRunningUnattendedScript())
	{
		return;
	}

	// FMessageDialog is in Core, so the module needs no UI dependencies for it.
	const FText Title = LOCTEXT("AutoStartPromptTitle", "Start Live Coding Automatically?");
	const FText Message = LOCTEXT("AutoStartPromptMessage",
		"If you use Live Coding often, starting it with the editor makes your first compile faster. The console stays hidden until you compile.\n\n"
		"Start Live Coding automatically? You can change this in Editor Preferences > Live Coding.");
	const EAppReturnType::Type Answer = FMessageDialog::Open(EAppMsgType::YesNo, EAppReturnType::No, Message, Title);

	// Saved whatever the answer, so the prompt is only shown once.
	ULiveCodingSettings* MutableSettings = GetMutableDefault<ULiveCodingSettings>();
	MutableSettings->bAutoStartPromptShown = true;
	if (Answer == EAppReturnType::Yes)
	{
		MutableSettings->bEnabled = true;
		MutableSettings->Startup = ELiveCodingStartupMode::AutomaticButHidden;
	}
	if (SettingsSection.IsValid())
	{
		SettingsSection->Save();
	}
	else
	{
		MutableSettings->SaveConfig();
	}
#endif
}

void FLiveCodingModule::EnsureTicking()
{
	check(IsInGameThread());
	if (IsRunningCommandlet())
	{
		// Commandlets never broadcast OnEndFrame, but CommandletHelpers::TickEngine ticks the core ticker.
		if (!CoreTickerHandle.IsValid())
		{
			CoreTickerHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("LiveCoding"), 0.0f, [this](float)
			{
				Tick();
				return true;
			});
		}
	}
	else if (!EndFrameDelegateHandle.IsValid())
	{
		EndFrameDelegateHandle = FCoreDelegates::OnEndFrame.AddRaw(this, &FLiveCodingModule::Tick);
	}
}

void FLiveCodingModule::StopTicking()
{
	FCoreDelegates::OnEndFrame.Remove(EndFrameDelegateHandle);
	EndFrameDelegateHandle = {};
	FTSTicker::RemoveTicker(CoreTickerHandle);
	CoreTickerHandle.Reset();
}

void FLiveCodingModule::ProcessBrokerActivationResults()
{
	check(IsInGameThread());
	FBrokerActivationResult Result;
	while (BrokerActivationResults.Dequeue(Result))
	{
		if (Result.BrokerPid == 0)
		{
			// Agent creation failed and the Broker restarted for the retry did not start either
			if (bRetriedAgentCreation)
			{
				bEnabledForSession = false;
			}
			if (Result.bRequestReload)
			{
				FailCompileRequest(TEXT("The Live Coding Broker could not be started or did not become ready."));
			}
			continue;
		}

		LastSeenBrokerPid = Result.BrokerPid;
		bLastActivationShowedBroker = Result.bShowBroker;
		bEnabledForSession = bEnableRequested;
		if (Result.bRequestReload && GCompileActive.Load())
		{
			HotReloadRequested = true;
		}
		if (Result.bShowBroker)
		{
			EnumWindows(ShowBrokerWindow, static_cast<LPARAM>(Result.BrokerPid));
		}
	}
}

void FLiveCodingModule::FailCompileRequest(const TCHAR* Reason)
{
	if (!GCompileActive.Load())
	{
		return;
	}

	UE_LOGF(LogLiveCoding, Error, "%ls", Reason);
	HotReloadRequested = false;
	GCompileFailed = true;
	FinishCompileRequest();
}

void FLiveCodingModule::Tick()
{
	check(IsInGameThread());
	ProcessBrokerActivationResults();

	if (LastSeenBrokerPid == 0)
	{
		if (!bPendingBrokerActivation.Load() && !bBrokerStartupInProgress.Load() && BrokerActivationResults.IsEmpty())
		{
			StopTicking();
		}
		return;
	}

	if (!CreateAgent())
	{
		// The Broker shuts down after an idle delay. It can do so between StartBroker() and the Agent handshake,
		// in which case starting it again lets the handshake succeed.
		if (!bRetriedAgentCreation && WaitForSingleObject(static_cast<HANDLE>(ListenerThread), 0) == WAIT_TIMEOUT)
		{
			bRetriedAgentCreation = true;
			UE_LOGF(LogLiveCoding, Display, "Could not connect to the LiveCoding Broker, starting it again.");
			LastSeenBrokerPid = 0;
			bPendingReloadRequest = GCompileActive.Load();
			if (bLastActivationShowedBroker)
			{
				bPendingShowBroker = true;
			}
			bPendingBrokerActivation = true;
			verify(SetEvent(static_cast<HANDLE>(ListenerActivateEvent)));
			return;
		}

		bRetriedAgentCreation = false;
		bEnabledForSession = false;
		FailCompileRequest(TEXT("Failed to create the Live Coding agent."));
		StopTicking();
		return;
	}
	bRetriedAgentCreation = false;

	if (HotReloadRequested && Agent->IsReady())
	{
		HotReloadRequested = false;
		GScheduledReloadGeneration = GCompileGeneration.Load();
		Agent->ScheduleReload();
	}

	// listen to hot-reload and hot-restart requests
	if (Agent->WantsReload(lpp::LPP_RELOAD_OPTION_SYNCHRONIZE_WITH_RELOAD))
	{
		// WantsReload returns here immediately before patch installation. This is the same
		// lifetime used by LPP1: generated-code registration runs while the reload context is
		// active, followed by Unreal's reinstancing and cleanup on the game thread.
#if WITH_EDITOR
		FReload Reload(EActiveReloadType::LiveCoding, TEXT("LIVECODING"), *GLog);
		const bool bEnableReinstancing = GetDefault<ULiveCodingSettings>()->bEnableReinstancing;
		UE_LOGF(LogLiveCoding, Display, "Live Coding reinstancing is %ls.", bEnableReinstancing ? TEXT("enabled") : TEXT("disabled"));
		Reload.SetEnableReinstancing(bEnableReinstancing);
		Reload.SetSendReloadCompleteNotification(false);
#else
		FNullReload Reload;
#endif

		// PostPatchHook only fires for a patch to the LiveCoding module itself (see its comment),
		// so it never sees the modules Live Coding actually patches in practice. WantsReload()
		// returning true (with SYNCHRONIZE_WITH_RELOAD) for our tracked generation is itself the
		// reliable "a patch is about to apply" signal - set it before Reload() rather than after,
		// since GlobalHotReloadEndHook can fire FinishCompileRequest() as part of that same call,
		// racing (and reading stale GPatchApplied) if this were set afterward instead.
		if (GCompileActive.Load() && GScheduledReloadGeneration.Load() == GCompileGeneration.Load())
		{
			GPatchApplied = true;
			GCompileResult = static_cast<uint8>(ELiveCodingCompileResult::Success);
		}

		Agent->Reload(lpp::LPP_RELOAD_BEHAVIOUR_WAIT_UNTIL_CHANGES_ARE_APPLIED);
		const bool bHasReinstancingOccurred = CompleteReloadOnGameThread(Reload, OnPatchCompleteDelegate);

		if (bHasReinstancingOccurred)
		{
#if WITH_EDITOR
			if (bEnableReinstancing)
			{
				UE_LOGF(LogLiveCoding, Warning, "Live coding succeeded; data type changes may cause packaging to fail if assets reference the new or updated data types.");
			}
			else
			{
				UE_LOGF(LogLiveCoding, Warning, "Live coding succeeded, but data type changes with reinstancing disabled are unsupported and will likely cause a crash.");
			}
#else
			UE_LOGF(LogLiveCoding, Warning, "Live coding succeeded; data type changes may cause unexpected failures in builds without the editor.");
#endif
		}
	}

	if (Agent->WantsRestart())
	{
		// client code can do whatever it wants here, e.g. finish logging, abandon threads, etc.
		// ...
		Agent->Restart(lpp::LPP_RESTART_BEHAVIOUR_INSTANT_TERMINATION, 0u, nullptr);
	}
}

ILiveCodingModule::FOnPatchCompleteDelegate& FLiveCodingModule::GetOnPatchCompleteDelegate()
{
	return OnPatchCompleteDelegate;
}

ILiveCodingModule::FOnActivatedDelegate& FLiveCodingModule::GetOnActivatedDelegate()
{
	return OnActivatedDelegate;
}

ILiveCodingModule::FOnCompileFinishedDelegate& FLiveCodingModule::GetOnCompileFinishedDelegate()
{
	return OnCompileFinishedDelegate;
}

bool FLiveCodingModule::IsReadyForReload() const
{
	check(IsInGameThread());

	return Agent != nullptr && Agent->IsReady();
}

bool FLiveCodingModule::CreateAgent()
{
	if (Agent)
	{
		if (AgentBrokerPid == LastSeenBrokerPid)
		{
			return true;
		}

		lpp::LppDestroySynchronizedAgent(Agent);
		delete Agent;
		Agent = nullptr;
	}

	AgentBrokerPid = LastSeenBrokerPid;

	FString LivePlusPlusPath = FPaths::ConvertRelativePathToFull(FPaths::EngineDir() / TEXT("Binaries/") / FPlatformProcess::GetBinariesSubdirectory() / TEXT("LivePlusPlus"));
	TArray<FLiveCodingVfsEntry> VfsEntries = BuildVfsEntries();

	const FString SuperLuminalPath(TEXT("C:/Program Files/Superluminal/Performance/API"));
	if (FPaths::DirectoryExists(SuperLuminalPath))
	{
		AddVfsEntry(VfsEntries, { TEXT("Extra"), TEXT("Z:\\UEVFS\\SuperLuminal"), SuperLuminalPath }, false);
	}
	FString VfsPathsWithExtras = SerializeVfsEntries(VfsEntries);

	UE_LOGF(LogLiveCoding, Display, "Creating LiveCoding Agent.");

	using namespace lpp;
	LppLocalPreferences LocalPreferences = LppCreateDefaultLocalPreferences();

	LppProjectPreferences ProjectPreferences = LppCreateDefaultProjectPreferences();
	ProjectPreferences.compiler.removeShowIncludes = true;
	ProjectPreferences.compiler.removeSourceDependencies = true;
	ProjectPreferences.compiler.captureEnvironment = false; // We have no vcvarsXx in our toolchain dir
	ProjectPreferences.linker.captureEnvironment = false; // We have no vcvarsXx in our toolchain dir

	// LPP1 delegated compilation to UBT, which ran UHT before compiling a patch. LPP2
	// compiles directly, so use a conditional pre-build to regenerate .generated.h/.gen.cpp
	// files when an existing header changed. Ordinary edits to existing .cpp files remain
	// on Live++'s direct path and never start UBT. Adding or removing physical source files
	// requires a normal rebuild and restart. -SkipBuild performs target setup and code
	// generation without racing Live++ by compiling or linking the target.
	FString DotNetExecutablePath = FPaths::ConvertRelativePathToFull(FPaths::EngineDir() / TEXT("Binaries/ThirdParty/DotNet/10.0/win-x64/dotnet.exe"));
	FString UnrealBuildToolPath = FPaths::ConvertRelativePathToFull(FPaths::EngineDir() / TEXT("Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll"));
	FString UnrealBuildToolWorkingDirectory = FPaths::ConvertRelativePathToFull(FPaths::EngineDir() / TEXT("Source"));
	const TCHAR* TargetName = FPlatformMisc::GetUBTTargetName();
#if IS_MONOLITHIC
	if (const TCHAR* MonolithicTargetName = BuildSettings::GetLiveCodingTargetName())
	{
		TargetName = MonolithicTargetName;
	}
#endif
	// Live++ passes this string directly to CreateProcess as the complete command line.
	// Include dotnet.exe as argv[0] and UnrealBuildTool.dll as argv[1], otherwise the arguments shift and dotnet tries to run the target name.
	FString UnrealBuildToolCommandLine = FString::Printf(TEXT("\"%s\" \"%s\" %s %s %s -SkipBuild -NoHotReload -NoHotReloadFromIDE"),
		*DotNetExecutablePath, *UnrealBuildToolPath, TargetName, FPlatformMisc::GetUBTPlatform(), LexToString(FApp::GetBuildConfiguration()));
#ifdef BLANKPROGRAM_LIVE_CODING_SMOKE_TEST
	UnrealBuildToolCommandLine += TEXT(" -LiveCodingSmokeTest");
#endif
	const FString ProjectFile = NormalizeVfsFile(FPaths::GetProjectFilePath());
	if (!ProjectFile.IsEmpty())
	{
		UnrealBuildToolCommandLine += FString::Printf(TEXT(" -Project=\"%s\""), *ProjectFile);
	}
	FTCHARToUTF8 UnrealBuildToolCommandLineUtf8(*UnrealBuildToolCommandLine);
	if (FPaths::FileExists(DotNetExecutablePath) && FPaths::FileExists(UnrealBuildToolPath))
	{
		ProjectPreferences.hotReload.preBuild.executable = *DotNetExecutablePath;
		ProjectPreferences.hotReload.preBuild.workingDirectory = *UnrealBuildToolWorkingDirectory;
		ProjectPreferences.hotReload.preBuild.commandLineOptions = UnrealBuildToolCommandLineUtf8.Get();
		ProjectPreferences.hotReload.preBuild.isEnabled = true;
		UE_LOGF(LogLiveCoding, Display, "Live++ UHT pre-build: '%ls' %ls", *DotNetExecutablePath, *UnrealBuildToolCommandLine);
	}
	else
	{
		UE_LOGF(LogLiveCoding, Warning, "Live++ cannot regenerate reflected code because bundled .NET ('%ls') or UnrealBuildTool ('%ls') was not found.", *DotNetExecutablePath, *UnrealBuildToolPath);
	}

	// Unreal starts and synchronizes the Broker above, and all Epic binaries share one directory.
	// Do not let the Bridge also try the product's default ../../Broker layout.
	ProjectPreferences.general.spawnBrokerForLocalConnection = false;

	// Unreal Windows targets use RAD Linker. Unlike link.exe, RAD Linker's PDB does not contain
	// the synthetic "* Linker *" module from which Live++ normally recovers the linker path.
	// Supply the same linker explicitly so both the main module and generated patches use it.
	FString RadLinkerPath = FPaths::ConvertRelativePathToFull(FPaths::EngineDir() / TEXT("Extras/rad/Binaries/Win64/radlink.exe"));
	FString RadLinkerWorkingDirectory = FPaths::ConvertRelativePathToFull(FPaths::RootDir());
	FString RadLinkerCommandLine = BuildRadLinkerCommandLine(VfsEntries);
	FTCHARToUTF8 RadLinkerCommandLineUtf8(*RadLinkerCommandLine);
	if (FPaths::FileExists(RadLinkerPath))
	{
		ProjectPreferences.linker.overrideLocation = *RadLinkerPath;
		ProjectPreferences.linker.workingDirectory = *RadLinkerWorkingDirectory;
		ProjectPreferences.linker.commandLineOptions = RadLinkerCommandLineUtf8.Get();
		ProjectPreferences.linker.isOverridden = true;
		ProjectPreferences.linker.useOverrideAsFallback = false;
	}
	ProjectPreferences.exceptionHandler.isEnabled = false;
	ProjectPreferences.vfs.entries = *VfsPathsWithExtras;

	// Serializes the handshake on the same mutex as StartBrokerSerialized(), since concurrent processes racing into it can otherwise wedge indefinitely.
	HANDLE AgentStartupMutex = CreateMutexW(nullptr, false, L"Global\\LiveCodingHotKeyMutex");
	if (!AgentStartupMutex)
	{
		UE_LOGF(LogLiveCoding, Error, "CreateMutexW failed while serializing LiveCoding Agent startup (error %u).", GetLastError());
		return false;
	}
	ON_SCOPE_EXIT { CloseHandle(AgentStartupMutex); };

	const HANDLE AgentStartupWaitHandles[] = { static_cast<HANDLE>(ListenerShutdownEvent), AgentStartupMutex };
	const DWORD AgentStartupWaitResult = WaitForMultipleObjects(UE_ARRAY_COUNT(AgentStartupWaitHandles), AgentStartupWaitHandles, false, BrokerStartupTimeoutMs);
	if (AgentStartupWaitResult == WAIT_OBJECT_0)
	{
		return false;
	}
	if (AgentStartupWaitResult != WAIT_OBJECT_0 + 1 && AgentStartupWaitResult != WAIT_ABANDONED_0 + 1)
	{
		UE_LOGF(LogLiveCoding, Error, "Failed to acquire the LiveCoding Agent startup mutex (result %u).", AgentStartupWaitResult);
		return false;
	}
	ON_SCOPE_EXIT { ReleaseMutex(AgentStartupMutex); };

	Agent = new LppSynchronizedAgent(LppCreateSynchronizedAgentWithPreferences(&LocalPreferences, *LivePlusPlusPath, &ProjectPreferences));

	if (!LppIsValidSynchronizedAgent(Agent))
	{
		delete Agent;
		Agent = nullptr;
		return false;
	}

	if (!CreateLiveCodingMutex())
	{
		LppDestroySynchronizedAgent(Agent);
		delete Agent;
		Agent = nullptr;
		return false;
	}

#if IS_MONOLITHIC
	Agent->EnableModule(FPlatformProcess::ExecutablePath(), lpp::LPP_MODULES_OPTION_ALL_IMPORT_MODULES, nullptr, ShouldEnableLiveCodingModule);
#else
	// Enable all prior modules.
	TArray<FModuleStatus> ModuleStatuses;
	TArray<const TCHAR*> ModuleNames;

	FModuleManager::Get().QueryModules(ModuleStatuses);
	ModuleNames.Reserve(ModuleStatuses.Num());

	for (const FModuleStatus& ModuleStatus : ModuleStatuses)
	{
		if (ModuleStatus.bIsLoaded)
		{
			ModuleNames.Add(*ModuleStatus.FilePath);
		}
	}
	
	Agent->EnableModules(ModuleNames.GetData(), ModuleNames.Num(), lpp::LPP_MODULES_OPTION_ALL_IMPORT_MODULES, nullptr, ShouldEnableLiveCodingModule);
	Agent->EnableAutomaticHandlingOfDynamicallyLoadedModules(nullptr, ShouldEnableLiveCodingModule);
#endif

	return true;
}

bool FLiveCodingModule::CreateLiveCodingMutex()
{
	if (LiveCodingMutex)
	{
		return true;
	}

	const FString ExecutablePath = FPaths::ConvertRelativePathToFull(FPlatformProcess::ExecutablePath());
	FString MutexName = TEXT("Global\\LiveCoding_");
	MutexName.Reserve(MutexName.Len() + ExecutablePath.Len());
	for (TCHAR Character : ExecutablePath)
	{
		MutexName.AppendChar((Character == '/' || Character == '\\' || Character == ':') ? TCHAR('+') : Character);
	}

	LiveCodingMutex = CreateMutexW(nullptr, false, *MutexName);
	if (!LiveCodingMutex)
	{
		UE_LOGF(LogLiveCoding, Error, "Unable to create Live Coding build guard mutex '%ls' (error %u).", *MutexName, GetLastError());
		return false;
	}

	UE_LOGF(LogLiveCoding, Display, "Created Live Coding build guard mutex '%ls'.", *MutexName);
	return true;
}

#undef LOCTEXT_NAMESPACE

#endif // LC_VERSION == 2
