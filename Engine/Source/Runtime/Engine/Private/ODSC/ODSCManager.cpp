// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ODSC/ODSCManager.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "ODSCLog.h"
#include "ODSCThread.h"
#include "Containers/BackgroundableTicker.h"
#include "MaterialShared.h"
#include "Materials/MaterialInstance.h"
#include "Materials/Material.h"

// For GetMaxSupportedFeatureLevel
#include "DataDrivenShaderPlatformInfo.h"

// For GetCachedScalabilityCVars
#include "UnrealEngine.h"

#include "Engine/Console.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GlobalShader.h"
#include "GlobalShaderMapCompiling.h"
#include "Misc/OutputDeviceRedirector.h"
#include "RHIShaderPlatform.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY(LogODSC);

// FODSCManager

static TAutoConsoleVariable<int32> CVarODSCRecompileMode(
	TEXT("ODSC.recompilemode"),
	1,
	TEXT("Highly experimental - Changes how recompileshaders behaves in cooked build\n")
	TEXT("0 (legacy): Gathers all visible materials in a single frame and compiles all permutations for them\n")
	TEXT("1 (default): Compile only the permutations that are requested by the renderer. Faster iteration but more prone to hitching because of MDC recaching\n")
	);

static TAutoConsoleVariable<int32> CVarODSCAcceptServerSend(
	TEXT("ODSC.AcceptServerSend"),
	1,
	TEXT("Whether this client recompiles the materials an ODSC server says were edited, which is what the Send buttons of the editor do.\n")
	TEXT("0 ignores them, which is useful while measuring so a send does not disturb a capture.\n")
	TEXT("1 (default) recompiles the edited materials and the instances that depend on them\n")
	);

static float GODSCHeartbeatSeconds = 30.0f;
static FAutoConsoleVariableRef CVarODSCHeartbeatSeconds(
	TEXT("ODSC.HeartbeatSeconds"),
	GODSCHeartbeatSeconds,
	TEXT("How often this client logs whether it is connected to the ODSC server and how many requests are pending.\n")
	TEXT("30 (default). 0 turns the periodic line off\n")
);

static int32 GODSCUseDefaultMaterialOnRecompile = 0;
static FAutoConsoleVariableRef CVarODSCUseDefaultMaterialOnRecompile(
	TEXT("ODSC.usedefaultmaterialonrecompile"),
	GODSCUseDefaultMaterialOnRecompile,
	TEXT("Indicates if the default material should be used while waiting for a shader to be compiled by ODSC\n")
	TEXT("0 (default) - use the default material only if the permutation is misssing\n")
	TEXT("1 - use the default material even if a permutation exists\n")
	TEXT("Setting to 1 can be useful when changing uniform buffer layout on some shaders (SHADER_PARAMETER_STRUCT for example) and avoid recooking.\n")
	TEXT("This won't work if the default material's layout is changed\n"),
	ECVF_RenderThreadSafe
);

FODSCManager* GODSCManager = nullptr;

class FODSCManagerAccess
{
public:
	static void ODSCLogMissedMaterials(const TArray<FString>& Args)
	{
#if WITH_ODSC && !NO_LOGGING
		if (FODSCManager::IsODSCActive())
		{
			TArray<FString> MaterialPaths;
			GODSCManager->Thread->RetrieveMissedMaterials(MaterialPaths);
			UConsole* ViewportConsole = (GEngine->GameViewport != nullptr) ? GEngine->GameViewport->ViewportConsole : nullptr;
			FConsoleOutputDevice StrOut(ViewportConsole);

			for (const FString& MaterialKey : MaterialPaths)
			{
				StrOut.CategorizedLogf(LogODSC.GetCategoryName(), ELogVerbosity::Error, TEXT("ODSC missed material: %s"), *MaterialKey);
			}
		}
#endif
	}

