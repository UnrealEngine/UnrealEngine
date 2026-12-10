// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ODSCEditorServer.h"

#include "Algo/AllOf.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "CookOnTheSide/CookLog.h"
#include "Editor.h"
#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Framework/Commands/UICommandList.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "MaterialEditor/MaterialEditorInstanceConstant.h"
#include "MaterialEditor/PreviewMaterial.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInterface.h"
#include "MaterialShared.h"
#include "Misc/App.h"
#include "Misc/Char.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "RHIShaderPlatform.h"
#include "Styling/AppStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "ToolMenus.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "Toolkits/AssetEditorToolkitMenuContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ODSCEditorServer)

#define LOCTEXT_NAMESPACE "ODSCEditorServer"

namespace UE::Cook::ODSCEditorServer
{

static TAutoConsoleVariable<FString> CVarServerPlatforms(
	TEXT("ODSC.Server.Platforms"),
	TEXT(""),
	TEXT("Platforms the editor's ODSC server accepts clients from, separated by + or a comma, for example PS5+Windows. Used when the server is started without platforms, such as from the toolbar. Empty or All accepts every platform, each prepared when its first client connects."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarServerHeartbeatSeconds(
	TEXT("ODSC.Server.HeartbeatSeconds"),
	30.0f,
	TEXT("How often the editor's ODSC server logs where it listens and how many clients are connected.\n")
	TEXT("0 turns the periodic line off.\n")
	TEXT("-odscheartbeat=<seconds> on the command line sets it at startup."),
	ECVF_Default);

static UODSCEditorServerSubsystem* GetSubsystem()
{
	return GEditor ? GEditor->GetEditorSubsystem<UODSCEditorServerSubsystem>() : nullptr;
}

static void SplitPlatformNames(FString InPlatformList, TArray<FString>& OutPlatformNames)
{
	InPlatformList.ReplaceInline(TEXT(","), TEXT("+"));
	InPlatformList.ParseIntoArray(OutPlatformNames, TEXT("+"), /*bCullEmpty*/ true);
}

/** Reads a port number, and says so when the text is not one. */
static bool TryParsePort(FString const& InText, int32& OutPort)
{
	const int32 Port = InText.Len() <= 5 && Algo::AllOf(InText, FChar::IsDigit) ? FCString::Atoi(*InText) : 0;
	if (Port < 1 || Port > 65535)
	{
		UE_LOGF(LogCook, Warning, "'%ls' is not a valid ODSC server port", *InText);
		return false;
	}
	OutPort = Port;
	return true;
}

/** An asset the user can edit, as opposed to the transient copies and previews the material editors compile all the time. */
static bool IsEditableAsset(UObject const* InAsset)
{
	return InAsset
		&& !InAsset->HasAnyFlags(RF_Transient | RF_ClassDefaultObject | RF_ArchetypeObject)
		&& InAsset->GetOutermost() != GetTransientPackage()
		&& !InAsset->IsA<UPreviewMaterial>();
}

/**
 * Hash of what decides which shaders an asset needs: the shader map id, which covers the graph, the static parameters, the base
 * property overrides and the parent. It does not cover parameter values, so a value only edit leaves it unchanged. This is the same
 * question the editor asks to decide whether to recompile, but it can be asked without waiting for a compile to finish.
 */
static bool GetShaderMapHash(UMaterialInterface const* InMaterial, uint64& OutHash)
{
	const FMaterialResource* const Resource = InMaterial->GetMaterialResource(GMaxRHIShaderPlatform);
	if (!Resource)
	{
		return false;
	}

	FMaterialShaderMapId ShaderMapId;
	Resource->BuildShaderMapId(ShaderMapId, nullptr);
	OutHash = ShaderMapId.GetMaterialHash(/*bWithStaticParameters*/ true);
	return true;
}

/**
 * Turns an argument of ODSC.Server.Send into object paths. An object path is used as it is, a package path means the asset of the same
 * name, and anything else is an asset name that is looked up in the asset registry, which can match several materials or functions.
 */
static void ResolveMaterialArgument(FString const& InArg, TArray<FString>& OutObjectPaths)
{
	if (InArg.StartsWith(TEXT("/")))
	{
		OutObjectPaths.AddUnique(InArg.Contains(TEXT(".")) ? InArg : InArg + TEXT(".") + FPackageName::GetShortName(InArg));
		return;
	}

	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	int32 NumFound = 0;
	for (UClass const* const AssetBaseClass : { UMaterialInterface::StaticClass(), UMaterialFunctionInterface::StaticClass() })
	{
		TArray<FAssetData> Assets;
		AssetRegistry.GetAssetsByClass(AssetBaseClass->GetClassPathName(), Assets, /*bSearchSubClasses*/ true);
		for (FAssetData const& Asset : Assets)
		{
			if (Asset.AssetName.ToString().Equals(InArg, ESearchCase::IgnoreCase))
			{
				OutObjectPaths.AddUnique(Asset.GetObjectPathString());
				++NumFound;
			}
		}
	}

	if (NumFound == 0)
	{
		UE_LOGF(LogCook, Warning, "ODSC.Server.Send found no material or material function named '%ls'", *InArg);
	}
	else if (NumFound > 1)
	{
		UE_LOGF(LogCook, Display, "ODSC.Server.Send found %d assets named '%ls' and sends all of them", NumFound, *InArg);
	}
}

/**
 * Adds the materials, and the instances with material layers, that use a material function, directly or through other functions and
 * function instances. Found in the asset registry so that none of them has to be loaded.
 */
static void CollectDependentMaterials(const FName InFunctionPackage, TSet<FName>& InOutVisitedPackages, TSet<FString>& OutObjectPaths)
{
	if (InOutVisitedPackages.Contains(InFunctionPackage))
	{
		return;
	}
	InOutVisitedPackages.Add(InFunctionPackage);

	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	TArray<FName> ReferencerPackages;
	AssetRegistry.GetReferencers(InFunctionPackage, ReferencerPackages, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Hard);
	for (const FName ReferencerPackage : ReferencerPackages)
	{
		TArray<FAssetData> Assets;
		AssetRegistry.GetAssetsByPackageName(ReferencerPackage, Assets);
		for (FAssetData const& Asset : Assets)
		{
			UClass const* const AssetClass = Asset.GetClass();
			if (!AssetClass)
			{
				continue;
			}

			if (AssetClass->IsChildOf(UMaterialInterface::StaticClass()))
			{
				OutObjectPaths.Add(Asset.GetObjectPathString());
			}
			else if (AssetClass->IsChildOf(UMaterialFunctionInterface::StaticClass()))
			{
				CollectDependentMaterials(ReferencerPackage, InOutVisitedPackages, OutObjectPaths);
			}
		}
	}
}

static FAutoConsoleCommand StartCommand(
	TEXT("ODSC.Server.Start"),
	TEXT("Starts the ODSC server inside the editor. Arguments: [Platform[+Platform]] [Port=N]. Without platforms the ODSC.Server.Platforms console variable is used, then every platform."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](TArray<FString> const& InArgs)
	{
		UODSCEditorServerSubsystem* const Subsystem = GetSubsystem();
		if (!Subsystem)
		{
			UE_LOGF(LogCook, Warning, "The ODSC server needs the editor");
			return;
		}

		TArray<FString> PlatformNames;
		int32 Port = INDEX_NONE;
		for (FString const& Arg : InArgs)
		{
			FString PortText;
			if (FParse::Value(*Arg, TEXT("Port="), PortText))
			{
				if (!TryParsePort(PortText, Port))
				{
					return;
				}
			}
			else
			{
				SplitPlatformNames(Arg, PlatformNames);
			}
		}
		Subsystem->StartServer(PlatformNames, Port);
	}));

static FAutoConsoleCommand StopCommand(
	TEXT("ODSC.Server.Stop"),
	TEXT("Stops the ODSC server running inside the editor."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		if (UODSCEditorServerSubsystem* const Subsystem = GetSubsystem())
		{
			Subsystem->StopServer();
		}
	}));

static FAutoConsoleCommand StatusCommand(
	TEXT("ODSC.Server.Status"),
	TEXT("Logs the state of the ODSC server running inside the editor."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		if (UODSCEditorServerSubsystem* const Subsystem = GetSubsystem())
		{
			Subsystem->LogStatus();
		}
	}));

