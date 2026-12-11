// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "D3D12ExplicitPSDB.h"

#if D3D12RHI_USE_EXPLICIT_PSDBS

#include "D3D12RHIPrivate.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "ShaderCodeArchive.h"
#include "Tasks/Task.h"

static TAutoConsoleVariable<bool> CVarD3D12LibraryPSDBs(
	TEXT("r.D3D12.LibraryPSDBs"),
	true,
	TEXT("Request an explicit PSDB per shader library from the precompiled shader cache provider when the library ")
	TEXT("opens. Read when a library opens."),
	ECVF_ReadOnly);

static std::atomic<bool> GAllowES31ExplicitPSDB{ true };

static TAutoConsoleVariable<bool> CVarD3D12PSDBAllowES31(
	TEXT("r.D3D12.PSDB.AllowES31"),
	true,
	TEXT("Allow explicit PSDB lookups for PC ES3.1 shaders (SP_PCD3D_ES3_1 and SP_PCD3D_ES3_1_DXC). ")
	TEXT("Set to 0 to skip explicit PSDB lookups for ES3.1 compute shaders, partial collections, and graphics PSOs ")
	TEXT("with any bound ES3.1 stage while keeping SM6 PSDB lookups active."),
#if !NO_CVARS
	FConsoleVariableDelegate::CreateStatic([](IConsoleVariable* Var)
	{
		GAllowES31ExplicitPSDB.store(Var->GetBool(), std::memory_order_relaxed);
	}),
#endif
	ECVF_Default);

#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<FString> CVarD3D12LibraryPSDBsLocalDir(
	TEXT("r.D3D12.LibraryPSDBs.LocalDir"),
	TEXT(""),
	TEXT("Test only: serve library PSDBs from <dir>/<Library>.psdb and use <dir>/default.psdb as the default PSDB. ")
	TEXT("Replaces any precompiled shader cache provider. The driver rejects PSDBs without the D3D12 application ")
	TEXT("identity, so the project must still set it. default.psdb is set first, so a default PSDB set later is ")
	TEXT("rejected (one per session). Read at RHI creation."),
	ECVF_ReadOnly);
#endif

TRefCountPtr<ID3D12ShaderCacheSession1> CreateExplicitPSDBSession(ID3D12Device16* Device, const FString& PSDBPath, FString& OutError)
{
	const FString FullPath = FPaths::ConvertRelativePathToFull(PSDBPath);
	const int64 FileSize = IFileManager::Get().FileSize(*FullPath);
	if (FileSize <= 0)
	{
		OutError = FString::Printf(TEXT("'%s' is missing or empty"), *FullPath);
		return nullptr;
	}

	D3D12_CACHE_FILE_DESC FileDesc = {};
	FileDesc.Types = D3D12_CACHE_VALUE_TYPE_FLAGS_OBJECT_CODE | D3D12_CACHE_VALUE_TYPE_FLAGS_METADATA;
	FileDesc.MaximumSizeBytes = static_cast<UINT64>(FileSize);
	FileDesc.pPath = *FullPath;

	D3D12_SHADER_CACHE_SESSION_DESC1 SessionDesc = {};
	SessionDesc.Mode = D3D12_SHADER_CACHE_MODE_FILE;
	SessionDesc.File.pDescs = &FileDesc;
	SessionDesc.File.NumDescs = 1;
	SessionDesc.File.Flags = D3D12_SHADER_CACHE_SESSION_FILE_FLAG_READ_ONLY | D3D12_SHADER_CACHE_SESSION_FILE_FLAG_OPEN_EXISTING_ONLY;

	TRefCountPtr<ID3D12ShaderCacheSession1> Session;
	const HRESULT Result = Device->CreateShaderCacheSession1(&SessionDesc, IID_PPV_ARGS(Session.GetInitReference()));
	if (FAILED(Result))
	{
		OutError = FString::Printf(TEXT("'%s': CreateShaderCacheSession1 failed (hr=0x%08X)"), *FullPath, static_cast<uint32>(Result));
		return nullptr;
	}

	return Session;
}

FPrecompiledShaderCacheKey FD3D12ExplicitPSDB::MakeKey() const
{
	FPrecompiledShaderCacheKey Key;
	Key.LibraryName = LibraryName;
	Key.Platform = Platform;
	return Key;
}