	// Connects to a server for the first time and starts requesting. A failed attempt leaves nothing behind, so it can be retried with another address.
	static void ODSCConnect(const TArray<FString>& Args)
	{
#if WITH_ODSC
		if (!GODSCManager)
		{
			return;
		}
		if (Args.Num() != 1)
		{
			UE_LOGF(LogODSC, Display, "Usage: ODSC.Connect <address>");
			return;
		}
		if (GODSCManager->Thread)
		{
			UE_LOGF(LogODSC, Warning, "ODSC already has a connection to %ls, ODSC.Connect can only be used once, and not at all with -odschost", *GODSCManager->Thread->GetODSCHostIP());
			return;
		}

		UE_LOGF(LogODSC, Display, "Connecting to the ODSC server at %ls", *Args[0]);
		if (!GODSCManager->ConnectToHost(Args[0], true))
		{
			UE_LOGF(LogODSC, Warning, "Could not connect to %ls, ODSC.Connect can be tried again", *Args[0]);
			return;
		}
		GODSCManager->StartRequests();
#endif
	}

	static void ODSCStart()
	{
#if WITH_ODSC
		if (GODSCManager)
		{
			GODSCManager->StartRequests();
		}
#endif
	}

	static void ODSCStop()
	{
#if WITH_ODSC
		if (GODSCManager)
		{
			GODSCManager->StopRequests();
		}
#endif
	}

	static void ODSCStatus()
	{
#if WITH_ODSC
		if (!GODSCManager || !GODSCManager->Thread)
		{
			UE_LOGF(LogODSC, Display, "ODSC is not connected, use ODSC.Connect <address>");
			return;
		}

		bool bIsConnectedToODSCServer;
		bool bHasPendingGlobalShaders;
		uint32 NumPendingMaterialsRecompile;
		uint32 NumPendingMaterialsShaders;
		GODSCManager->Thread->GetPendingShaderData(bIsConnectedToODSCServer, bHasPendingGlobalShaders, NumPendingMaterialsRecompile, NumPendingMaterialsShaders);
		UE_LOGF(LogODSC, Display, "ODSC host %ls, connected %d, started %d", *GODSCManager->Thread->GetODSCHostIP(), bIsConnectedToODSCServer ? 1 : 0, GODSCManager->IsHandlingRequests() ? 1 : 0);
#endif
	}

	static void RequestMaterialsRecompile(FODSCManager& InManager, TConstArrayView<FString> InObjectPaths);
	static void RunServerCommand(FODSCManager& InManager, FString const& InCommand);
};

// Recompiles the materials at these object paths and every instance that depends on them, because a server said they were edited.
// Only these materials are reset, unlike the RecompileShaders Material console command which resets all of them.
void FODSCManagerAccess::RequestMaterialsRecompile(FODSCManager& InManager, TConstArrayView<FString> InObjectPaths)
{
#if WITH_ODSC
	if (!InManager.IsHandlingRequests() || CVarODSCAcceptServerSend.GetValueOnGameThread() == 0)
	{
		return;
	}

	TSet<UMaterialInterface*> Targets;
	for (FString const& ObjectPath : InObjectPaths)
	{
		if (UMaterialInterface* Material = FindObject<UMaterialInterface>(nullptr, *ObjectPath))
		{
			Targets.Add(Material);
		}
	}
	if (Targets.IsEmpty())
	{
		UE_LOGF(LogODSC, Display, "Server sent %d edited material(s), none of them is loaded here", InObjectPaths.Num());
		return;
	}

	// An instance of an edited material, or of an edited instance, compiles different shaders now too.
	const TArray<UMaterialInterface*> EditedMaterials = Targets.Array();
	for (TObjectIterator<UMaterialInstance> It; It; ++It)
	{
		UMaterialInstance* Instance = *It;
		if (Targets.Contains(Instance))
		{
			continue;
		}
		for (UMaterialInterface* EditedMaterial : EditedMaterials)
		{
			if (Instance->IsDependent(EditedMaterial))
			{
				Targets.Add(Instance);
				break;
			}
		}
	}

	const EShaderPlatform ShaderPlatform = GMaxRHIShaderPlatform;
	const ERHIFeatureLevel::Type FeatureLevel = GetMaxSupportedFeatureLevel(ShaderPlatform);
	const EMaterialQualityLevel::Type QualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;
	const TArray<UMaterialInterface*> TargetMaterials = Targets.Array();

	UE_LOGF(LogODSC, Display, "Server sent %d edited material(s), recompiling %d with their instances", EditedMaterials.Num(), TargetMaterials.Num());

	InManager.ClearErrorMessage();
	InManager.Thread->AddRequest(TArray<FString>(), FString(), ShaderPlatform, FeatureLevel, QualityLevel, ODSCRecompileCommand::ResetMaterialCache);

	if (CVarODSCRecompileMode.GetValueOnAnyThread() > 0)
	{
		InManager.Thread->ResetMaterialsODSCData(ShaderPlatform, TargetMaterials);
	}
	else
	{
		TArray<FString> MaterialsToCompile;
		for (UMaterialInterface const* Material : TargetMaterials)
		{
			MaterialsToCompile.Add(Material->GetPathName());
		}
		InManager.Thread->AddRequest(MaterialsToCompile, FString(), ShaderPlatform, FeatureLevel, QualityLevel, ODSCRecompileCommand::Material);
	}
#endif
}