static FAutoConsoleCommand SendCommand(
	TEXT("ODSC.Server.Send"),
	TEXT("Tells every client of the editor's ODSC server to update shaders, like RecompileShaders does on a client. ")
	TEXT("Global, Changed and All make the clients run RecompileShaders with that argument. ")
	TEXT("Anything else is a material, or a material function, given as an asset name or an object path such as /Game/Materials/M_Wall.M_Wall, ")
	TEXT("and makes the clients recompile it and the instances that depend on it. Several can be given."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](TArray<FString> const& InArgs)
	{
		if (UODSCEditorServerSubsystem* const Subsystem = GetSubsystem())
		{
			Subsystem->SendFromConsole(InArgs);
		}
	}));

static FAutoConsoleCommand SendOnApplyCommand(
	TEXT("ODSC.Server.SendOnApply"),
	TEXT("Sets whether the editor's ODSC server sends an edited material to the clients by itself when the edit changes its shaders. Without an argument logs the setting. Persisted per project. Argument: 0 or 1."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](TArray<FString> const& InArgs)
	{
		UODSCEditorServerSubsystem* const Subsystem = GetSubsystem();
		if (!Subsystem)
		{
			return;
		}

		if (!InArgs.IsEmpty())
		{
			Subsystem->SetSendOnApply(FCString::ToBool(*InArgs[0]));
		}
		UE_LOGF(LogCook, Display, "ODSC send on apply is %ls", Subsystem->GetSendOnApply() ? TEXT("on") : TEXT("off"));
	}));

} // namespace UE::Cook::ODSCEditorServer

