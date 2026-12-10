// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Future.h"
#include "Async/Mutex.h"
#include "Containers/StringFwd.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "HAL/Platform.h"
#include "HAL/PlatformCrt.h"
#include "Misc/Optional.h"
#include "Misc/Timespan.h"
#include "Misc/TVariant.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"
#include "Templates/Function.h"
#include "Templates/PimplPtr.h"
#include "Templates/UniquePtr.h"
#include "ZenStatistics.h"

#include <atomic>

#define UE_API ZEN_API

struct FAnalyticsEventAttribute;
class FCbFieldView;

namespace UE::Zen
{

enum class ERemoteNetworkService : uint8
{
	None,
	Unsecured,
	GeneratedStaticKey,
};

struct FServiceConnectSettings
{
	FString HostName;
	uint16 Port = 8558;
	// Expected local directory enables best-effort port-reuse detection; empty disables identity validation.
	// Not serialized: the path is local to this machine.
	FString ExpectedDataPath;
};

struct FServicePluginSettings
{
	FString Name;
	FString AbsPath;
	TMap<FName, FString> Options;
	bool bNeedsInstall = false;

	UE_API bool ReadFromConfig(const FString& InPluginName);
	UE_API bool ReadFromCompactBinary(FCbFieldView Field);
	UE_API void WriteToCompactBinary(FCbWriter& Writer) const;
};

struct FServiceAutoLaunchSettings
{
	FString DataPath;
	FString ExtraArgs;
	uint16 DesiredPort = 8558;
	TArray<FServicePluginSettings> Plugins;
	bool bShowConsole = false;
	bool bIsDefaultDataPath = false;
	bool bLimitProcessLifetime = false;
	ERemoteNetworkService RemoteNetworkService = ERemoteNetworkService::None;
	bool bSendUnattendedBugReports = false;
	bool bIsDefaultSharedRunContext = true;
	// Set on the settings a process reads from its own configuration. When the process disables service mode
	// (UE-ZenDisableServiceMode), a server launched from them records its run context even outside the default shared run
	// context, so other processes can find it. Clear it on a copy that launches a different server. Not serialized, since
	// an instance built from serialized settings is never the default instance.
	bool bIsDefaultInstance = false;
	enum class EInstallMode
	{
		Copy,
		Link
	} InstallMode = EInstallMode::Copy;
};

struct FSystemServiceSettings
{
	FString InstallPath;
	FString DataPath;
	FString ExtraArgs;
	uint16 DesiredPort = 8558;
	bool bSendUnattendedBugReports = false;
	ERemoteNetworkService RemoteNetworkService = ERemoteNetworkService::None;
	// False when this process overrides its zen settings; such a process may use the installed service but never changes it.
	bool bIsDefaultSharedRunContext = true;
};

struct FServiceSettings
{
	bool bSystemService = false;
	FSystemServiceSettings SystemServiceSettings;
	TVariant<FServiceAutoLaunchSettings, FServiceConnectSettings> SettingsVariant;

	inline bool IsSystemService() const { return bSystemService; }
	// SystemService=true may still hold connect settings; gate variant access separately.
	inline bool IsAutoLaunch() const { return SettingsVariant.IsType<FServiceAutoLaunchSettings>(); }
	inline ERemoteNetworkService GetRemoteNetworkService() const
	{
		if (bSystemService) return SystemServiceSettings.RemoteNetworkService;
		if (IsAutoLaunch()) return SettingsVariant.Get<FServiceAutoLaunchSettings>().RemoteNetworkService;
		return ERemoteNetworkService::None;
	}

	UE_API bool ReadFromConfig();
	UE_API bool ReadFromCompactBinary(FCbFieldView Field);
	UE_API bool ReadFromURL(FStringView InstanceURL);

	UE_API void WriteToCompactBinary(FCbWriter& Writer) const;

private:
	bool TryApplyAutoLaunchOverride();
};

struct FZenWorkspaces
{
	struct Share
	{
		FString Id;
		FString Dir;
		FString Alias;
	};

	struct Workspace
	{
		FString Id;
		FString BaseDir;
		bool bDynamicShare;