// Runs a RecompileShaders command because a server asked for it. Only Global, Changed and All are accepted.
void FODSCManagerAccess::RunServerCommand(FODSCManager& InManager, FString const& InCommand)
{
#if WITH_ODSC
	if (!InManager.IsHandlingRequests() || CVarODSCAcceptServerSend.GetValueOnGameThread() == 0)
	{
		return;
	}

	// A server is not allowed to run any command, only the ones that refresh shaders without taking an argument.
	if (!InCommand.Equals(TEXT("Global"), ESearchCase::IgnoreCase)
		&& !InCommand.Equals(TEXT("Changed"), ESearchCase::IgnoreCase)
		&& !InCommand.Equals(TEXT("All"), ESearchCase::IgnoreCase))
	{
		UE_LOGF(LogODSC, Warning, "Ignoring the command '%ls' from the server, only Global, Changed and All are accepted", *InCommand);
		return;
	}

	UE_LOGF(LogODSC, Display, "Server asked for RecompileShaders %ls", *InCommand);
	RecompileShaders(*InCommand, *GLog);
#endif
}

static FAutoConsoleCommand ODSCLogMissedMaterialsCmd(
	TEXT("odsc.logmissedmaterials"),
	TEXT("Logs materials that were not found by the ODSC server"),
	FConsoleCommandWithArgsDelegate::CreateStatic(&FODSCManagerAccess::ODSCLogMissedMaterials)
);

static FAutoConsoleCommand ODSCConnectCmd(
	TEXT("ODSC.Connect"),
	TEXT("ODSC.Connect <address>: connects to an ODSC server and starts requesting shaders from it. A failed attempt can be repeated, once connected it cannot be used again, and it cannot be used with -odschost. Debug view modes and Nanite visualization still need -odschost at startup"),
	FConsoleCommandWithArgsDelegate::CreateStatic(&FODSCManagerAccess::ODSCConnect)
);

static FAutoConsoleCommand ODSCStartCmd(
	TEXT("ODSC.Start"),
	TEXT("Resumes requesting shaders from the ODSC server after ODSC.Stop, and refreshes the global shaders and all loaded materials"),
	FConsoleCommandDelegate::CreateStatic(&FODSCManagerAccess::ODSCStart)
);

static FAutoConsoleCommand ODSCStopCmd(
	TEXT("ODSC.Stop"),
	TEXT("Stops requesting shaders from the ODSC server. The connection stays and shaders already received stay in use, they are not reverted to the cooked ones"),
	FConsoleCommandDelegate::CreateStatic(&FODSCManagerAccess::ODSCStop)
);

static FAutoConsoleCommand ODSCStatusCmd(
	TEXT("ODSC.Status"),
	TEXT("Logs the ODSC server address and whether it is connected and started"),
	FConsoleCommandDelegate::CreateStatic(&FODSCManagerAccess::ODSCStatus)
);

namespace ODSCManagerPrivate
{
#if WITH_ODSC
	static thread_local int32 ODSCSuspendForceRecompileCount=0;
	static thread_local FPrimitiveSceneInfo* CurrentPrimitiveSceneInfo=nullptr;
#endif
}