void UODSCEditorServerSubsystem::Initialize(FSubsystemCollectionBase& InCollection)
{
	Super::Initialize(InCollection);

	GConfig->GetBool(TEXT("ODSCEditorServer"), TEXT("bSendOnApply"), bSendOnApply, GEditorPerProjectIni);

	float CommandLineHeartbeatSeconds = 0.0f;
	if (FParse::Value(FCommandLine::Get(), TEXT("odscheartbeat="), CommandLineHeartbeatSeconds))
	{
		UE::Cook::ODSCEditorServer::CVarServerHeartbeatSeconds.AsVariable()->Set(CommandLineHeartbeatSeconds, ECVF_SetByCommandline);
	}

	if (!IsRunningCommandlet())
	{
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateUObject(this, &UODSCEditorServerSubsystem::RegisterToolbars));
	}

	FString UnusedValue;
	if (FParse::Param(FCommandLine::Get(), TEXT("EditorODSCServer")) || FParse::Value(FCommandLine::Get(), TEXT("EditorODSCServer="), UnusedValue))
	{
		// The editor is not ready to compile for other platforms until its own startup is done, which the first tick follows.
		StartupTickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float)
			{
				StartFromCommandLine();
				return false;
			}));
	}
}

void UODSCEditorServerSubsystem::Deinitialize()
{
	FTSTicker::GetCoreTicker().RemoveTicker(StartupTickerHandle);
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);
	StopServer();

	Super::Deinitialize();
}

