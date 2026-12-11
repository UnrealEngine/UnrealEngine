// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "D3D12RHICommon.h"

#if D3D12RHI_USE_EXPLICIT_PSDBS

#include "Async/Mutex.h"
#include "Containers/Map.h"
#include "PrecompiledShaderCache.h"
#include "RHIShaderLibrary.h"
#include "Tasks/Task.h"
#include <atomic>

class FD3D12ExplicitPSDBRegistry;
struct FD3D12ShaderData;

/**
 * Opens PSDBPath as a read-only FILE shader-cache session. Returns null and fills OutError on failure.
 * Any thread: no RHI state is touched.
 */
TRefCountPtr<ID3D12ShaderCacheSession1> CreateExplicitPSDBSession(ID3D12Device16* Device, const FString& PSDBPath, FString& OutError);

/**
 * Explicit PSDB of one shader library. Created when the library opens, its session is set once the cache is
 * installed (asynchronously). Shaders of the library reference it, so it outlives the library.
 */
class FD3D12ExplicitPSDB final : public FRHIPrecompiledShaderCache
{
public:
	/** The library's session, null until the PSDB is open (or when there is none). Set once, never replaced: the
	 *  pointer stays valid while this object lives and the RHI runs. */
	ID3D12ShaderCacheSession1* GetSession() const
	{
		return Session.load(std::memory_order_acquire);
	}

	const FString& GetLibraryName() const
	{
		return LibraryName;
	}

	/** Counts an object created from the library's shaders, for r.D3D12.LibraryPSDBs.Dump. Any thread. */
	void NoteSessionUse(bool bLibrarySession) const
	{
		(bLibrarySession ? NumLibrarySessionUses : NumDefaultSessionUses).fetch_add(1, std::memory_order_relaxed);
	}

	/** Tells the provider, once, that an object is created from the library's shaders without the library session,
	 *  so that it can start a download it held back. Any thread. */
	void NoteUseWithoutSession() const;

private:
	friend class FD3D12ExplicitPSDBRegistry;

	FD3D12ExplicitPSDB(const FString& InLibraryName, EShaderPlatform InPlatform)
		: LibraryName(InLibraryName)
		, Platform(InPlatform)
	{
	}

	FPrecompiledShaderCacheKey MakeKey() const;

	FString LibraryName;
	EShaderPlatform Platform;

	// Checked before the exchange, so that objects created after the first do not contend on the cache line.
	mutable std::atomic<bool> bUseReported = false;

	// Compute PSOs and partial program collections created from the library's shaders, with the library session or,
	// before it opened or without one, with the default session (or none when there is no default PSDB). Compute
	// PSOs are counted when their creation starts: approximate under races and failures.
	mutable std::atomic<uint32> NumLibrarySessionUses = 0;
	mutable std::atomic<uint32> NumDefaultSessionUses = 0;

	// Written once under the registry lock, released at RHI shutdown.
	TRefCountPtr<ID3D12ShaderCacheSession1> SessionOwner;
	std::atomic<ID3D12ShaderCacheSession1*> Session = nullptr;

	// Guarded by the registry lock.
	bool bResolved = false;
	bool bOpenFailed = false;
	EPrecompiledShaderCacheStatus Status = EPrecompiledShaderCacheStatus::Failed;

	double RequestStartSeconds = 0.0;
};

/**
 * Explicit PSDBs of the shader libraries, one per library name and platform. Requests a library's PSDB from the
 * precompiled shader cache provider when the library first opens and opens the installed file on a background task.
 * Owned by the adapter; callbacks keep it alive, so a late provider callback after Shutdown() is harmless.
 */
class FD3D12ExplicitPSDBRegistry final : public FRefCountedObject
{
public:
	explicit FD3D12ExplicitPSDBRegistry(ID3D12Device16* InDevice);

	/** Explicit PSDB of a library, requesting it on first use. Null when library PSDBs are off, there is no provider
	 *  or the registry shut down. Any thread. */
	TRefCountPtr<FD3D12ExplicitPSDB> FindOrRequest(const FPrecompiledShaderCacheKey& Key);

