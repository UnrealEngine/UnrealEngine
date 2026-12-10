// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Define INITGUID before any include that could pull in <d3dshadercacheregistration.h> so that
// DEFINE_GUID(CLSID_D3DShaderCacheInstallerFactory, ...) emits a *definition* in this TU. We are
// the canonical owner of that symbol for the engine. <d3dshadercacheregistration.h> below is
// #pragma once -- so a later <initguid.h> in this same TU would be too late.
#define INITGUID

#include "ASDPSDBRegistration.h"

#include "ASDCoreLog.h"
#include "ASDUtils.h"
#include "ASDPSDBDownload.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"

#include "Windows/AllowWindowsPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include <initguid.h>
#include <combaseapi.h>
#include <d3d12.h>
#include <d3dshadercacheregistration.h>
THIRD_PARTY_INCLUDES_END
#include "Windows/HideWindowsPlatformTypes.h"

// After the Windows block: COMPointer.h includes <Unknwn.h> directly, which would otherwise pull in
// windows.h unwrapped and leak the MemoryBarrier macro into later engine headers.
#include "Microsoft/COMPointer.h"

namespace ASDCore
{

// Default + only installer client used by FShaderCacheRegistration. Implements the SDK's
// ID3DShaderCacheInstallerClient directly (the SDK treats it as a plain callback, no IUnknown).
//
// HandleDriverUpdate fires on a D3D runtime worker thread. The Owner pointer and Owner->Installer
// are written on the game thread during Initialize/Shutdown; see THREADING note on
// FShaderCacheRegistration::OnDriverUpdate.
class FShaderCacheInstallerClient : public ID3DShaderCacheInstallerClient
{
public:
	FShaderCacheInstallerClient(const FString& InInstallerName, FShaderCacheRegistration* InOwner)
		: InstallerName(InInstallerName)
		, Owner(InOwner)
	{}

	virtual ~FShaderCacheInstallerClient() = default;

	virtual HRESULT STDMETHODCALLTYPE GetInstallerName(SIZE_T* pNameLength, wchar_t* pName) override
	{
		if (!pNameLength)
		{
			return E_POINTER;
		}
		const SIZE_T RequiredLength = InstallerName.Len() + 1;
		if (!pName)
		{
			*pNameLength = RequiredLength;
			return S_OK;
		}
		if (*pNameLength < RequiredLength)
		{
			*pNameLength = RequiredLength;
			return S_FALSE;
		}
		FCString::Strncpy(pName, *InstallerName, *pNameLength);
		*pNameLength = RequiredLength;
		return S_OK;
	}

	virtual D3D_SHADER_CACHE_APP_REGISTRATION_SCOPE STDMETHODCALLTYPE GetInstallerScope() override
	{
		return D3D_SHADER_CACHE_APP_REGISTRATION_SCOPE_USER;
	}