bool UODSCEditorServerSubsystem::StartServer(TArray<FString> const& InPlatformNames, const int32 InPort)
{
	using namespace UE::Cook;

	if (Server.IsValid())
	{
		UE_LOGF(LogCook, Warning, "The ODSC server is already running on %ls, stop it first", *Server->GetListenAddress());
		return false;
	}

	// An editor that cannot render builds no global shader maps, so every client would get an empty one and refuse it.
	if (!FApp::CanEverRender())
	{
		UE_LOGF(LogCook, Error, "The ODSC server was not started, this editor does not render (-nullrhi) so it has no global shaders to serve. Start the editor with a graphics RHI, -RenderOffScreen avoids the window");
		return false;
	}

	TArray<FString> PlatformNames = InPlatformNames;
	if (PlatformNames.IsEmpty())
	{
		ODSCEditorServer::SplitPlatformNames(ODSCEditorServer::CVarServerPlatforms.GetValueOnGameThread(), PlatformNames);
	}

	// No platforms, or All, accepts every platform. Each is prepared when its first client asks, so the editor does not stall to
	// warm platforms nobody uses. Naming platforms restricts the server to them and prepares them now.
	const bool bAllPlatforms = PlatformNames.IsEmpty() || PlatformNames.ContainsByPredicate(
		[](FString const& InPlatformName)
		{
			return InPlatformName.Equals(TEXT("All"), ESearchCase::IgnoreCase);
		});

	FODSCServerOptions Options;
	Options.Port = InPort;
	Options.bHostedInEditor = true;
	if (!bAllPlatforms)
	{
		ITargetPlatformManagerModule& TargetPlatformManager = GetTargetPlatformManagerRef();
		for (FString const& PlatformName : PlatformNames)
		{
			ITargetPlatform* const TargetPlatform = TargetPlatformManager.FindTargetPlatform(PlatformName);
			if (!TargetPlatform)
			{
				UE_LOGF(LogCook, Warning, "The ODSC server skips the unknown platform '%ls'", *PlatformName);
				continue;
			}
			Options.TargetPlatforms.AddUnique(TargetPlatform);
		}
		if (Options.TargetPlatforms.IsEmpty())
		{
			UE_LOGF(LogCook, Error, "The ODSC server was not started, none of the requested platforms is available");
			return false;
		}
	}

	TArray<FString> StartedPlatformNames;
	if (bAllPlatforms)
	{
		StartedPlatformNames.Add(TEXT("all platforms"));
	}
	for (ITargetPlatform const* TargetPlatform : Options.TargetPlatforms)
	{
		StartedPlatformNames.Add(TargetPlatform->PlatformName());
	}

	TArray<ITargetPlatform*> PlatformsToWarm = Options.TargetPlatforms;
	TUniquePtr<FODSCServer> NewServer = MakeUnique<FODSCServer>(MoveTemp(Options));
	NewServer->WarmGlobalShaders(PlatformsToWarm);
	if (!NewServer->Start())
	{
		return false;
	}

	Server = MoveTemp(NewServer);
	ServerPlatformNames = MoveTemp(StartedPlatformNames);
	LastHeartbeatTime = FPlatformTime::Seconds();
	LastLoggedConnections = 0;
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UODSCEditorServerSubsystem::TickServer));
	BindEditTracking();

	// Requests run on the game thread, and a backgrounded editor ticks about once a second. The client is usually the focused window, so
	// without this every request would wait out a throttled frame. The user's own throttling setting is left alone.
	if (GEditor)
	{
		ThrottleOptOutHandle = GEditor->ShouldDisableCPUThrottlingDelegates.Add_GetRef(
			UEditorEngine::FShouldDisableCPUThrottling::CreateWeakLambda(this, [this]()
				{
					return Server.IsValid() && Server->NumConnections() > 0;
				})).GetHandle();
	}

	UE_LOGF(LogCook, Display, "The ODSC server runs inside the editor for %ls", *FString::Join(ServerPlatformNames, TEXT(", ")));
	return true;
}

void UODSCEditorServerSubsystem::StopServer()
{
	if (!Server.IsValid())
	{
		return;
	}

	FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
	TickerHandle.Reset();
	UnbindEditTracking();

	if (ThrottleOptOutHandle.IsValid() && GEditor)
	{
		GEditor->ShouldDisableCPUThrottlingDelegates.RemoveAll(
			[this](UEditorEngine::FShouldDisableCPUThrottling const& InDelegate)
			{
				return InDelegate.GetHandle() == ThrottleOptOutHandle;
			});
	}
	ThrottleOptOutHandle.Reset();

	UE_LOGF(LogCook, Display, "Shutting down the ODSC server inside the editor");
	Server.Reset();
	ServerPlatformNames.Reset();
}

bool UODSCEditorServerSubsystem::IsServerRunning() const
{
	return Server.IsValid();
}

void UODSCEditorServerSubsystem::SetSendOnApply(const bool bInSendOnApply)
{
	bSendOnApply = bInSendOnApply;
	GConfig->SetBool(TEXT("ODSCEditorServer"), TEXT("bSendOnApply"), bSendOnApply, GEditorPerProjectIni);
	if (!bSendOnApply)
	{
		EditedPaths.Reset();
		PathsToSend.Reset();
	}
}