void FD3D12ExplicitPSDB::NoteUseWithoutSession() const
{
	if (bUseReported.load(std::memory_order_relaxed) || bUseReported.exchange(true, std::memory_order_relaxed))
	{
		return;
	}

	// Also reported once the library is answered without a PSDB; the provider ignores it then.
	if (IPrecompiledShaderCacheProvider* const Provider = UE::PrecompiledShaderCache::GetProvider())
	{
		Provider->OnPrecompiledShaderCacheUsed(MakeKey());
	}
}

FD3D12ExplicitPSDBRegistry::FD3D12ExplicitPSDBRegistry(ID3D12Device16* InDevice)
	: Device(InDevice)
{
}

TRefCountPtr<FD3D12ExplicitPSDB> FD3D12ExplicitPSDBRegistry::FindOrRequest(const FPrecompiledShaderCacheKey& Key)
{
	if (!CVarD3D12LibraryPSDBs.GetValueOnAnyThread())
	{
		return nullptr;
	}

	IPrecompiledShaderCacheProvider* const Provider = UE::PrecompiledShaderCache::GetProvider();
	if (Provider == nullptr)
	{
		return nullptr;
	}

	// A library can be split over several IoStore containers (one archive each, different content), but it has one
	// PSDB compiled from all of them: key by name.
	const FString MapKey = FString::Printf(TEXT("%s|%d"), *Key.LibraryName, static_cast<int32>(Key.Platform));

	TRefCountPtr<FD3D12ExplicitPSDB> PSDB;
	{
		UE::TScopeLock Lock(Mutex);
		if (bShutdown)
		{
			return nullptr;
		}

		if (const TRefCountPtr<FD3D12ExplicitPSDB>* Existing = PSDBs.Find(MapKey))
		{
			return *Existing;
		}

		PSDB = new FD3D12ExplicitPSDB(Key.LibraryName, Key.Platform);
		PSDB->RequestStartSeconds = FPlatformTime::Seconds();
		PSDBs.Add(MapKey, PSDB);
	}

	// Outside the lock: the provider may answer inline. The callback keeps the registry alive, so a result after
	// Shutdown is harmless.
	TRefCountPtr<FD3D12ExplicitPSDBRegistry> Self(this);
	Provider->RequestPrecompiledShaderCache(Key,
		[Self, PSDB](const FPrecompiledShaderCacheResult& Result)
		{
			Self->OnResult(PSDB, Result);
		});

	return PSDB;
}

void FD3D12ExplicitPSDBRegistry::OnResult(const TRefCountPtr<FD3D12ExplicitPSDB>& PSDB, const FPrecompiledShaderCacheResult& Result)
{
	if (Result.Status == EPrecompiledShaderCacheStatus::Ready)
	{
		// Never open on the caller's thread: it can be a library open, a download callback or the game thread. Added
		// under the lock, so Shutdown either waits on the task or it is not launched; gated until the lock is released,
		// since without worker threads (-nothreading) a task runs inline when it becomes ready and OpenSession locks.
		UE::Tasks::FTaskEvent Gate(UE_SOURCE_LOCATION);
		{
			UE::TScopeLock Lock(Mutex);
			PSDB->bResolved = true;
			PSDB->Status = Result.Status;
			if (!bShutdown)
			{
				TRefCountPtr<FD3D12ExplicitPSDBRegistry> Self(this);
				OpenTasks.RemoveAll([](const UE::Tasks::FTask& OpenTask)
				{
					return OpenTask.IsCompleted();
				});
				OpenTasks.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION,
					[Self, PSDB, Path = Result.Path, ArtifactId = Result.ArtifactId]()
					{
						Self->OpenSession(PSDB, Path, ArtifactId);
					},
					UE::Tasks::Prerequisites(Gate),
					LowLevelTasks::ETaskPriority::BackgroundNormal));
			}
		}
		Gate.Trigger();
		return;
	}

	{
		UE::TScopeLock Lock(Mutex);
		PSDB->bResolved = true;
		PSDB->Status = Result.Status;
		if (bShutdown)
		{
			return;
		}
	}

	UE_LOGF(LogD3D12RHI, Log, "Explicit PSDB for library '%ls': %ls, its shaders use the default PSDB",
		*PSDB->GetLibraryName(), LexToString(Result.Status));
}