void FODSCManager::SetCurrentPrimitiveSceneInfo(FPrimitiveSceneInfo* PrimitiveSceneInfo)
{
#if WITH_ODSC
	ODSCManagerPrivate::CurrentPrimitiveSceneInfo = PrimitiveSceneInfo;
#endif
}

void FODSCManager::ResetCurrentPrimitiveSceneInfo()
{
#if WITH_ODSC
	ODSCManagerPrivate::CurrentPrimitiveSceneInfo = nullptr;
#endif
}

FODSCManager::FODSCManager()
	: FTSTickerObjectBase(0.0f, FTSBackgroundableTicker::GetCoreTicker())
{
	// The same argument as the ODSC server commandlet and the editor server use. The cvar is the setting, this only sets it at startup.
	FParse::Value(FCommandLine::Get(), TEXT("-odscheartbeat="), GODSCHeartbeatSeconds);

	GLoadGlobalShaderMapHook = [](EShaderPlatform Platform)
	{
		if (IsODSCActive())
		{
			UE_LOGF(LogShaders, Display, "Trying to load global shaders from ODSC ...");
			GODSCManager->TryLoadGlobalShaders(Platform);
			UE_LOGF(LogShaders, Display, "Global shaders from ODSC: %ls", GGlobalShaderMap[Platform] ? TEXT("success") : TEXT("failed"));
		}
	};

	FCoreDelegates::OnEnginePreExit.AddRaw(this, &FODSCManager::OnEnginePreExit);
	OnScreenMessagesHandle = FCoreDelegates::OnGetOnScreenMessages.AddLambda([this](TMultiMap<FCoreDelegates::EOnScreenMessageSeverity, FText >& OutMessages)
		{
			// Nothing is shown while stopped or before ODSC.Connect, the manager is idle then.
			if (IsHandlingRequests() && Thread)
			{
				FString LocalErrorMessage;
				RetrieveErrorMessage(LocalErrorMessage);
				if (!LocalErrorMessage.IsEmpty())
				{
					OutMessages.Add(FCoreDelegates::EOnScreenMessageSeverity::Error, FText::FromString(LocalErrorMessage));
				}

				bool bIsConnectedToODSCServer;
				bool bHasPendingGlobalShaders;
				uint32 NumPendingMaterialsRecompile;
				uint32 NumPendingMaterialsShaders;
				bool bHasShaderData = Thread->GetPendingShaderData(bIsConnectedToODSCServer, bHasPendingGlobalShaders, NumPendingMaterialsRecompile, NumPendingMaterialsShaders);
				if (bIsConnectedToODSCServer && bHasShaderData)
				{
					FString Message = "Recompiling shaders (";
					if (bHasPendingGlobalShaders)
					{
						Message += "global";
					}

					if (NumPendingMaterialsRecompile > 0)
					{
						Message += FString::Printf(TEXT(" %d materials"), NumPendingMaterialsRecompile);
					}

					if (NumPendingMaterialsShaders > 0)
					{
						Message += FString::Printf(TEXT("%d pipelines"), NumPendingMaterialsShaders);
					}

					Message += ")";
					OutMessages.Add(FCoreDelegates::EOnScreenMessageSeverity::Info, FText::FromString(Message));
				}
				else if (!bIsConnectedToODSCServer)
				{
					OutMessages.Add(FCoreDelegates::EOnScreenMessageSeverity::Error, FText::FromString(FString::Printf(TEXT("Not connected to %s"), *Thread->GetODSCHostIP())));
				}
			}
		}
	);

	// With -odschost the thread is created at boot and keeps retrying a lost connection, without it ODSC.Connect does this later.
	if (IsODSCEnabled())
	{
		FString Host;
		FParse::Value(FCommandLine::Get(), TEXT("-odschost="), Host);
		if (ConnectToHost(Host, false))
		{
			bAcceptingRequests.store(true, std::memory_order_release);
		}
	}
}

bool FODSCManager::ConnectToHost(FString const& InHost, bool bRequireConnection)
{
	if (Thread)
	{
		return false;
	}

	// The constructor connects before the thread runs, and nothing else can see this object yet.
	FODSCThread* NewThread = new FODSCThread(InHost);
	if (bRequireConnection && !NewThread->HasServerConnection())
	{
		delete NewThread;
		return false;
	}

	NewThread->StartThread();
	Thread = NewThread;
	return true;
}