		TArray<Share> WorkspaceShares;
	};

	TArray<Workspace> ZenWorkspaces;
	bool bIsValid = false;

	bool operator==(const FZenWorkspaces& Other) const
	{
		if (ZenWorkspaces.Num() != Other.ZenWorkspaces.Num())
		{
			return false;
		}

		for (int32 Idx = 0; Idx < ZenWorkspaces.Num(); ++Idx)
		{
			const Workspace& CurrentWorkspace = ZenWorkspaces[Idx];
			const Workspace& OtherWorkspace = Other.ZenWorkspaces[Idx];

			if (CurrentWorkspace.WorkspaceShares.Num() != OtherWorkspace.WorkspaceShares.Num())
			{
				return false;
			}

			if (CurrentWorkspace.Id != OtherWorkspace.Id ||
				CurrentWorkspace.BaseDir != OtherWorkspace.BaseDir ||
				CurrentWorkspace.bDynamicShare != OtherWorkspace.bDynamicShare)
			{
				return false;
			}

			for (int32 ShareIdx = 0; ShareIdx < CurrentWorkspace.WorkspaceShares.Num(); ++ShareIdx)
			{
				const Share& CurrentShare = CurrentWorkspace.WorkspaceShares[ShareIdx];
				const Share& OtherShare = OtherWorkspace.WorkspaceShares[ShareIdx];

				if (CurrentShare.Id != OtherShare.Id ||
					CurrentShare.Dir != OtherShare.Dir ||
					CurrentShare.Alias != OtherShare.Alias)
				{
					return false;
				}
			}
		}

		return true;
	}
};

struct FZenProject
{
	FString Id;
	FString RootDir;
	FString ProjectRootDir;
	FString EngineRootDir;
	FString ProjectFilePath;
	int64 OplogCount = 0;
	int64 Size = 0;
	int64 LastAccessTime = 0;
};

}

namespace UE::Zen
{

namespace Private
{
	UE_API bool IsLocalAutoLaunched(FStringView InstanceURL);
	UE_API bool GetLocalDataCachePathOverride(FString& OutDataPath);

	// Isolate test installs so cleanup cannot remove binaries used by real servers.
	UE_API FString GetLocalInstallPathOverride();
	UE_API void SetLocalInstallPathOverride(const FString& Path);
#if WITH_LOW_LEVEL_TESTS
	// Keep UE_ZEN_BINARY_PATH as the install source without bypassing link/copy selection.
	UE_API void SetUseInstalledBinariesForTesting(bool bEnabled);

	// Enables editor-style migration in programs for tests.
	UE_API void SetSystemServiceMigrationForTesting(bool bEnabled);

	// Simulates a successful up whose result file cannot be read.
	UE_API void DiscardNextZenUpResultForTesting();
#endif
}

class FZenServiceInstance;
class FZenLocalServiceRunContext;

enum class EZenServiceHealth
{
	// No request against this instance's endpoint has completed yet.
	Unknown,

	// Any HTTP response counts, regardless of status.
	// Readiness is stricter: not-ready counts as unresponsive.
	Responsive,