	// NOTE on Shutdown race: this runs on a D3D runtime worker thread. The SDK does not
	// document whether Installer->Release() in Shutdown() drains in-flight callbacks, so a
	// theoretical UAF window exists where Shutdown destroys OwnedClient while a worker is
	// mid-HandleDriverUpdate. Accepted for now -- driver updates during shutdown are
	// vanishingly rare in practice. Revisit if observed, or if Microsoft publishes a drain
	// contract.
	virtual HRESULT STDMETHODCALLTYPE HandleDriverUpdate(ID3DShaderCacheInstaller* pInstaller) override
	{
		UE_LOGF(LogASDCore, Display, "Driver update notification received");
		if (!Owner)
		{
			return S_OK;
		}
		if (pInstaller != Owner->Installer)
		{
			UE_LOGF(LogASDCore, Warning,
				"Driver-update callback for unexpected installer (got %p, owner has %p) -- suppressing broadcast",
				pInstaller, Owner->Installer);
			return S_OK;
		}
		Owner->OnDriverUpdate.Broadcast();
		return S_OK;
	}

private:
	FString                   InstallerName;
	FShaderCacheRegistration* Owner;
};

FShaderCacheRegistration::FShaderCacheRegistration() = default;

FShaderCacheRegistration::~FShaderCacheRegistration()
{
	Shutdown();
}

bool FShaderCacheRegistration::IsInitialized() const
{
	return Installer != nullptr;
}

bool FShaderCacheRegistration::Initialize(const FString& InInstallerName)
{
	if (IsInitialized())
	{
		UE_LOGF(LogASDCore, Warning, "Initialize called on already-initialized registration; ignoring");
		return true;
	}

	// COM init: try to bring COM up unconditionally. If the caller (e.g. D3D12 RHI / AGS) has
	// already initialized COM on this thread with a different apartment model, we get
	// RPC_E_CHANGED_MODE -- non-fatal, we just don't CoUninitialize on exit. Otherwise we own
	// the init and must release it in Shutdown.
	HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	if (hr == RPC_E_CHANGED_MODE)
	{
		UE_LOGF(LogASDCore, Verbose, "COM already initialized with different apartment model (RPC_E_CHANGED_MODE) -- continuing");
	}
	else if (FAILED(hr))
	{
		UE_LOGF(LogASDCore, Error, "Failed to initialize COM: 0x%08X", hr);
		return false;
	}
	else
	{
		bCOMInitialized = true;
	}

	// Default installer client (always); routes driver-update -> OnDriverUpdate multicast.
	OwnedClient = MakeUnique<FShaderCacheInstallerClient>(InInstallerName, this);
	InstallerName = InInstallerName;

	// Resolve D3D12GetInterface dynamically from the loaded d3d12.dll.The AgilitySDK runtime
	// is loaded behind d3d12.dll via D3D12SDKVersion/D3D12SDKPath redirection, so this entry
	// point reaches the AgilitySDK's D3D12Core.dll at runtime.
	void* D3D12DllHandle = FPlatformProcess::GetDllHandle(TEXT("d3d12.dll"));
	if (!D3D12DllHandle)
	{
		UE_LOGF(LogASDCore, Error, "Failed to get handle to d3d12.dll");
		Shutdown();
		return false;
	}

	typedef HRESULT(WINAPI* FD3D12GetInterface)(REFCLSID, REFIID, void**);
	FD3D12GetInterface D3D12GetInterfaceFnPtr = reinterpret_cast<FD3D12GetInterface>(FPlatformProcess::GetDllExport(D3D12DllHandle, TEXT("D3D12GetInterface")));
	if (!D3D12GetInterfaceFnPtr)
	{
		UE_LOGF(LogASDCore, Error, "D3D12GetInterface not found in d3d12.dll");
		Shutdown();
		return false;
	}

	hr = D3D12GetInterfaceFnPtr(CLSID_D3DShaderCacheInstallerFactory, IID_PPV_ARGS(&Factory));
	if (FAILED(hr) || !Factory)
	{
		UE_LOGF(LogASDCore, Error, "Failed to get D3DShaderCacheInstallerFactory: 0x%08X", hr);
		Shutdown();
		return false;
	}

	hr = Factory->CreateInstaller(OwnedClient.Get(), IID_PPV_ARGS(&Installer));
	if (FAILED(hr) || !Installer)
	{
		UE_LOGF(LogASDCore, Error, "Failed to create shader cache installer: 0x%08X", hr);
		Shutdown();
		return false;
	}

	UE_LOGF(LogASDCore, Display, "Shader cache installer initialized");


	return true;
}

void FShaderCacheRegistration::Shutdown()
{
	if (Application) { Application->Release(); Application = nullptr; }
	if (Installer)   { Installer->Release();   Installer   = nullptr; }
	if (Factory)     { Factory->Release();     Factory     = nullptr; }
	// See HandleDriverUpdate for the worker-thread race window we accept here.
	OwnedClient.Reset();
	InstallerName.Reset();
	if (bCOMInitialized)
	{
		CoUninitialize();
		bCOMInitialized = false;
	}
}

bool FShaderCacheRegistration::RegisterApplication(const FApplicationDesc& Desc)
{
	if (!Installer || Desc.AppName.IsEmpty())
	{
		return false;
	}

	// Clean up this installer's prior registrations for this AppName (e.g. an install at another
	// exe path) before re-registering. Not fatal: a stale entry that could not be removed only
	// coexists with the new one.
	int32 NumRemoved = 0;
	if (!TryUnregisterAllByAppName(Desc.AppName, NumRemoved))
	{
		UE_LOGF(LogASDCore, Warning, "Could not remove every prior registration of '%ls' (%d removed); registering anyway", *Desc.AppName, NumRemoved);
	}

	// Release the previous Application ref on this instance
	if (Application) { Application->Release(); Application = nullptr; }

	D3D_SHADER_CACHE_APPLICATION_DESC AppDesc = {};
	AppDesc.pExeFilename        = *Desc.ExeFilename;
	AppDesc.pName               = *Desc.AppName;
	AppDesc.Version.Version     = Desc.AppVersion;
	AppDesc.pEngineName         = *Desc.EngineName;
	AppDesc.EngineVersion.Version = Desc.EngineVersion;

	HRESULT hr = Installer->RegisterApplication(*Desc.ExePath, &AppDesc, IID_PPV_ARGS(&Application));
	if (FAILED(hr) || !Application)
	{
		UE_LOGF(LogASDCore, Error, "Failed to register application: 0x%08X", hr);
		return false;
	}

	UE_LOGF(LogASDCore, Display, "Application registered: %ls", *Desc.AppName);
	UE_LOGF(LogASDCore, Display, "  Exe:  %ls", *Desc.ExeFilename);
	UE_LOGF(LogASDCore, Display, "  Path: %ls", *Desc.ExePath);
	return true;
}

bool FShaderCacheRegistration::RegisterComponent(const FString& ComponentName,
                                                 const FString& SODBPath,
                                                 const TArray<FPSDBEntry>& Entries)
{
	if (!Application)
	{
		return false;
	}

	TArray<D3D_SHADER_CACHE_PSDB_PROPERTIES> Props;
	Props.Reserve(Entries.Num());
	for (const FPSDBEntry& Entry : Entries)
	{
		D3D_SHADER_CACHE_PSDB_PROPERTIES Prop = {};
		Prop.pAdapterFamily = *Entry.AdapterFamily;
		Prop.pPsdbPath      = *Entry.PSDBPath;
		Props.Add(Prop);
	}

	ID3DShaderCacheComponent* Component = nullptr;
	HRESULT hr = Application->RegisterComponent(
		*ComponentName,
		*SODBPath,
		Props.Num(),
		Props.GetData(),
		IID_PPV_ARGS(&Component));

	if (FAILED(hr))
	{
		UE_LOGF(LogASDCore, Error, "Failed to register component '%ls': 0x%08X", *ComponentName, hr);
		return false;
	}

	UE_LOGF(LogASDCore, Display, "Component registered: %ls", *ComponentName);
	UE_LOGF(LogASDCore, Display, "  SODB: %ls", *SODBPath);
	for (const FPSDBEntry& Entry : Entries)
	{
		UE_LOGF(LogASDCore, Display, "  PSDB [%ls]: %ls", *Entry.AdapterFamily, *Entry.PSDBPath);
	}

	if (Component) { Component->Release(); }
	return true;
}

bool FShaderCacheRegistration::GetLocalAdapter(const FApplicationDesc& Desc, FLocalAdapterInfo& Out)
{
	if (!Installer)
	{
		return false;
	}

	const uint32 MaxCount = Installer->GetMaxPrecompileTargetCount();
	if (MaxCount == 0)
	{
		return false;
	}

	D3D_SHADER_CACHE_APPLICATION_DESC AppDesc = {};
	AppDesc.pExeFilename          = *Desc.ExeFilename;
	AppDesc.pName                 = *Desc.AppName;
	AppDesc.Version.Version       = Desc.AppVersion;
	AppDesc.pEngineName           = *Desc.EngineName;
	AppDesc.EngineVersion.Version = Desc.EngineVersion;

	TArray<D3D_SHADER_CACHE_COMPILER_PROPERTIES> Targets;
	Targets.SetNum(MaxCount);
	uint32 TargetCount = MaxCount;

	HRESULT hr = Installer->GetPrecompileTargets(
		&AppDesc, &TargetCount, Targets.GetData(),
		D3D_SHADER_CACHE_TARGET_FLAG_NONE);

	if (FAILED(hr) || TargetCount == 0)
	{
		return false;
	}

	// Use the first target. Known limitation: on hybrid-GPU machines (e.g. Optimus iGPU + dGPU)
	// the first entry is not guaranteed to be the adapter D3D12 actually renders on -- DXGI and
	// the D3D shader-cache runtime can disagree on enumeration order, and we don't currently
	// cross-reference against the active D3D12 device LUID. Callers that need a specific adapter
	// should override at the request level.
	Out.AdapterFamily = Targets[0].szAdapterFamily;
	Out.MinABIVersion = Targets[0].MinimumABISupportVersion;
	Out.MaxABIVersion = Targets[0].MaximumABISupportVersion;
	return true;
}

bool FShaderCacheRegistration::QueryPrecompileTargets(const FApplicationDesc& Desc)
{
	if (!Installer)
	{
		return false;
	}

	const uint32 MaxCount = Installer->GetMaxPrecompileTargetCount();
	if (MaxCount == 0)
	{
		UE_LOGF(LogASDCore, Display, "No precompile targets available");
		return true;
	}

	D3D_SHADER_CACHE_APPLICATION_DESC AppDesc = {};
	AppDesc.pExeFilename          = *Desc.ExeFilename;
	AppDesc.pName                 = *Desc.AppName;
	AppDesc.Version.Version       = Desc.AppVersion;
	AppDesc.pEngineName           = *Desc.EngineName;
	AppDesc.EngineVersion.Version = Desc.EngineVersion;

	TArray<D3D_SHADER_CACHE_COMPILER_PROPERTIES> Targets;
	Targets.SetNum(MaxCount);
	uint32 TargetCount = MaxCount;

	HRESULT hr = Installer->GetPrecompileTargets(
		&AppDesc, &TargetCount, Targets.GetData(),
		D3D_SHADER_CACHE_TARGET_FLAG_NONE);

	if (FAILED(hr))
	{
		UE_LOGF(LogASDCore, Error, "Failed to get precompile targets: 0x%08X", hr);
		return false;
	}

	UE_LOGF(LogASDCore, Display, "");
	UE_LOGF(LogASDCore, Display, "=== Available Precompile Targets ===");
	for (uint32 i = 0; i < TargetCount; ++i)
	{
		UE_LOGF(LogASDCore, Display, "  Target %d:", i);
		UE_LOGF(LogASDCore, Display, "    Adapter Family: %ls", Targets[i].szAdapterFamily);
		UE_LOGF(LogASDCore, Display, "    ABI Support: %llu - %llu",
			Targets[i].MinimumABISupportVersion, Targets[i].MaximumABISupportVersion);
		UE_LOGF(LogASDCore, Display, "    Compiler Version: 0x%016llX", Targets[i].CompilerVersion.Version);
		UE_LOGF(LogASDCore, Display, "    App Profile Version: 0x%016llX", Targets[i].ApplicationProfileVersion.Version);
	}

	return true;
}

bool FShaderCacheRegistration::ListRegistrations()
{
	if (!Installer)
	{
		return false;
	}

	const uint32 AppCount = Installer->GetApplicationCount();
	UE_LOGF(LogASDCore, Display, "");
	UE_LOGF(LogASDCore, Display, "=== Registered Applications: %d ===", AppCount);

	for (uint32 i = 0; i < AppCount; ++i)
	{
		ID3DShaderCacheApplication* App = nullptr;
		HRESULT hr = Installer->GetApplication(i, IID_PPV_ARGS(&App));
		if (FAILED(hr) || !App)
		{
			continue;
		}

		const wchar_t* ExePath = nullptr;
		App->GetExePath(&ExePath);

		D3D_SHADER_CACHE_APPLICATION_DESC Desc = {};
		App->GetDesc(&Desc);

		UE_LOGF(LogASDCore, Display, "");
		UE_LOGF(LogASDCore, Display, "  [%d] %ls", i, Desc.pName ? Desc.pName : TEXT("(null)"));
		UE_LOGF(LogASDCore, Display, "      Exe:    %ls", Desc.pExeFilename ? Desc.pExeFilename : TEXT("(null)"));
		UE_LOGF(LogASDCore, Display, "      Path:   %ls", ExePath ? ExePath : TEXT("(null)"));
		UE_LOGF(LogASDCore, Display, "      Engine: %ls", Desc.pEngineName ? Desc.pEngineName : TEXT("(null)"));

		const uint32 CompCount = App->GetComponentCount();
		for (uint32 j = 0; j < CompCount; ++j)
		{
			ID3DShaderCacheComponent* Comp = nullptr;
			hr = App->GetComponent(j, IID_PPV_ARGS(&Comp));
			if (FAILED(hr) || !Comp)
			{
				continue;
			}

			const wchar_t* CompName = nullptr;
			Comp->GetComponentName(&CompName);

			const wchar_t* SODBPath = nullptr;
			Comp->GetStateObjectDatabasePath(&SODBPath);

			UE_LOGF(LogASDCore, Display, "      Component [%d]: %ls", j, CompName ? CompName : TEXT("(null)"));
			UE_LOGF(LogASDCore, Display, "        SODB: %ls", SODBPath ? SODBPath : TEXT("(null)"));

			const uint32 PSDBCount = Comp->GetPrecompiledShaderDatabaseCount();
			if (PSDBCount > 0)
			{
				TArray<D3D_SHADER_CACHE_PSDB_PROPERTIES> PSDBProps;
				PSDBProps.SetNum(PSDBCount);
				if (SUCCEEDED(Comp->GetPrecompiledShaderDatabases(PSDBCount, PSDBProps.GetData())))
				{
					for (uint32 k = 0; k < PSDBCount; ++k)
					{
						UE_LOGF(LogASDCore, Display, "        PSDB [%ls]: %ls",
							PSDBProps[k].pAdapterFamily ? PSDBProps[k].pAdapterFamily : TEXT("(null)"),
							PSDBProps[k].pPsdbPath     ? PSDBProps[k].pPsdbPath     : TEXT("(null)"));
					}
				}
			}

			Comp->Release();
		}

		App->Release();
	}

	return true;
}

bool FShaderCacheRegistration::ClearAll()
{
	if (!Installer)
	{
		return false;
	}

	HRESULT hr = Installer->ClearAllState();
	if (FAILED(hr))
	{
		UE_LOGF(LogASDCore, Error, "Failed to clear all registrations: 0x%08X", hr);
		return false;
	}

	UE_LOGF(LogASDCore, Display, "All shader cache registrations cleared");
	return true;
}

bool FShaderCacheRegistration::TryUnregisterAllByAppName(const FString& AppName, int32& OutNumRemoved)
{
	OutNumRemoved = 0;
	if (!Installer || AppName.IsEmpty())
	{
		return false;
	}

	bool bAllSucceeded = true;

	// Collect first, remove second: RemoveApplication may invalidate the iteration order.
	// An entry that cannot be inspected is kept and reported as a failure: removing it could
	// delete another installer's registration.
	TArray<ID3DShaderCacheApplication*> ToRemove;

	const uint32 AppCount = Installer->GetApplicationCount();
	for (uint32 i = 0; i < AppCount; ++i)
	{
		ID3DShaderCacheApplication* App = nullptr;
		HRESULT hr = Installer->GetApplication(i, IID_PPV_ARGS(&App));
		if (FAILED(hr) || !App)
		{
			UE_LOGF(LogASDCore, Warning, "Failed to query registration %u while unregistering '%ls': 0x%08X", i, *AppName, hr);
			bAllSucceeded = false;
			continue;
		}

		// Both strings are owned by App, so compare before releasing it. AppName is checked first,
		// so an unrelated entry with an unreadable installer name does not fail the call.
		D3D_SHADER_CACHE_APPLICATION_DESC Desc = {};
		const HRESULT DescResult = App->GetDesc(&Desc);
		if (FAILED(DescResult))
		{
			UE_LOGF(LogASDCore, Warning, "Failed to describe registration %u while unregistering '%ls': 0x%08X",
				i, *AppName, DescResult);
			bAllSucceeded = false;
			App->Release();
			continue;
		}
		if (!Desc.pName || AppName != Desc.pName)
		{
			App->Release();
			continue;
		}

		const wchar_t* AppInstallerName = nullptr;
		const HRESULT InstallerResult = App->GetInstallerName(&AppInstallerName);
		if (FAILED(InstallerResult) || !AppInstallerName)
		{
			UE_LOGF(LogASDCore, Warning, "Failed to get the installer of registration %u while unregistering '%ls': 0x%08X",
				i, *AppName, InstallerResult);
			bAllSucceeded = false;
			App->Release();
			continue;
		}

		if (InstallerName == AppInstallerName)
		{
			ToRemove.Add(App); // hold the ref for the removal pass below
		}
		else
		{
			App->Release();
		}
	}

	for (ID3DShaderCacheApplication* App : ToRemove)
	{
		HRESULT hr = Installer->RemoveApplication(App);
		App->Release();
		if (SUCCEEDED(hr))
		{
			++OutNumRemoved;
		}
		else
		{
			UE_LOGF(LogASDCore, Warning, "Failed to remove registration for '%ls': 0x%08X", *AppName, hr);
			bAllSucceeded = false;
		}
	}

	if (OutNumRemoved > 0)
	{
		UE_LOGF(LogASDCore, Display, "Removed %d prior registration(s) for AppName '%ls'", OutNumRemoved, *AppName);
	}
	return bAllSucceeded;
}

bool FShaderCacheRegistration::RegisterApplicationForBoot(const FApplicationDesc& Desc,
                                                          const FString& PSDBDir)
{
	if (!Installer)
	{
		UE_LOGF(LogASDCore, Error, "RegisterApplicationForBoot called on uninitialized registration");
		return false;
	}

	if (Desc.AppName.IsEmpty())
	{
		UE_LOGF(LogASDCore, Error, "RegisterApplicationForBoot: AppName is empty");
		return false;
	}

	const FString ResolvedDir = PSDBDir.IsEmpty() ? GetDefaultPSDBDirectory() : PSDBDir;
	if (ResolvedDir.IsEmpty())
	{
		UE_LOGF(LogASDCore, Warning, "RegisterApplicationForBoot: no PSDB directory available (HasProjectPersistentDownloadDir returned false?)");
		return false;
	}

	// Find all .psdb files in the directory. Expected layout: flat -- <dir>/*.psdb. Nested
	// subdirectories are ignored. We assume every PSDB here is for the local adapter family
	// AND has a driver ABI compatible with the currently-installed driver -- the installer
	// (RunASD.py / BST / EGS) is responsible for that selection before files land here.
	// See the header doc-comment + pending/asd-pipeline.md "IPSDBArtifactSource" for the
	// selector design.
	TArray<FString> PSDBFiles;
	IFileManager::Get().FindFiles(PSDBFiles, *(ResolvedDir / TEXT("*.psdb")), /*Files*/ true, /*Directories*/ false);
	if (PSDBFiles.Num() == 0)
	{
		UE_LOGF(LogASDCore, Display, "RegisterApplicationForBoot: no .psdb files in %ls", *ResolvedDir);
		return false;
	}

	// Detect local adapter family; same value applied to every entry.
	FLocalAdapterInfo LocalInfo;
	if (!GetLocalAdapter(Desc, LocalInfo))
	{
		UE_LOGF(LogASDCore, Warning, "RegisterApplicationForBoot: failed to detect local adapter family; skipping registration");
		return false;
	}

	TArray<FPSDBEntry> Entries;
	Entries.Reserve(PSDBFiles.Num());
	for (const FString& Filename : PSDBFiles)
	{
		FPSDBEntry Entry;
		Entry.AdapterFamily = LocalInfo.AdapterFamily;
		Entry.PSDBPath      = FPaths::ConvertRelativePathToFull(ResolvedDir / Filename);
		Entries.Add(MoveTemp(Entry));
	}

	// RegisterApplication below removes stale entries of this installer first.
	if (!RegisterApplication(Desc))
	{
		return false;
	}

	// SODB path is empty: the boot path does not ship the SODB (only the PSDBs are needed for
	// the runtime to use precompiled state objects). Subject to runtime acceptance per the
	// integration design's open question -- if the COM API rejects empty SODB at integration
	// time, we will need to revisit (ship a placeholder, or have the installer drop a SODB).
	if (!RegisterComponent(TEXT("default"), FString(), Entries))
	{
		return false;
	}

	UE_LOGF(LogASDCore, Display, "RegisterApplicationForBoot: registered %d PSDB(s) for '%ls' from %ls",
		Entries.Num(), *Desc.AppName, *ResolvedDir);
	return true;
}


bool RegisterASDApplication(
	FShaderCacheRegistration& Registration,
	const FApplicationDesc& Desc,
	const FString& PSDBDir,
	EASDAutoRegisterMode Mode)
{
	if (PSDBDir.IsEmpty())
	{
		return false;
	}

	// LocalOnly is fully local: it must not read the command line, ASD.ini, or any manifest.
	// Only the default manifest: library manifests need the PSDBDownloader plugin.
	FString ManifestPath;
	if (Mode == EASDAutoRegisterMode::CheckManifest)
	{
		ManifestPath = GetPSDBManifestPath(ResolvePSDBBasePath(), FString());
	}

	if (!ManifestPath.IsEmpty())
	{
		FLocalAdapterInfo LocalAdapter;
		if (Registration.GetLocalAdapter(Desc, LocalAdapter))
		{
			UE_LOGF(LogASDCore, Log,
				"ASD auto-registration: manifest='%ls', adapter='%ls', ABI range=[%llu, %llu]",
				*ManifestPath,
				*LocalAdapter.AdapterFamily,
				static_cast<unsigned long long>(LocalAdapter.MinABIVersion),
				static_cast<unsigned long long>(LocalAdapter.MaxABIVersion));
			if (!DownloadPSDBForLocalAdapter(ManifestPath, Desc, LocalAdapter, PSDBDir))
			{
				UE_LOGF(LogASDCore, Warning, "ASD auto-registration: download failed; attempting local PSDB fallback");
			}
		}
		else
		{
			UE_LOGF(LogASDCore, Warning, "ASD auto-registration: could not determine the local adapter");
		}
	}
	else
	{
		TArray<FString> PSDBFiles;
		IFileManager::Get().FindFiles(PSDBFiles, *(PSDBDir / TEXT("*.psdb")), true, false);
		if (PSDBFiles.Num() == 0)
		{
			return false;
		}
	}

	const bool bRegistered = Registration.RegisterApplicationForBoot(Desc, PSDBDir);
	UE_LOGF(LogASDCore, Log, "ASD auto-registration: %ls (app='%ls', engine='%ls', engine-version=%llu)",
		bRegistered ? TEXT("succeeded") : TEXT("no PSDBs registered"),
		*Desc.AppName, *Desc.EngineName, static_cast<unsigned long long>(Desc.EngineVersion));
	return bRegistered;
}

const FApplicationDesc& GetCurrentApplicationDesc()
{
	static const FApplicationDesc Application = []()
	{
		FApplicationDesc Desc;
		Desc.AppName = FApp::GetProjectName();
		Desc.EngineName = GetDefaultEngineName();
		Desc.ExePath = FPlatformProcess::ExecutablePath();
		Desc.ExeFilename = FPaths::GetCleanFilename(Desc.ExePath);
		Desc.AppVersion = GetDefaultAppVersion();
		Desc.EngineVersion = GetDefaultEngineVersion();
		return Desc;
	}();
	return Application;
}

bool InitializeD3D12ApplicationIdentity()
{
	static const bool bIdentitySet = SetD3D12ApplicationIdentity(GetCurrentApplicationDesc());
	return bIdentitySet;
}

bool SetD3D12ApplicationIdentity(const FApplicationDesc& Desc)
{
#if defined(D3D12_SUPPORTS_EXPLICIT_PSDBS) && D3D12_SUPPORTS_EXPLICIT_PSDBS
	// Keep the runtime loaded so the first D3D12 device sees the identity set here.
	static void* const D3D12DllHandle = FPlatformProcess::GetDllHandle(TEXT("d3d12.dll"));
	if (!D3D12DllHandle)
	{
		UE_LOGF(LogASDCore, Warning, "ASD application identity: failed to load d3d12.dll");
		return false;
	}

	typedef HRESULT(WINAPI* FD3D12GetInterface)(REFCLSID, REFIID, void**);
	FD3D12GetInterface D3D12GetInterfaceFnPtr = reinterpret_cast<FD3D12GetInterface>(
		FPlatformProcess::GetDllExport(D3D12DllHandle, TEXT("D3D12GetInterface")));
	if (!D3D12GetInterfaceFnPtr)
	{
		UE_LOGF(LogASDCore, Warning, "ASD application identity: D3D12GetInterface not found in d3d12.dll");
		return false;
	}

	TComPtr<ID3D12ApplicationIdentity> Identity;
	HRESULT Result = D3D12GetInterfaceFnPtr(CLSID_D3D12ApplicationIdentity, IID_PPV_ARGS(&Identity));
	if (FAILED(Result))
	{
		UE_LOGF(LogASDCore, Warning, "ASD application identity: D3D12GetInterface(ApplicationIdentity) failed (hr=0x%08X)", static_cast<uint32>(Result));
		return false;
	}

	D3D12_APPLICATION_DESC AppDesc = {};
	AppDesc.pExeFilename          = *Desc.ExeFilename;
	AppDesc.pName                 = *Desc.AppName;
	AppDesc.Version.Version       = Desc.AppVersion;
	AppDesc.pEngineName           = *Desc.EngineName;
	AppDesc.EngineVersion.Version = Desc.EngineVersion;

	// The runtime rejects a null GUID. Derive a stable one from the app name until projects
	// carry an assigned GUID that ASDTool can also write into the SODB.
	FTCHARToUTF8 AppNameUtf8(*Desc.AppName);
	FMD5 Md5;
	Md5.Update(reinterpret_cast<const uint8*>(AppNameUtf8.Get()), AppNameUtf8.Length());
	uint8 Digest[16];
	Md5.Final(Digest);
	GUID AppId;
	static_assert(sizeof(AppId) == sizeof(Digest));
	FMemory::Memcpy(&AppId, Digest, sizeof(AppId));
	Result = Identity->SetApplicationIdentity(&AppDesc, AppId);
	if (FAILED(Result))
	{
		UE_LOGF(LogASDCore, Warning, "ASD application identity: SetApplicationIdentity failed (hr=0x%08X)", static_cast<uint32>(Result));
		return false;
	}

	UE_LOGF(LogASDCore, Log, "ASD application identity: set (app='%ls', exe='%ls')", *Desc.AppName, *Desc.ExeFilename);
	return true;
#else
	return false;
#endif
}

} // namespace ASDCore