void FODSCManager::StartRequests()
{
	if (!Thread)
	{
		UE_LOGF(LogODSC, Warning, "ODSC is not connected, use ODSC.Connect <address> first");
		return;
	}
	if (IsHandlingRequests())
	{
		UE_LOGF(LogODSC, Display, "ODSC is already started");
		return;
	}

	// The flag comes first because RecompileShaders only sends requests, and TryLoadGlobalShaders asserts, while ODSC is active.
	bAcceptingRequests.store(true, std::memory_order_release);

	// Everything loaded so far came from the cooked data, so ask the server for the global shaders and for every loaded material.
	UE_LOGF(LogODSC, Display, "ODSC started, requesting global and changed shaders from %ls", *Thread->GetODSCHostIP());
#if WITH_ODSC
	RecompileShaders(TEXT("Global"), *GLog);
	RecompileShaders(TEXT("Changed"), *GLog);
#endif
}

void FODSCManager::StopRequests()
{
	if (!IsHandlingRequests())
	{
		UE_LOGF(LogODSC, Display, "ODSC is not started");
		return;
	}

	bAcceptingRequests.store(false, std::memory_order_release);
	UE_LOGF(LogODSC, Display, "ODSC stopped, shaders already received stay in use");
}

FODSCManager::~FODSCManager()
{
	if (OnScreenMessagesHandle.IsValid())
	{
		FCoreDelegates::OnGetOnScreenMessages.Remove(OnScreenMessagesHandle);
	}

	FCoreDelegates::OnEnginePreExit.RemoveAll(this);
	GLoadGlobalShaderMapHook = nullptr;
	StopThread();
}

void FODSCManager::OnEnginePreExit()
{
	// Render and task threads can still be inside AddThreadedShaderPipelineRequest here, so stop accepting and stop the
	// worker, but leave the object alive. The destructor deletes it in AppPreExit, after the final render flush.
	bAcceptingRequests.store(false, std::memory_order_release);
	if (Thread)
	{
		Thread->StopThread();
	}
}

void FODSCManager::StopThread()
{
	bAcceptingRequests.store(false, std::memory_order_release);
	if (Thread)
	{
		Thread->StopThread();
		delete Thread;
		Thread = nullptr;
	}
}

bool FODSCManager::Tick(float DeltaSeconds)
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_FODSCManager_Tick);

	if (IsHandlingRequests())
	{
		Thread->Wakeup();

		TArray<FODSCMessageHandler*> CompletedThreadedRequests;
		Thread->GetCompletedRequests(CompletedThreadedRequests);

		bool bFlushAsyncLoading = HasAsyncLoadingInstances();

		if (CompletedThreadedRequests.Num() && bFlushAsyncLoading)
		{
			FlushAsyncLoading();
		}

		// Finish and remove any completed requests
		for (FODSCMessageHandler* CompletedRequest : CompletedThreadedRequests)
		{
			check(CompletedRequest);
			ProcessCookOnTheFlyShaders(false, CompletedRequest->GetMeshMaterialMaps(), CompletedRequest->GetMaterialsToLoad(), CompletedRequest->GetGlobalShaderMap(), CompletedRequest->GetShaderPlatform());
			delete CompletedRequest;
		}

		TArray<FString> ServerCommands;
		TArray<FString> ChangedMaterialPaths;
		Thread->GetChangedShaders(ServerCommands, ChangedMaterialPaths);
		for (FString const& ServerCommand : ServerCommands)
		{
			FODSCManagerAccess::RunServerCommand(*this, ServerCommand);
		}
		if (!ChangedMaterialPaths.IsEmpty())
		{
			FODSCManagerAccess::RequestMaterialsRecompile(*this, ChangedMaterialPaths);
		}

		// The connect line is logged once and scrolls away, so repeat the state, which also shows a client that never got connected.
		const double HeartbeatNow = FPlatformTime::Seconds();
		if (LastHeartbeatTime == 0.0)
		{
			LastHeartbeatTime = HeartbeatNow;
		}
		else if (GODSCHeartbeatSeconds > 0.0f && HeartbeatNow - LastHeartbeatTime >= GODSCHeartbeatSeconds)
		{
			bool bIsConnectedToODSCServer;
			bool bHasPendingGlobalShaders;
			uint32 NumPendingMaterialsRecompile;
			uint32 NumPendingMaterialsShaders;
			Thread->GetPendingShaderData(bIsConnectedToODSCServer, bHasPendingGlobalShaders, NumPendingMaterialsRecompile, NumPendingMaterialsShaders);
			UE_LOGF(LogODSC, Display, "ODSC client %ls %ls, pending: global %d, %u material(s), %u pipeline(s)",
				bIsConnectedToODSCServer ? TEXT("connected to") : TEXT("NOT connected to"), *Thread->GetODSCHostIP(), bHasPendingGlobalShaders ? 1 : 0, NumPendingMaterialsRecompile, NumPendingMaterialsShaders);
			LastHeartbeatTime = HeartbeatNow;
		}
	}

	// Keep ticking while stopped or not connected yet, ODSC.Start and ODSC.Connect turn it on later and the ticker is never added again.
	return true;
}