int32 UODSCEditorServerSubsystem::SendMaterials(TConstArrayView<FString> InObjectPaths)
{
	if (!Server.IsValid() || InObjectPaths.IsEmpty())
	{
		return 0;
	}

	// A client keeps no reference to the functions its materials were built from, so a function is sent as the materials that use it.
	// The registry answers without loading them. A material that the client has not loaded is skipped there, and one the editor has not
	// loaded is loaded by the server when a client asks for its shaders.
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	TSet<FString> MaterialPaths;
	TSet<FName> VisitedFunctionPackages;
	for (FString const& ObjectPath : InObjectPaths)
	{
		const FSoftObjectPath SoftObjectPath(ObjectPath);
		UClass const* const AssetClass = AssetRegistry.GetAssetByObjectPath(SoftObjectPath).GetClass();
		if (AssetClass && AssetClass->IsChildOf(UMaterialFunctionInterface::StaticClass()))
		{
			const int32 NumBefore = MaterialPaths.Num();
			UE::Cook::ODSCEditorServer::CollectDependentMaterials(SoftObjectPath.GetLongPackageFName(), VisitedFunctionPackages, MaterialPaths);
			UE_LOGF(LogCook, Display, "Material function %ls is used by %d material(s) and instance(s)", *ObjectPath, MaterialPaths.Num() - NumBefore);
		}
		else
		{
			MaterialPaths.Add(ObjectPath);
		}
	}

	if (MaterialPaths.IsEmpty())
	{
		return 0;
	}

	// Applying a function recompiles the materials that use it, which marks them as edited.
	// They are sent here, so the next tick must not judge them as changed and send them again.
	for (FString const& MaterialPath : MaterialPaths)
	{
		RecordSent(MaterialPath);
	}

	const TArray<FString> PathsToBroadcast = MaterialPaths.Array();
	const int32 NumClients = Server->BroadcastShadersChanged(FString(), PathsToBroadcast);
	UE_LOGF(LogCook, Display, "Sent %d edited material(s), first %ls, to %d ODSC client(s)", PathsToBroadcast.Num(), *PathsToBroadcast[0], NumClients);
	return NumClients;
}

int32 UODSCEditorServerSubsystem::SendShaderCommand(FString const& InCommand)
{
	if (!Server.IsValid())
	{
		return 0;
	}

	const int32 NumClients = Server->BroadcastShadersChanged(InCommand, TConstArrayView<FString>());
	UE_LOGF(LogCook, Display, "Asked %d ODSC client(s) to run RecompileShaders %ls", NumClients, *InCommand);
	return NumClients;
}

void UODSCEditorServerSubsystem::SendFromConsole(TArray<FString> const& InArgs)
{
	if (!Server.IsValid())
	{
		UE_LOGF(LogCook, Warning, "ODSC.Server.Send needs the ODSC server to run, start it with ODSC.Server.Start");
		return;
	}

	TArray<FString> Commands;
	TArray<FString> ObjectPaths;
	for (FString const& Arg : InArgs)
	{
		if (Arg.Equals(TEXT("Global"), ESearchCase::IgnoreCase) || Arg.Equals(TEXT("Changed"), ESearchCase::IgnoreCase) || Arg.Equals(TEXT("All"), ESearchCase::IgnoreCase))
		{
			Commands.AddUnique(Arg);
		}
		else
		{
			UE::Cook::ODSCEditorServer::ResolveMaterialArgument(Arg, ObjectPaths);
		}
	}

	if (Commands.IsEmpty() && ObjectPaths.IsEmpty())
	{
		UE_LOGF(LogCook, Display, "Usage: ODSC.Server.Send Global | Changed | All | <material or function name or object path>...");
		return;
	}

	for (FString const& Command : Commands)
	{
		SendShaderCommand(Command);
	}
	if (!ObjectPaths.IsEmpty())
	{
		SendAndRecord(ObjectPaths);
	}
}

void UODSCEditorServerSubsystem::LogStatus() const
{
	if (!Server.IsValid())
	{
		UE_LOGF(LogCook, Display, "The ODSC server inside the editor is not running");
		return;
	}
	UE_LOGF(LogCook, Display, "The ODSC server inside the editor listens on %ls for %ls, %d client(s) connected",
		*Server->GetListenAddress(), *FString::Join(ServerPlatformNames, TEXT(", ")), Server->NumConnections());
}