	// Includes failed readiness and confirmed wrong-directory identity, not only transport failure.
	Unresponsive
};

enum class EZenIdentityVerdict : uint8
{
	Unknown,
	Same,
	Different,
	Unverified
};

struct FZenServiceHealthState
{
	std::atomic<uint64> LastSuccessCycles{0};
	std::atomic<uint64> LastFailureCycles{0};
	// Publish sequence, verdict and retained mismatch together; request success alone cannot clear identity failure.
	std::atomic<uint64> IdentitySnapshot{0};
	std::atomic<uint64> IdentityProbeSequence{0};
	std::atomic<uint64> LastIdentityProbeCycles{0};
	uint64 BeginIdentityProbe() { return IdentityProbeSequence.fetch_add(1, std::memory_order_relaxed) + 1; }
	UE_API bool PublishIdentity(uint64 Sequence, EZenIdentityVerdict Verdict);
	UE_API bool HandleIdentityTransportFailure(uint64 ReservedCycles);
	EZenIdentityVerdict GetIdentityVerdict() const { return EZenIdentityVerdict(IdentitySnapshot.load(std::memory_order_relaxed) & 3); }
	bool IsWrongServer() const { return (IdentitySnapshot.load(std::memory_order_relaxed) & 4) != 0; }
};

template<typename T>
struct TZenCachedAsyncValue
{
	UE::FMutex Mutex;
	TFuture<T> Pending;
	T		   Last{};
	uint64	   LastTimeCycles = 0;
};

UE_API bool TryGetLocalServiceRunContext(FZenLocalServiceRunContext& OutContext);

class FZenLocalServiceRunContext
{
public:
	FString GetExecutable() const { return Executable; }
	FString GetCommandlineArguments() const { return CommandlineArguments; }
	FString GetWorkingDirectory() const { return WorkingDirectory; }
	FString GetDataPath() const { return DataPath; }
	bool GetShowConsole() const { return bShowConsole; }
	bool GetLimitProcessLifetime() const { return bLimitProcessLifetime; }
	// Service contexts must start through the service manager, not the executable.
	bool IsSystemService() const { return bSystemService; }

	friend inline bool operator==(FZenLocalServiceRunContext LHS, FZenLocalServiceRunContext RHS)
	{
		return (LHS.Executable == RHS.Executable) && (LHS.CommandlineArguments == RHS.CommandlineArguments) && (LHS.WorkingDirectory == RHS.WorkingDirectory) && (LHS.DataPath == RHS.DataPath) && (LHS.bLimitProcessLifetime == RHS.bLimitProcessLifetime) && (LHS.bSystemService == RHS.bSystemService);
	}

private:
	FString Executable;
	FString CommandlineArguments;
	FString WorkingDirectory;
	FString DataPath;
	bool bShowConsole = false;
	bool bLimitProcessLifetime = false;
	bool bSystemService = false;

	bool ReadFromJson(FJsonObject& JsonObject);
	void WriteToJson(TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>& Writer) const;

	bool ReadFromJsonFile(const TCHAR* Filename);
	bool WriteToJsonFile(const TCHAR* Filename) const;

	friend class FZenServiceInstance;
	friend UE_API bool TryGetLocalServiceRunContext(FZenLocalServiceRunContext& OutContext);
};

// Fail-closed occupancy includes starting/unreadable holders; it does not establish readiness.
UE_API bool IsLocalServiceDataDirInUse(const TCHAR* DataPath);

// Only ready holders return a port; success does not guarantee continued liveness.
// Failure preserves the caller's OutPort seed.
// MaxWait overrides the query budget.
UE_API bool TryGetLocalServicePort(const TCHAR* DataPath, uint16& OutPort, TOptional<FTimespan> MaxWait = {});

// Query failure reads as in-use/not-ready; Port is nonzero only for a ready holder.
struct FZenLocalServiceState
{
	bool   bIsInUse = false;
	bool   bIsReady = false;
	uint16 Port		= 0;
};
UE_API FZenLocalServiceState QueryLocalServiceState(const TCHAR* DataPath);

// PID identifies a holder, not its continued liveness. Failure leaves OutPid unchanged.
UE_API bool TryGetLocalServiceProcessId(const TCHAR* DataPath, uint32& OutPid);

// Atomically attach-or-start; deliberate launch clears explicit Stop intent.
UE_API bool EnsureLocalServiceRunning(const FZenLocalServiceRunContext& Context, uint16& OutPort);
// Caller abandonment is checked between readiness slices.
UE_API bool EnsureLocalServiceRunning(const FZenLocalServiceRunContext& Context, uint16& OutPort, TFunctionRef<bool()> ShouldAbandon);

// Starting or wrong-directory reuse returns false; a later call may attach to the live holder.
UE_API bool StartLocalService(const FZenLocalServiceRunContext& Context);
// Abandonment ends waits without stopping a server that becomes ready afterward.
UE_API bool StartLocalService(const FZenLocalServiceRunContext& Context, TFunctionRef<bool()> ShouldAbandon);
UE_API bool StopLocalService(const TCHAR* DataPath);

// Suppresses soft recovery across the same user/install/data-path key until a launch attempt or hard recovery clears it.
// Bounded lock budget; expiry/cancellation preserves the marker. Only shutdown permits an unlocked stop after acquisition fails.
// Call off the game thread to avoid blocking UI. False when the server was not stopped or the stop could
// not be recorded.
UE_API bool StopLocalServiceExplicitly(const TCHAR* DataPath, const std::atomic<bool>* bAbandonWait = nullptr);
UE_API bool WasLocalServiceExplicitlyStopped(const TCHAR* DataPath);

// Lock covers stop/rename, not deletion of the renamed directory. False includes incomplete deletion.
// Bounded acquisition budget; does not suppress recovery.
UE_API bool StopLocalServiceAndDeleteData(const TCHAR* DataPath);

UE_API FString GetLocalServiceInstallPath();
// Game thread only; asynchronous cache returns zero until its first result.
UE_API FString GetLocalServiceInstallVersion(bool bDetailed = true);
UE_API FString GetLocalInstallUtilityPath();

UE_API bool GetLocalServiceHostAuth(FString& OutAuthJson);

struct FGCStatus
{
	FString Description;
};

class FZenServiceEndpoint
{
public:
	enum class ESocketType : uint8
	{
		Tcp,
		Unix,
	};