void FODSCManager::AddThreadedRequest(
	const TArray<FString>& MaterialsToCompile,
	const FString& ShaderTypesToLoad,
	EShaderPlatform ShaderPlatform,
	ERHIFeatureLevel::Type FeatureLevel,
	EMaterialQualityLevel::Type QualityLevel,
	ODSCRecompileCommand RecompileCommandType,
	const FString& RequestedMaterialName,
	const FShaderCompilerFlags& ExtraCompilerFlags
)
{
	if (IsHandlingRequests())
	{
		ClearErrorMessage();

		Thread->AddRequest(TArray<FString>(), FString(), ShaderPlatform, FeatureLevel, QualityLevel, ODSCRecompileCommand::ResetMaterialCache);

		if ((RecompileCommandType == ODSCRecompileCommand::Material || RecompileCommandType == ODSCRecompileCommand::Changed)
			&& (CVarODSCRecompileMode.GetValueOnAnyThread() > 0))
		{
			Thread->ResetMaterialsODSCData(ShaderPlatform);

			// Rendering commands got flushed by ResetMaterialsODSCData
			MaterialNameToRecompile = FName(*RequestedMaterialName);	
			
			// when we ask for "changed", we want both materials and global
			if (RecompileCommandType == ODSCRecompileCommand::Changed)
			{
				Thread->AddRequest(TArray<FString>(), FString(), ShaderPlatform, FeatureLevel, QualityLevel, ODSCRecompileCommand::Changed, ExtraCompilerFlags);
			}
		}
		else
		{
			Thread->AddRequest(MaterialsToCompile, ShaderTypesToLoad, ShaderPlatform, FeatureLevel, QualityLevel, RecompileCommandType, ExtraCompilerFlags);
		}
	}
}

void FODSCManager::AddThreadedShaderPipelineRequest(
	EShaderPlatform ShaderPlatform,
	ERHIFeatureLevel::Type FeatureLevel,
	EMaterialQualityLevel::Type QualityLevel,
	const FMaterial* Material,
	const FString& VertexFactoryName,
	const FString& PipelineName,
	const TArray<FString>& ShaderTypeNames,
	int32 PermutationId,
	const TArray<FShaderId>& RequestShaderIds)
{
#if WITH_ODSC
	// Testing ODSCManagerPrivate::ODSCSuspendForceRecompileCount since a map from ODSC may actually be in use and we request PSO precaching
	if (IsHandlingRequests() && ODSCManagerPrivate::ODSCSuspendForceRecompileCount == 0)
	{
		Thread->AddShaderPipelineRequest(ShaderPlatform, FeatureLevel, QualityLevel, Material, ODSCManagerPrivate::CurrentPrimitiveSceneInfo, VertexFactoryName, PipelineName, ShaderTypeNames, PermutationId, RequestShaderIds);
	}
#endif
}