void FD3D12ExplicitPSDBRegistry::OpenSession(const TRefCountPtr<FD3D12ExplicitPSDB>& PSDB, const FString& Path, const FString& ArtifactId)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(D3D12::OpenLibraryExplicitPSDB);

	FString Error;
	TRefCountPtr<ID3D12ShaderCacheSession1> Session = CreateExplicitPSDBSession(Device, Path, Error);

	bool bPublished = false;
	bool bRejected = false;
	{
		UE::TScopeLock Lock(Mutex);
		if (!Session.IsValid())
		{
			PSDB->bOpenFailed = true;
			bRejected = !bShutdown;
		}
		else if (!bShutdown)
		{
			PSDB->SessionOwner = MoveTemp(Session);
			PSDB->Session.store(PSDB->SessionOwner.GetReference(), std::memory_order_release);
			bPublished = true;
		}
	}

	if (bPublished)
	{
		UE_LOGF(LogD3D12RHI, Display, "Explicit PSDB for library '%ls' set: %ls '%ls' (%.2f s after the library opened)",
			*PSDB->GetLibraryName(), *ArtifactId, *Path, FPlatformTime::Seconds() - PSDB->RequestStartSeconds);
	}
	else if (!Error.IsEmpty())
	{
		UE_LOGF(LogD3D12RHI, Warning, "Explicit PSDB for library '%ls' ignored: %ls", *PSDB->GetLibraryName(), *Error);
	}

	// Not after Shutdown: the provider only has to outlive the RHI, and Shutdown waits on this task.
	if (bRejected)
	{
		if (IPrecompiledShaderCacheProvider* const Provider = UE::PrecompiledShaderCache::GetProvider())
		{
			Provider->OnPrecompiledShaderCacheRejected(PSDB->MakeKey(), ArtifactId);
		}
	}
}

void FD3D12ExplicitPSDBRegistry::Shutdown()
{
	TArray<UE::Tasks::FTask> Tasks;
	{
		UE::TScopeLock Lock(Mutex);
		bShutdown = true;
		Tasks = MoveTemp(OpenTasks);
	}

	// An open in flight finishes its driver call but does not publish once bShutdown is set. Waiting on its task runs
	// it here when no worker has picked it up yet.
	UE::Tasks::Wait(Tasks);

	DumpUsage(*GLog);

	// Shaders can still reference their PSDB, but no object is created anymore: drop the sessions before the device
	UE::TScopeLock Lock(Mutex);
	for (const TPair<FString, TRefCountPtr<FD3D12ExplicitPSDB>>& Pair : PSDBs)
	{
		Pair.Value->Session.store(nullptr, std::memory_order_release);
		Pair.Value->SessionOwner.SafeRelease();
	}
	PSDBs.Empty();
	Device.SafeRelease();
}

void FD3D12ExplicitPSDBRegistry::DumpUsage(FOutputDevice& Ar)
{
	UE::TScopeLock Lock(Mutex);
	Ar.Logf(TEXT("Library PSDB usage: %d libraries opened (compute PSOs and partial program collections created with the library / default or no session)"), PSDBs.Num());
	for (const TPair<FString, TRefCountPtr<FD3D12ExplicitPSDB>>& Pair : PSDBs)
	{
		const FD3D12ExplicitPSDB& PSDB = *Pair.Value;
		const TCHAR* State = TEXT("Pending");
		if (PSDB.GetSession() != nullptr)
		{
			State = TEXT("Open");
		}
		else if (PSDB.bResolved)
		{
			State = PSDB.Status != EPrecompiledShaderCacheStatus::Ready ? LexToString(PSDB.Status) : (PSDB.bOpenFailed ? TEXT("OpenFailed") : TEXT("Opening"));
		}
		const FString Name = FString::Printf(TEXT("%s [%s]"), *PSDB.LibraryName, *LexToString(PSDB.Platform));
		Ar.Logf(TEXT("  %-48s %-12s library session %7u  default session %7u"), *Name, State,
			PSDB.NumLibrarySessionUses.load(std::memory_order_relaxed), PSDB.NumDefaultSessionUses.load(std::memory_order_relaxed));
	}
}