bool UODSCEditorServerSubsystem::TickServer(float InDeltaTime)
{
	if (!Server.IsValid())
	{
		return true;
	}

	// A client sends its requests one at a time, but several clients or batches can be waiting, and each waits a whole frame otherwise.
	while (Server->ProcessPendingRequest() != UE::Cook::EODSCServerRequestResult::None)
	{
	}

	CollectChangedMaterials();

	if (!PathsToSend.IsEmpty())
	{
		SendMaterials(PathsToSend.Array());
		PathsToSend.Reset();
	}

	// The start line scrolls away, so repeat the status with the client count, and log at once when the count changes.
	const double HeartbeatNow = FPlatformTime::Seconds();
	const float HeartbeatSeconds = UE::Cook::ODSCEditorServer::CVarServerHeartbeatSeconds.GetValueOnGameThread();
	const int32 NumConnections = Server->NumConnections();
	if (NumConnections != LastLoggedConnections || (HeartbeatSeconds > 0.0f && HeartbeatNow - LastHeartbeatTime >= HeartbeatSeconds))
	{
		LogStatus();
		LastHeartbeatTime = HeartbeatNow;
		LastLoggedConnections = NumConnections;
	}
	return true;
}

void UODSCEditorServerSubsystem::CollectChangedMaterials()
{
	if (Server->NumConnections() == 0)
	{
		EditedPaths.Reset();
		return;
	}

	for (const FName ObjectPath : EditedPaths)
	{
		if (JudgeAsset(ObjectPath))
		{
			PathsToSend.Add(ObjectPath.ToString());
		}
	}
	EditedPaths.Reset();
}

bool UODSCEditorServerSubsystem::JudgeAsset(const FName InObjectPath)
{
	UObject const* const Asset = FindObject<UObject>(nullptr, *InObjectPath.ToString());

	// A function has no shader map to compare, and applying one is an explicit action.
	if (Asset && Asset->IsA<UMaterialFunctionInterface>())
	{
		return true;
	}

	UMaterialInterface const* const Material = Cast<UMaterialInterface>(Asset);
	uint64 ShaderMapHash = 0;
	if (!Material || !UE::Cook::ODSCEditorServer::GetShaderMapHash(Material, ShaderMapHash))
	{
		return false;
	}

	// An asset seen for the first time has no earlier hash to compare with, so it counts as changed.
	const uint64* const LastHash = LastShaderMapHashes.Find(InObjectPath);
	const bool bChanged = !LastHash || *LastHash != ShaderMapHash;
	LastShaderMapHashes.Add(InObjectPath, ShaderMapHash);

	UE_LOGF(LogCook, Verbose, "ODSC judged %ls, shader map hash %llu, needs a recompile: %ls", *InObjectPath.ToString(), ShaderMapHash, bChanged ? TEXT("yes") : TEXT("no"));
	return bChanged;
}

void UODSCEditorServerSubsystem::ToggleServer()
{
	if (Server.IsValid())
	{
		StopServer();
	}
	else
	{
		StartServer({});
	}
}

void UODSCEditorServerSubsystem::RegisterToolbars()
{
	FToolMenuOwnerScoped OwnerScoped(this);

	// Extended by name so the material editor module does not need to know about ODSC. The sections already exist in the toolbars
	// those editors register.
	struct FToolbarTarget
	{
		FName MenuName;
		FName SectionName;
	};
	static const FToolbarTarget Targets[] =
	{
		{ FName("AssetEditor.MaterialEditor.ToolBar"), FName("MaterialTools") },
		{ FName("AssetEditor.MaterialInstanceEditor.ToolBar"), FName("MaterialInstanceTools") },
	};

	for (FToolbarTarget const& Target : Targets)
	{
		UToolMenu* const Menu = UToolMenus::Get()->ExtendMenu(Target.MenuName);
		FToolMenuSection& Section = Menu->FindOrAddSection(Target.SectionName);
		Section.AddDynamicEntry("ODSC", FNewToolMenuSectionDelegate::CreateUObject(this, &UODSCEditorServerSubsystem::AddToolbarEntry));
	}
}

void UODSCEditorServerSubsystem::AddToolbarEntry(FToolMenuSection& InSection)
{
	UAssetEditorToolkitMenuContext const* const Context = InSection.FindContext<UAssetEditorToolkitMenuContext>();
	if (!Context || !Context->Toolkit.IsValid())
	{
		return;
	}

	const bool bEditsShaders = Context->GetEditingObjects().ContainsByPredicate(
		[](UObject const* InObject)
		{
			return InObject && (InObject->IsA<UMaterialInterface>() || InObject->IsA<UMaterialFunctionInterface>());
		});
	if (!bEditsShaders)
	{
		return;
	}

	FToolMenuEntry Entry = FToolMenuEntry::InitComboButton(
		"ODSC",
		FToolUIActionChoice(),
		FNewToolMenuDelegate::CreateUObject(this, &UODSCEditorServerSubsystem::FillToolbarMenu),
		LOCTEXT("ODSCToolbarLabel", "ODSC"),
		LOCTEXT("ODSCToolbarTooltip", "On demand shader compilation. Connect serves cooked clients from this editor, Send tells them to recompile the material being edited."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "MainFrame.CookContent"));
	Entry.StyleNameOverride = "CalloutToolbar";
	InSection.AddEntry(Entry);
}