bool FODSCManager::IsODSCEnabled()
{
	FString Host;
	const bool bODSCEnabled = FParse::Value(FCommandLine::Get(), TEXT("-odschost="), Host);

	if (IsRunningCookOnTheFly() || bODSCEnabled)
	{
		return true;
	}
	return false;
}

void FODSCManager::RegisterMaterialInstance(const UMaterialInstance* MaterialInstance)
{
	if (IsODSCActive() && MaterialInstance->HasAnyInternalFlags(EInternalObjectFlags_AsyncLoading))
	{
		FScopeLock Lock(&GODSCManager->MaterialInstancesCachedUniformExpressionsCS);
		TWeakObjectPtr<const UMaterialInstance>& MaterialInstanceSoftPtr = GODSCManager->MaterialInstancesCachedUniformExpressions.FindOrAdd(MaterialInstance);
		MaterialInstanceSoftPtr = TWeakObjectPtr<const UMaterialInstance>(MaterialInstance);
	}
} 

void FODSCManager::UnregisterMaterialInstance(const UMaterialInstance* MaterialInstance)
{
	if (GODSCManager != nullptr)
	{
		FScopeLock Lock(&GODSCManager->MaterialInstancesCachedUniformExpressionsCS);
		GODSCManager->MaterialInstancesCachedUniformExpressions.Remove(MaterialInstance);
	}
}

bool FODSCManager::HasAsyncLoadingInstances()
{
	FScopeLock Lock(&MaterialInstancesCachedUniformExpressionsCS);

	bool bHasAsyncLoadingInstances = false;
	for (auto Iter = MaterialInstancesCachedUniformExpressions.CreateIterator(); Iter; ++Iter)
	{
		const UMaterialInstance* MI = Iter.Value().Get();

		if (MI == nullptr || !MI->HasAnyInternalFlags(EInternalObjectFlags_AsyncLoading))
		{
			Iter.RemoveCurrent();
			continue;
		}

		bHasAsyncLoadingInstances = true;
	}

	return bHasAsyncLoadingInstances;
}


void FODSCManager::SuspendODSCForceRecompile()
{
#if WITH_ODSC
	check(ODSCManagerPrivate::ODSCSuspendForceRecompileCount >= 0);
	++ODSCManagerPrivate::ODSCSuspendForceRecompileCount;
#endif
}

void FODSCManager::ResumeODSCForceRecompile()
{
#if WITH_ODSC
	--ODSCManagerPrivate::ODSCSuspendForceRecompileCount;
	check(ODSCManagerPrivate::ODSCSuspendForceRecompileCount >= 0);
#endif
}

bool FODSCManager::ShouldForceRecompileInternal(const FMaterialShaderMap* MaterialShaderMap, const FMaterial* Material)
{
#if WITH_ODSC
	if (!FPlatformProperties::RequiresCookedData() || CVarODSCRecompileMode.GetValueOnAnyThread() == 0  || ODSCManagerPrivate::ODSCSuspendForceRecompileCount > 0)
	{
		return false;
	}

	if (MaterialShaderMap->IsFromODSC())
	{
		return false;
	}

	if (Material->IsDefaultMaterial() && !Material->IsLightFunction())
	{
		return false;
	}

	// A material a server said was edited is marked directly, whatever the last RecompileShaders Material command named.
	// This has to come before the cook on the fly check below, which otherwise keeps the cooked shaders of a client that never ran such a command.
	if ((EODSCMetaDataType)Material->GetODSCMetaData() == EODSCMetaDataType::IsDependentOnMaterialName)
	{
		return true;
	}

	if (!MaterialNameToRecompile.IsNone())
	{
		EODSCMetaDataType ODSCMetaData = (EODSCMetaDataType)Material->GetODSCMetaData();

		// No locking on the material ODSC metadata: the dependency chain/material names are not supposed to be changing on a per frame basis
		if (ODSCMetaData == EODSCMetaDataType::Default)
		{
			UMaterialInterface* EngineMaterialInterface = Material->GetMaterialInterface();
			TSet<UMaterialInterface*> MaterialDependencies;
			EngineMaterialInterface->GetDependencies(MaterialDependencies);

			bool bHasDependencies = false;
			for (auto Iter : MaterialDependencies)
			{
				UMaterialInterface* MIDep = Iter;
				if (MIDep && MIDep->GetFName() == MaterialNameToRecompile)
				{
					bHasDependencies = true;
				}
			}

			ODSCMetaData = (bHasDependencies) ? EODSCMetaDataType::IsDependentOnMaterialName : EODSCMetaDataType::IsNotDependentOnMaterialName;
			Material->SetODSCMetaData((uint8)ODSCMetaData);
		}
		return ODSCMetaData == EODSCMetaDataType::IsDependentOnMaterialName;
	}

	// when running with cook on the fly there are full shader-maps built by the cooker already
	// ODSC will only occur for this material if a shader is missing or changed
	if (IsRunningCookOnTheFly())
	{
		return false;	
	}

	return true;
#else
	return false;
#endif
}