static FAutoConsoleCommandWithOutputDevice CmdD3D12LibraryPSDBsDump(
	TEXT("r.D3D12.LibraryPSDBs.Dump"),
	TEXT("Log per shader library: PSDB state, and compute PSOs / partial program collections created with the library ")
	TEXT("or the default PSDB session. Also logged at RHI shutdown."),
	FConsoleCommandWithOutputDeviceDelegate::CreateStatic([](FOutputDevice& Ar)
	{
		FD3D12DynamicRHI* const RHI = FD3D12DynamicRHI::GetD3DRHI();
		if (FD3D12ExplicitPSDBRegistry* const Registry = RHI ? RHI->GetAdapter().GetExplicitPSDBRegistry() : nullptr)
		{
			Registry->DumpUsage(Ar);
		}
	}));

/** IoStore shader archive whose shaders carry the library's explicit PSDB. */
class FD3D12ShaderCodeArchive final : public FIoStoreShaderCodeArchive
{
public:
	FD3D12ShaderCodeArchive(EShaderPlatform InPlatform, const FString& InLibraryName, FIoDispatcher& InIoDispatcher)
		: FIoStoreShaderCodeArchive(InPlatform, InLibraryName, InIoDispatcher)
	{
	}

	virtual TRefCountPtr<FRHIPrecompiledShaderCache> GetPrecompiledShaderCache() const override
	{
		return TRefCountPtr<FRHIPrecompiledShaderCache>(ExplicitPSDB.GetReference());
	}

protected:
	virtual void OnCreated(bool bIsFallbackArchive) override
	{
		// A fallback twin holds other shaders than the library its PSDB was compiled from. Empty libraries (chunks
		// without shaders) are discarded right after creation. PSDBs are only compiled from SM6 libraries; the
		// lower feature level libraries opened next to them (e.g. PCD3D_ES3_1 for the mobile renderer switch) share
		// their names.
		if (bIsFallbackArchive || GetNumShaders() == 0 || !IsFeatureLevelSupported(GetPlatform(), ERHIFeatureLevel::SM6))
		{
			return;
		}

		FD3D12DynamicRHI* const RHI = FD3D12DynamicRHI::GetD3DRHI();
		FD3D12ExplicitPSDBRegistry* const Registry = RHI ? RHI->GetAdapter().GetExplicitPSDBRegistry() : nullptr;
		if (Registry == nullptr)
		{
			return;
		}

		FPrecompiledShaderCacheKey Key;
		Key.LibraryName = GetName();
		Key.Platform = GetPlatform();
		ExplicitPSDB = Registry->FindOrRequest(Key);
	}

private:
	TRefCountPtr<FD3D12ExplicitPSDB> ExplicitPSDB;
};

#if !UE_BUILD_SHIPPING
/** Test provider: the PSDBs of a local directory, answered inline. Checks the file in the request, which the
 *  provider contract does not allow; acceptable for a test path. */
class FD3D12LocalPSDBProvider final : public IPrecompiledShaderCacheProvider
{
public:
	explicit FD3D12LocalPSDBProvider(const FString& InDirectory)
		: Directory(InDirectory)
	{
	}

	virtual void RequestPrecompiledShaderCache(const FPrecompiledShaderCacheKey& Key, FOnPrecompiledShaderCacheResult&& OnResult) override
	{
		// The local PSDBs are compiled for the main platform; secondary libraries (e.g. PCD3D_ES3_1 for the mobile
		// renderer switch) share the library names but not the shaders.
		FPrecompiledShaderCacheResult Result;
		Result.Path = FPaths::Combine(Directory, Key.LibraryName + TEXT(".psdb"));
		if (Key.Platform == GMaxRHIShaderPlatform && IFileManager::Get().FileSize(*Result.Path) > 0)
		{
			Result.Status = EPrecompiledShaderCacheStatus::Ready;
			Result.ArtifactId = TEXT("local");
		}
		else
		{
			Result.Status = EPrecompiledShaderCacheStatus::NotPublished;
			Result.Path.Reset();
		}
		OnResult(Result);
	}

private:
	FString Directory;
};
#endif // !UE_BUILD_SHIPPING