void UODSCEditorServerSubsystem::FillToolbarMenu(UToolMenu* InMenu)
{
	TWeakPtr<FAssetEditorToolkit> Toolkit;
	if (UAssetEditorToolkitMenuContext const* const Context = InMenu->FindContext<UAssetEditorToolkitMenuContext>())
	{
		Toolkit = Context->Toolkit;
	}

	FToolMenuSection& Section = InMenu->FindOrAddSection("ODSC");
	Section.AddMenuEntry(
		"ODSCConnect",
		LOCTEXT("ODSCConnectLabel", "ODSC Connect"),
		LOCTEXT("ODSCConnectTooltip", "Serve on demand shader compilation to cooked clients from this editor. The platforms come from the ODSC.Server.Platforms console variable, empty accepts every platform."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateUObject(this, &UODSCEditorServerSubsystem::ToggleServer),
			FCanExecuteAction(),
			FIsActionChecked::CreateUObject(this, &UODSCEditorServerSubsystem::IsServerRunning)),
		EUserInterfaceActionType::ToggleButton);

	Section.AddMenuEntry(
		"ODSCSendOnApply",
		LOCTEXT("ODSCSendOnApplyLabel", "ODSC Send on Apply"),
		LOCTEXT("ODSCSendOnApplyTooltip", "Send the edited material to the clients by itself whenever an edit makes it recompile, which is an Apply for a material and a change that affects shader permutations for an instance."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this]()
				{
					SetSendOnApply(!bSendOnApply);
				}),
			FCanExecuteAction(),
			FIsActionChecked::CreateUObject(this, &UODSCEditorServerSubsystem::GetSendOnApply)),
		EUserInterfaceActionType::ToggleButton);

	Section.AddMenuEntry(
		"ODSCSend",
		LOCTEXT("ODSCSendLabel", "ODSC Send"),
		LOCTEXT("ODSCSendTooltip", "Applies pending changes, then tells every connected client to recompile the material being edited."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateUObject(this, &UODSCEditorServerSubsystem::SendEditedMaterials, Toolkit),
			FCanExecuteAction::CreateUObject(this, &UODSCEditorServerSubsystem::IsServerRunning)),
		EUserInterfaceActionType::Button);
}

void UODSCEditorServerSubsystem::SendEditedMaterials(TWeakPtr<FAssetEditorToolkit> InToolkit)
{
	const TSharedPtr<FAssetEditorToolkit> Toolkit = InToolkit.Pin();
	if (!Toolkit.IsValid() || !Server.IsValid())
	{
		return;
	}

	TArray<FString> ObjectPaths;
	if (TArray<UObject*> const* const EditedObjects = Toolkit->GetObjectsCurrentlyBeingEdited())
	{
		for (UObject const* const EditedObject : *EditedObjects)
		{
			if (EditedObject && (EditedObject->IsA<UMaterialInterface>() || EditedObject->IsA<UMaterialFunctionInterface>()))
			{
				ObjectPaths.Add(EditedObject->GetPathName());
			}
		}
	}
	if (ObjectPaths.IsEmpty())
	{
		return;
	}

	ApplyPendingChanges(Toolkit);
	SendAndRecord(ObjectPaths);
}

void UODSCEditorServerSubsystem::ApplyPendingChanges(TSharedPtr<FAssetEditorToolkit> InToolkit)
{
	// An instance has no Apply, and the command is then not found or not enabled.
	const TSharedPtr<FUICommandInfo> ApplyCommand = FInputBindingManager::Get().FindCommandInContext(TEXT("MaterialEditor"), TEXT("Apply"));
	if (!ApplyCommand.IsValid() || !InToolkit.IsValid())
	{
		return;
	}

	const TSharedRef<FUICommandList> Commands = InToolkit->GetToolkitCommands();
	if (Commands->CanExecuteAction(ApplyCommand.ToSharedRef()))
	{
		Commands->TryExecuteAction(ApplyCommand.ToSharedRef());
	}
}