bool FODSCManager::CheckIfRequestAlreadySent(const TArray<FShaderId>& RequestShaderIds, const FMaterial* Material) const
{
	if (IsHandlingRequests())
	{
		return Thread->CheckIfRequestAlreadySent(RequestShaderIds, Material);
	}
	return false;
}

void FODSCManager::UnregisterMaterialName(const FMaterial* Material)
{
	if (IsODSCActive())
	{
		GODSCManager->Thread->UnregisterMaterialName(Material);
	}
}

void FODSCManager::RegisterMaterialShaderMaps(const FString& MaterialName, const TArray<TRefCountPtr<FMaterialShaderMap>>& LoadedShaderMaps)
{
	if (IsODSCActive())
	{
		GODSCManager->Thread->RegisterMaterialShaderMaps(MaterialName, LoadedShaderMaps);
	}
}

FMaterialShaderMap* FODSCManager::FindMaterialShaderMap(const FString& MaterialName, const FMaterialShaderMapId& ShaderMapId)
{
	if (IsODSCActive())
	{
		return GODSCManager->Thread->FindMaterialShaderMap(MaterialName, ShaderMapId);
	}
	return nullptr;
}

void FODSCManager::TryLoadGlobalShaders(EShaderPlatform ShaderPlatform)
{
	check(IsODSCActive());
	ERHIFeatureLevel::Type TargetFeatureLevel = GetMaxSupportedFeatureLevel(ShaderPlatform);
	const EMaterialQualityLevel::Type ActiveQualityLevel = GetCachedScalabilityCVars().MaterialQualityLevel;
	Thread->AddRequest(TArray<FString>(), FString(), ShaderPlatform, TargetFeatureLevel, ActiveQualityLevel, ODSCRecompileCommand::Changed);
	Thread->Wakeup();
	Thread->WaitUntilAllRequestsDone();
	TArray<FODSCMessageHandler*> CompletedThreadedRequests;
	Thread->GetCompletedRequests(CompletedThreadedRequests);
	// Finish and remove any completed requests
	for (FODSCMessageHandler* CompletedRequest : CompletedThreadedRequests)
	{
		check(CompletedRequest);
		ProcessCookOnTheFlyShaders(false, CompletedRequest->GetMeshMaterialMaps(), CompletedRequest->GetMaterialsToLoad(), CompletedRequest->GetGlobalShaderMap(), CompletedRequest->GetShaderPlatform());
		delete CompletedRequest;
	}
}

void FODSCManager::ReportODSCError(const FString& InErrorMessage)
{
	if (GODSCManager && !InErrorMessage.IsEmpty())
	{
		FScopeLock Lock(&GODSCManager->ErrorMessageCS);
		GODSCManager->ErrorMessage += InErrorMessage;
		GODSCManager->ErrorMessage += FString("\n");
	}
}

bool FODSCManager::UseDefaultMaterialOnRecompile()
{
	return GODSCUseDefaultMaterialOnRecompile > 0;
}

void FODSCManager::RetrieveErrorMessage(FString& OutErrorMessage)
{
	FScopeLock Lock(&ErrorMessageCS);
	OutErrorMessage = ErrorMessage;
}

void FODSCManager::ClearErrorMessage()
{
	FScopeLock Lock(&ErrorMessageCS);
	ErrorMessage.Empty();
}