void InitializeLocalExplicitPSDBs(FD3D12Adapter& Adapter)
{
#if !UE_BUILD_SHIPPING
	const FString Directory = CVarD3D12LibraryPSDBsLocalDir.GetValueOnAnyThread();
	if (Directory.IsEmpty() || Adapter.GetExplicitPSDBRegistry() == nullptr)
	{
		return;
	}

	if (UE::PrecompiledShaderCache::GetProvider() != nullptr)
	{
		UE_LOGF(LogD3D12RHI, Warning, "r.D3D12.LibraryPSDBs.LocalDir replaces the registered precompiled shader cache provider");
	}

	// Never destroyed: the provider must outlive the RHI
	static FD3D12LocalPSDBProvider* LocalProvider = new FD3D12LocalPSDBProvider(FPaths::ConvertRelativePathToFull(Directory));
	UE::PrecompiledShaderCache::SetProvider(LocalProvider);
	UE_LOGF(LogD3D12RHI, Display, "Library PSDBs served from local directory '%ls'", *Directory);

	const FString DefaultPath = FPaths::Combine(Directory, TEXT("default.psdb"));
	if (IFileManager::Get().FileSize(*DefaultPath) > 0)
	{
		Adapter.SetExplicitPSDB(DefaultPath);
	}
#endif // !UE_BUILD_SHIPPING
}

void RegisterD3D12ShaderCodeArchiveFactory(bool bRegister)
{
	check(IsInGameThread());
	if (bRegister)
	{
		// Sync any INI or command-line value applied before this module loaded and attached the OnChanged callback.
		GAllowES31ExplicitPSDB.store(CVarD3D12PSDBAllowES31.GetValueOnGameThread(), std::memory_order_relaxed);
		FIoStoreShaderCodeArchive::RegisterIoStoreShaderCodeArchiveFactory(
			[](EShaderPlatform InPlatform, const FString& InLibraryName, FIoDispatcher& InIoDispatcher) -> FIoStoreShaderCodeArchive*
			{
				return new FD3D12ShaderCodeArchive(InPlatform, InLibraryName, InIoDispatcher);
			});
	}
	else
	{
		FIoStoreShaderCodeArchive::RegisterIoStoreShaderCodeArchiveFactory(nullptr);
	}
}

bool IsExplicitPSDBAllowedForES31()
{
	return GAllowES31ExplicitPSDB.load(std::memory_order_relaxed);
}

ID3D12ShaderCacheSession1* GetExplicitPSDBSessionForShader(const FD3D12Adapter& Adapter, const FD3D12ShaderData* Shader)
{
	if (Shader != nullptr && Shader->IsES31() && !IsExplicitPSDBAllowedForES31())
	{
		return nullptr;
	}

	// Only D3D12 archives hand out caches, so a shader's cache is always an FD3D12ExplicitPSDB
	if (Shader != nullptr && Shader->PrecompiledShaderCache.IsValid())
	{
		const FD3D12ExplicitPSDB* const PSDB = static_cast<const FD3D12ExplicitPSDB*>(Shader->PrecompiledShaderCache.GetReference());
		if (ID3D12ShaderCacheSession1* const Session = PSDB->GetSession())
		{
			return Session;
		}
		PSDB->NoteUseWithoutSession();
	}

	return Adapter.GetExplicitPSDBSession();
}

ID3D12ShaderCacheSession1* GetDefaultExplicitPSDBSession(const FD3D12Adapter& Adapter, bool bUsesES31Shaders)
{
	if (bUsesES31Shaders && !IsExplicitPSDBAllowedForES31())
	{
		return nullptr;
	}

	return Adapter.GetExplicitPSDBSession();
}

void NoteExplicitPSDBUse(const FD3D12ShaderData* Shader, const ID3D12ShaderCacheSession1* Session)
{
	if (Shader != nullptr && Shader->PrecompiledShaderCache.IsValid())
	{
		const FD3D12ExplicitPSDB* const PSDB = static_cast<const FD3D12ExplicitPSDB*>(Shader->PrecompiledShaderCache.GetReference());
		PSDB->NoteSessionUse(Session != nullptr && Session == PSDB->GetSession());
	}
}

#endif // D3D12RHI_USE_EXPLICIT_PSDBS