	FZenServiceEndpoint() = default;
	UE_API FZenServiceEndpoint(FStringView InName, uint16 InPort);
	ESocketType GetSocketType() const { return SocketType; }
	FStringView GetName() const { return Name; }
	UE_API FStringView GetHostName() const;
	UE_API FString GetURL() const;
	uint16 GetPort() const { return Port; }
	// A TCP endpoint without a port names no server; requests to it fail to connect.
	bool IsResolved() const { return SocketType == ESocketType::Unix || Port != 0; }

private:
	FString Name = TEXT("localhost");
	uint16 Port = 8558;
	ESocketType SocketType = ESocketType::Tcp;
};

/** Default construction may launch the configured instance; explicit endpoints must already exist. */
class FScopeZenService
{
public:
	UE_API FScopeZenService();
	UE_API FScopeZenService(FStringView InstanceURL);
	UE_API FScopeZenService(FServiceSettings&& InSettings);
	UE_API ~FScopeZenService();

	const FZenServiceInstance& GetInstance() const { return *ServiceInstance; }
	FZenServiceInstance& GetInstance() { return *ServiceInstance; }

private:
	FZenServiceInstance* ServiceInstance;
	TUniquePtr<UE::Zen::FZenServiceInstance> UniqueNonDefaultInstance;
};

/** Query the returned instance for its endpoint; configuration and port relocation make defaults unreliable. */
UE_API FZenServiceInstance& GetDefaultServiceInstance();
UE_API bool IsDefaultServicePresent();

struct FSystemServiceMigration;
struct FZenUpResult;

class FZenServiceInstance
{
public:

	UE_API FZenServiceInstance();
	UE_API FZenServiceInstance(FStringView InstanceURL);
	UE_API FZenServiceInstance(FServiceSettings&& InSettings);
	UE_API ~FZenServiceInstance();

	UE_API FString GetPath() const;
	inline const FServiceSettings& GetServiceSettings() const { return Settings; }
	// Flag-based, not a liveness probe; connect-existing always returns true.
	// GetServiceHealth uses request outcomes; IsServiceReady probes actively.
	UE_API bool IsServiceRunning();
	UE_API bool IsServiceReady();
	UE_API EZenServiceHealth GetServiceHealth() const;
	// Confirmed identity mismatch, distinct from transport failure.
	bool IsServingAnotherDataDir() const { return HealthState->IsWrongServer(); }
	bool IsServiceRunningLocally() const { return bIsRunningLocally; }
	const FZenServiceEndpoint& GetEndpoint() const { return Endpoint; }

	enum class ERecoveryMode
	{
		Soft,	// Soft recovery is rate-limited and honors explicit Stop.
		Hard	// After a failed initial health probe, clears Stop under the launch lock; a successful initial probe leaves it recorded.
	};