int32 UODSCEditorServerSubsystem::SendAndRecord(TArray<FString> const& InObjectPaths)
{
	// An apply marks the materials as edited, and they are sent here already.
	for (FString const& ObjectPath : InObjectPaths)
	{
		RecordSent(ObjectPath);
	}
	return SendMaterials(InObjectPaths);
}

void UODSCEditorServerSubsystem::RecordSent(FString const& InObjectPath)
{
	const FName ObjectName(*InObjectPath);
	EditedPaths.Remove(ObjectName);
	PathsToSend.Remove(InObjectPath);

	UMaterialInterface const* const Material = FindObject<UMaterialInterface>(nullptr, *InObjectPath);
	uint64 ShaderMapHash = 0;
	if (Material && UE::Cook::ODSCEditorServer::GetShaderMapHash(Material, ShaderMapHash))
	{
		LastShaderMapHashes.Add(ObjectName, ShaderMapHash);
	}
}

void UODSCEditorServerSubsystem::BindEditTracking()
{
	UnbindEditTracking();
	PropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddUObject(this, &UODSCEditorServerSubsystem::OnObjectPropertyChanged);
	PackageDirtyHandle = UPackage::PackageMarkedDirtyEvent.AddUObject(this, &UODSCEditorServerSubsystem::OnPackageMarkedDirty);
}

void UODSCEditorServerSubsystem::UnbindEditTracking()
{
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(PropertyChangedHandle);
	PropertyChangedHandle.Reset();
	UPackage::PackageMarkedDirtyEvent.Remove(PackageDirtyHandle);
	PackageDirtyHandle.Reset();
	EditedPaths.Reset();
	LastShaderMapHashes.Reset();
	PathsToSend.Reset();
}

void UODSCEditorServerSubsystem::OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InEvent)
{
	if (!bSendOnApply || InEvent.ChangeType == EPropertyChangeType::Interactive)
	{
		return;
	}

	UE_LOGF(LogCook, VeryVerbose, "ODSC property changed on %ls", *GetPathNameSafe(InObject));

	// The instance editor changes a mirror object and copies it to the instance, which never calls PostEditChange on the instance.
	if (UMaterialEditorInstanceConstant const* const Mirror = Cast<UMaterialEditorInstanceConstant>(InObject))
	{
		MarkEdited(Mirror->SourceInstance);
		return;
	}

	MarkEdited(Cast<UMaterialInterface>(InObject));
}

void UODSCEditorServerSubsystem::OnPackageMarkedDirty(UPackage* InPackage, bool bInWasDirty)
{
	if (!bSendOnApply || !InPackage)
	{
		return;
	}

	UMaterialFunctionInterface const* const Function = FindObject<UMaterialFunctionInterface>(InPackage, *FPackageName::GetShortName(InPackage->GetFName()));
	if (UE::Cook::ODSCEditorServer::IsEditableAsset(Function))
	{
		UE_LOGF(LogCook, Verbose, "ODSC marked material function %ls as edited", *Function->GetPathName());
		EditedPaths.Add(FName(*Function->GetPathName()));
	}
}

void UODSCEditorServerSubsystem::MarkEdited(UMaterialInterface const* InMaterial)
{
	if (UE::Cook::ODSCEditorServer::IsEditableAsset(InMaterial))
	{
		UE_LOGF(LogCook, Verbose, "ODSC marked %ls as edited", *InMaterial->GetPathName());
		EditedPaths.Add(FName(*InMaterial->GetPathName()));
	}
}

void UODSCEditorServerSubsystem::StartFromCommandLine()
{
	FString PlatformList;
	FParse::Value(FCommandLine::Get(), TEXT("EditorODSCServer="), PlatformList, /*bShouldStopOnSeparator*/ false);

	TArray<FString> PlatformNames;
	UE::Cook::ODSCEditorServer::SplitPlatformNames(PlatformList, PlatformNames);

	int32 Port = INDEX_NONE;
	FString PortText;
	if (FParse::Value(FCommandLine::Get(), TEXT("EditorODSCServerPort="), PortText) && !UE::Cook::ODSCEditorServer::TryParsePort(PortText, Port))
	{
		return;
	}

	StartServer(PlatformNames, Port);
}

#undef LOCTEXT_NAMESPACE