	/** Waits for opens in flight and releases every session; later provider results are ignored. Game thread, at
	 *  RHI shutdown before the device is released. */
	void Shutdown();

	/** Logs per-library state and objects created with the library or the default session. Any thread. */
	void DumpUsage(FOutputDevice& Ar);

private:
	void OnResult(const TRefCountPtr<FD3D12ExplicitPSDB>& PSDB, const FPrecompiledShaderCacheResult& Result);
	void OpenSession(const TRefCountPtr<FD3D12ExplicitPSDB>& PSDB, const FString& Path, const FString& ArtifactId);

	UE::FMutex Mutex;
	TRefCountPtr<ID3D12Device16> Device;
	// Strong references: a library that reopens finds its PSDB again, and nothing is resurrected mid-release.
	TMap<FString, TRefCountPtr<FD3D12ExplicitPSDB>> PSDBs;
	// Tasks of the opens in flight, for Shutdown to wait on; completed ones are pruned as new ones are added.
	TArray<UE::Tasks::FTask> OpenTasks;
	bool bShutdown = false;
};

/**
 * Registers (or clears) the IoStore shader archive factory that makes archives give their shaders the library's
 * explicit PSDB. Game thread, at RHI creation and shutdown.
 */
void RegisterD3D12ShaderCodeArchiveFactory(bool bRegister);

/** Non-shipping test hook: applies r.D3D12.LibraryPSDBs.LocalDir once the devices exist. Game thread. */
void InitializeLocalExplicitPSDBs(FD3D12Adapter& Adapter);

/** Whether explicit PSDB lookups are allowed for PC ES3.1 shaders (r.D3D12.PSDB.AllowES31). Any thread. */
bool IsExplicitPSDBAllowedForES31();

/** Session to give the driver for objects built from Shader: its library's PSDB once open, else the default one
 *  (or null when Shader is PC ES3.1 and r.D3D12.PSDB.AllowES31 is false). */
ID3D12ShaderCacheSession1* GetExplicitPSDBSessionForShader(const FD3D12Adapter& Adapter, const FD3D12ShaderData* Shader);

/** Adapter default explicit PSDB session, or null when bUsesES31Shaders is true and r.D3D12.PSDB.AllowES31 is false. */
ID3D12ShaderCacheSession1* GetDefaultExplicitPSDBSession(const FD3D12Adapter& Adapter, bool bUsesES31Shaders);

/** Counts a driver object created from Shader with Session, for r.D3D12.LibraryPSDBs.Dump. Call where the object is
 *  created, not where its desc is built (descs are also built for cache lookups). Any thread. */
void NoteExplicitPSDBUse(const FD3D12ShaderData* Shader, const ID3D12ShaderCacheSession1* Session);

#else // D3D12RHI_USE_EXPLICIT_PSDBS

// Empty inline versions, so callers need no #if and nothing is left at runtime without explicit PSDB support.
struct FD3D12ShaderData;
struct ID3D12ShaderCacheSession1;

inline void RegisterD3D12ShaderCodeArchiveFactory(bool bRegister) {}
inline void InitializeLocalExplicitPSDBs(FD3D12Adapter& Adapter) {}
inline bool IsExplicitPSDBAllowedForES31() { return true; }
inline ID3D12ShaderCacheSession1* GetExplicitPSDBSessionForShader(const FD3D12Adapter& Adapter, const FD3D12ShaderData* Shader) { return nullptr; }
inline ID3D12ShaderCacheSession1* GetDefaultExplicitPSDBSession(const FD3D12Adapter& Adapter, bool bUsesES31Shaders) { return nullptr; }
inline void NoteExplicitPSDBUse(const FD3D12ShaderData* Shader, const ID3D12ShaderCacheSession1* Session) {}

#endif // D3D12RHI_USE_EXPLICIT_PSDBS