	UE_API bool TryRecovery(ERecoveryMode RecoveryMode);

	UE_API bool GetCacheStats(FZenCacheStats& Stats);
	UE_API bool GetProjectStats(FZenProjectStats& Stats);
	UE_API bool GatherAnalytics(TArray<FAnalyticsEventAttribute>& Attributes);

	UE_API int32 GetWorkspaceCount() const;
	UE_API bool GetWorkspaces(FZenWorkspaces& Workspaces) const;

	UE_API bool GetProjects(TArray<FZenProject>& OutProjects) const;

	UE_API bool GetGCStatus(FGCStatus& Status);
	UE_API bool RequestGC(const bool* OverrideCollectSmallObjects = nullptr, const uint32* OverrideMaxCacheDuration = nullptr);

	UE_API bool AddSponsorProcessIDs(TArrayView<uint32> SponsorProcessIDs);

	static UE_API uint16 GetAutoLaunchedPort();

private:

	void Initialize();
	// The caller holds ZenServerLaunch.
	bool ConditionalUpdateLocalInstallLaunchLockHeld(FServiceAutoLaunchSettings::EInstallMode InstallMode);
	void WriteLocalPluginsConfig();
	// Caller holds ZenServerLaunch; failed migration forbids launch/publication.
	// bOutRefused reports a failure no retry changes: the port holds another directory's server this
	// instance has no authority to stop.
	static bool AutoLaunch(const FServiceAutoLaunchSettings& InSettings, const FString& ExecutablePath, const FString& ExecutionContextFilePath, FZenServiceEndpoint& OutEndpoint, FSystemServiceMigration* Migration = nullptr, bool* bOutRefused = nullptr);
	enum class ESystemServiceStart : uint8
	{
		Running,
		Failed,		// Failure permits configured process fallback.
		NotReady	// Starting or unsafe-to-continue: no process fallback.
	};
	ESystemServiceStart ConditionalUpdateSystemServiceInstall(const FSystemServiceSettings& InSettings);
	static void WriteSystemServiceRunContext(const FSystemServiceSettings& Settings, const FString& InstallPath,
		const FString& Executable, const FString& CommandLine);
	static ESystemServiceStart LeaveSystemServiceStarting(const FZenUpResult& Up, bool bVersionCurrent,
		const FSystemServiceSettings& Settings, const FString& InstallPath, const FString& DesiredCommandLine);
	// Caller holds launch/install locks. Preserve security-change evidence across grant retries.
	// Grant requests require releasing both locks before recursive ACL changes.
	ESystemServiceStart RunSystemServiceAttempt(const FSystemServiceSettings& InSettings, bool& bInOutSecurityConfigChanged, bool& bOutNeedsDataPathGrant);
	bool PingService(uint32_t AttemptCount, bool Silent, bool* bOutIdentityUnverified = nullptr);
	static bool VerifyServedDataDir(const FZenServiceEndpoint& Endpoint, const FString& ExpectedDataDir, const TSharedRef<FZenServiceHealthState>& Health, bool bThrottled);

	TZenCachedAsyncValue<TOptional<FGCStatus>> CachedGCStatus;
	TZenCachedAsyncValue<FZenCacheStats>	   CachedCacheStats;
	TZenCachedAsyncValue<FZenProjectStats>	   CachedProjectStats;

	// Fetches retain health state beyond the instance lifetime.
	TSharedRef<FZenServiceHealthState> HealthState = MakeShared<FZenServiceHealthState>();

	FServiceSettings Settings;

	// Read unlocked by every request. Set by Initialize only; recovery succeeds only on its port.
	FZenServiceEndpoint Endpoint;
	// Fetches capture expected identity independently of instance lifetime.
	FString ExpectedDataDir;
	static uint16 AutoLaunchedPort;
	static const uint32 DefaultSmallOperationConnectTimeoutMS;
	static const uint32 DefaultSmallOperationTimeoutMS;
	std::atomic<bool> bHasLaunchedLocal{false};
	bool bHasLaunchedSystemService = false;
	std::atomic<bool> bIsRunningLocally{true};
};

}

#undef UE_API
