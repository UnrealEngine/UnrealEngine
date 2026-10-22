// Copyright Epic Games, Inc. All Rights Reserved.

// FUnrealConsole::Startup / Shutdown. Moved out of the UnrealConsole program so the whole
// FUnrealConsole lifecycle lives in one module (the UnrealConsoleRuntime plugin), shared by the
// monolithic UnrealConsole.exe and by UnrealEditor.exe -unrealconsole.
//
// Startup takes a command line (rather than argc/argv) and a boot-mode enum. It guards its low-level
// engine bring-up on `Mode == EUnrealConsoleBootMode::Standalone`: the monolithic program reaches here
// with nothing initialized and runs the whole thing, while UnrealEditor.exe -unrealconsole passes
// EditorHost — it has already done the low-level prologue + plugin discovery in UnrealConsoleBoot.cpp,
// so that block is skipped and only the editor/plugin tail runs.

#include "UnrealConsole.h"
#include "UnrealConsolePrologue.h"

#include "ContentStreaming.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DerivedDataCache.h"
#include "Editor.h"
#include "Elements/Framework/EngineElements.h"
#include "Engine/World.h"
#include "ForeignContentMount.h"
#include "GameFramework/Actor.h"
#include "GameplayTagsManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformOutputDevices.h"
#include "HAL/PlatformProperties.h"
#include "Interfaces/IPluginManager.h"
#include "IPythonScriptPlugin.h"
#include "NativeClassIndex.h"
#include "ModuleDescriptor.h"
#include "PluginDescriptor.h"
#include "PluginReferenceDescriptor.h"
#include "Internationalization/PackageLocalizationManager.h"
#include "Internationalization/TextLocalizationManagerGlobals.h"
#include "Materials/Material.h"
#include "MeshCardBuild.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CoreMisc.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/QueuedThreadPoolWrapper.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "Serialization/BulkDataRegistry.h"
#include "IO/IoDispatcher.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "IModelContextProtocolModule.h"
#include "MCP/UCHostToolset.h"
#include "MCP/UCMcpIntegration.h"
#include "UCMinimalEngine.h"
#include "UCNullEngineLoop.h"
#include "Serialization/DerivedData.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"
#include "Styling/StarshipCoreStyle.h"
#include "Subsystems/SubsystemCollection.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "Virtualization/VirtualizationSystem.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "UObject/CoreRedirects.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/PackageResourceManager.h"
#include "UObject/UObjectBase.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY(LogUnrealConsole);

struct FTimingEntry { int32 Line; const TCHAR* Desc; double TimeMs; };

#define LOG_TIME(Desc) { StartupTimings.Add({ __LINE__, TEXT(Desc), (FPlatformTime::Seconds() - Start) * 1000.0 }); \
	UE_LOGF(LogUnrealConsole, Display, ":::::: [%ls] +%.1fms", TEXT(Desc), (FPlatformTime::Seconds() - Start) * 1000.0); \
	GLog->Flush(); }

// Systems brought up eagerly because nothing yet brings them up on demand. EVERY ENTRY HERE IS A
// DEFECT TO REMOVE, not a feature to extend.
//
// Two kinds live here. Lazy singletons whose first touch must not land on a worker thread, which the
// normal engine happens to touch first on the game thread during UEngine::Init or FEngineLoop::PreInit;
// and optional globals that FEngineLoop creates unconditionally and their users merely null-check. This
// cuts directly against where UnrealConsole is going - initialise lazily, on demand - so treat growth
// of this function as a signal to go fix the system instead of adding a line to it.
//
// An entry can be deleted once either: the singleton becomes safe to construct concurrently, its call
// site stops using a game-thread-only accessor (IStreamingManager::Get_Concurrent already exists for
// precisely that and simply returns null rather than constructing), or the first code that needs the
// global creates it.
//
// Takes the caller's timing state because LOG_TIME expands to StartupTimings and Start by name, so
// those parameter names are load-bearing. Each singleton keeps its own phase so the boot budget can
// still attribute cost individually.
static void PrewarmGameThreadOnlySingletons(TArray<FTimingEntry>& StartupTimings, double Start)
{
	// PythonScriptPlugin's codegen imports default values under a ParallelFor, and the manager's
	// header-side lazy init is unguarded, so two workers can double-construct it.
	UGameplayTagsManager::Get();
	LOG_TIME("gameplaytags");

	// Serialising a UStaticMeshComponent on an async loading worker reaches NotifyIfStaticMeshChanged
	// (StaticMeshComponent.cpp, WITH_EDITOR only) -> IStreamingManager::Get(), a lazily created static
	// global whose constructor reads CVarSetTextureStreaming through GetValueOnGameThread(). Off the
	// game thread that trips ensure(GetShadowIndex() == 0) on every single map load. The normal engine
	// never sees it only because UEngine::Init logs the texture-streaming state first.
	IStreamingManager::Get();
	LOG_TIME("streaming manager");

	// Async build/import code reaches the DDC from worker threads, and first-time lazy creation asserts on
	// the game thread:
	//  - modern ICache via UE::DerivedData::GetCache() (DerivedDataCacheModule.cpp), and
	//  - legacy FDerivedDataCacheInterface via GetDerivedDataCacheRef() (CoreMisc.cpp) - hit by
	//    UStaticMesh::CacheDerivedData / card-representation builds.
	UE::DerivedData::GetCache();
	GetDerivedDataCacheRef();
	LOG_TIME("derived data cache");

	// Uses the factory the Virtualization module registered when it loaded. Mirrors FEngineLoop's editor init
	// so backend/config errors surface at a defined point rather than lazily force-initializing mid
	// package-load. Backend connections (DDC + P4 SourceControlCache) stay lazy per
	// [Core.VirtualizationModule]:LazyInitConnections, so this does not require -p4 by itself.
	UE::Virtualization::Initialize(UE::Virtualization::EInitializationFlags::None);
	LOG_TIME("virtualization");

	// Needed for UStaticMesh::Build / UProceduralMeshComponent card generation. Most users null-check it, but
	// saving a static mesh's card representation data does not, so it has to exist before the first save.
	GCardRepresentationAsyncQueue = new FCardRepresentationAsyncQueue();
	LOG_TIME("card repr");

	// FEngineLoop::PreInit initializes this in the block that allocates GShaderCompilingManager, which
	// this boot skips. Without it the first shader path fixup inside InitializeShaderTypes fails
	// checkf(bInitialized) in FShaderHashCache::GetPlatformIncludeDirectory, so any later render
	// bring-up in this process would assert.
	if (AllowShaderCompiling())
	{
		InitializeShaderHashCache();
	}
	LOG_TIME("shader hash cache");
}

// Start the runtime modules of the plugins Plugin depends on, recursively, as boot would have before Plugin's own
// modules: code commonly assumes them up (UGameFeaturesSubsystem::Get() dereferences an engine subsystem that only
// exists once the GameFeatures module has started). Editor-type modules are left alone: they tend to assume a full
// editor (RewindDebugger's startup requires LevelEditor already loaded).
static void LoadPluginDependencyModules(const IPlugin& Plugin, TSet<FString>& Visited)
{
	for (const FPluginReferenceDescriptor& Dependency : Plugin.GetDescriptor().Plugins)
	{
		// A disabled reference mustn't mark the plugin visited: another plugin may depend on it enabled
		if (!Dependency.bEnabled)
		{
			continue;
		}
		bool bAlreadyVisited = false;
		Visited.Add(Dependency.Name, &bAlreadyVisited);
		if (bAlreadyVisited)
		{
			continue;
		}
		if (TSharedPtr<IPlugin> DependencyPlugin = IPluginManager::Get().FindPlugin(Dependency.Name))
		{
			LoadPluginDependencyModules(*DependencyPlugin, Visited);
			for (const FModuleDescriptor& Module : DependencyPlugin->GetDescriptor().Modules)
			{
				const bool bRuntimeModule = Module.Type == EHostType::Runtime || Module.Type == EHostType::RuntimeNoCommandlet || Module.Type == EHostType::RuntimeAndProgram;
				if (bRuntimeModule && Module.IsLoadedInCurrentConfiguration() && !FModuleManager::Get().IsModuleLoaded(Module.Name))
				{
					FModuleManager::Get().LoadModule(Module.Name);
				}
			}
		}
	}
}

// Starts Module for a Python lookup. Editor modules are fair game here, unlike in LoadPluginDependencyModules: this
// is the module the script named, and modules that assume a full editor get fixed as they turn up. Ones the plugin
// says this host shouldn't load at all (server- or program-only, other platforms) are skipped, and ones that failed
// to load are not retried. Called on the game thread only.
static bool StartModuleForPythonName(FName Module, const FString& PythonName)
{
	if (FModuleManager::Get().IsModuleLoaded(Module))
	{
		return true;
	}

	static TSet<FName> FailedModules;
	if (FailedModules.Contains(Module))
	{
		return false;
	}

	if (TSharedPtr<IPlugin> OwnerPlugin = IPluginManager::Get().GetModuleOwnerPlugin(Module))
	{
		const FModuleDescriptor* Descriptor = OwnerPlugin->GetDescriptor().Modules.FindByPredicate([Module](const FModuleDescriptor& Candidate) { return Candidate.Name == Module; });
		if (Descriptor && !Descriptor->IsLoadedInCurrentConfiguration())
		{
			return false;
		}
		TSet<FString> Visited = { OwnerPlugin->GetName() };
		LoadPluginDependencyModules(*OwnerPlugin, Visited);
	}

	if (FModuleManager::Get().LoadModule(Module))
	{
		UE_LOGF(LogUnrealConsole, Display, "Loaded module '%ls' for Python unreal.%ls", *Module.ToString(), *PythonName);
		return true;
	}
	UE_LOGF(LogUnrealConsole, Warning, "Failed to load module '%ls' for Python unreal.%ls; not retrying it", *Module.ToString(), *PythonName);
	FailedModules.Add(Module);
	return false;
}

// The paths within a /Script package that a type Python calls PythonName may have. A ScriptName, current or
// deprecated, names its type directly, and a type that has one is exposed under nothing else - not its engine name
// nor its redirected old names. Otherwise Python uses the engine name, dropping an enum's E prefix
// (unreal.SpriteCollisionMode for ESpriteCollisionMode) but keeping the C++ prefix of one that starts with a digit
// (unreal.U3DThing for U3DThing), and a core redirect's old name is a deprecated name. Python names a delegate
// signature Foo for FFoo, and flattens one declared in a class into Owner_Foo under the owner's Python name; a
// top-level delegate's own name can contain '_', so every split is a candidate.
static TArray<FString> GetPythonNameObjectPaths(const FString& PythonName)
{
	using namespace UE::UnrealConsole;

	TArray<FString> Paths;
	NativeClassIndex::FindEngineNamesForScriptName(PythonName, Paths);

	auto AddEngineName = [&Paths](const FString& EngineName)
	{
		if (!NativeClassIndex::HasScriptName(EngineName))
		{
			Paths.AddUnique(EngineName);
		}
	};
	AddEngineName(PythonName);
	AddEngineName(TEXT("E") + PythonName);
	if (PythonName.Len() > 1 && FCString::Strchr(TEXT("UAF"), PythonName[0]) && FChar::IsDigit(PythonName[1]))
	{
		AddEngineName(PythonName.Mid(1));
	}

	auto AddRedirected = [&Paths](ECoreRedirectFlags Type, const FString& OldName, const FString& OldOuter)
	{
		// A name nothing has created can't be a redirect's old name, and script names shouldn't grow the name table
		const FName OldFName(*OldName, FNAME_Find);
		const FName OldOuterFName = OldOuter.IsEmpty() ? NAME_None : FName(*OldOuter, FNAME_Find);
		if (OldFName.IsNone() || (!OldOuter.IsEmpty() && OldOuterFName.IsNone()))
		{
			return;
		}
		const FCoreRedirectObjectName OldObjectName(OldFName, OldOuterFName, NAME_None);
		const FCoreRedirectObjectName NewObjectName = FCoreRedirects::GetRedirectedName(Type, OldObjectName, ECoreRedirectMatchFlags::AllowPartialMatch);
		if (NewObjectName.ObjectName == OldObjectName.ObjectName && NewObjectName.OuterName == OldObjectName.OuterName)
		{
			return;
		}
		const FString NewName = NewObjectName.ObjectName.ToString();
		if (NewObjectName.OuterName.IsNone())
		{
			if (!NativeClassIndex::HasScriptName(NewName))
			{
				Paths.AddUnique(NewName);
			}
		}
		else
		{
			Paths.AddUnique(NewObjectName.OuterName.ToString() + TEXT(":") + NewName);
		}
	};
	AddRedirected(ECoreRedirectFlags::Type_Class, PythonName, FString());
	AddRedirected(ECoreRedirectFlags::Type_Struct, PythonName, FString());
	AddRedirected(ECoreRedirectFlags::Type_Enum, PythonName, FString());
	AddRedirected(ECoreRedirectFlags::Type_Enum, TEXT("E") + PythonName, FString());

	const TCHAR* DelegateSuffix = TEXT("__DelegateSignature");
	Paths.AddUnique(PythonName + DelegateSuffix);
	AddRedirected(ECoreRedirectFlags::Type_Function, PythonName + DelegateSuffix, FString());
	TArray<FString> Owners;
	for (int32 Index = PythonName.Find(TEXT("_"), ESearchCase::CaseSensitive); Index != INDEX_NONE; Index = PythonName.Find(TEXT("_"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Index + 1))
	{
		const FString OwnerPythonName = PythonName.Left(Index);
		const FString Delegate = PythonName.Mid(Index + 1) + DelegateSuffix;
		Owners.Reset();
		NativeClassIndex::FindEngineNamesForScriptName(OwnerPythonName, Owners);
		if (!NativeClassIndex::HasScriptName(OwnerPythonName))
		{
			Owners.AddUnique(OwnerPythonName);
		}
		if (OwnerPythonName.Len() > 1 && FCString::Strchr(TEXT("UA"), OwnerPythonName[0]) && FChar::IsDigit(OwnerPythonName[1]))
		{
			Owners.AddUnique(OwnerPythonName.Mid(1));
		}
		for (const FString& Owner : Owners)
		{
			Paths.AddUnique(Owner + TEXT(":") + Delegate);
			AddRedirected(ECoreRedirectFlags::Type_Function, Delegate, Owner);
		}
	}
	return Paths;
}

// Python asked for unreal.<Name> and the module doesn't have it: find the type it would expose under that name,
// starting the module that defines it if this host never did, and hand it back for Python to wrap.
static const UField* ResolveMissingPythonName(const FString& PythonName)
{
	const TArray<FString> Paths = GetPythonNameObjectPaths(PythonName);

	// The index only lists modules that aren't loaded. Python attribute lookup is case-sensitive, so only an exact
	// match may start a module. Names it has nothing for are remembered (capped) so probes in a loop don't repeat
	// the lookups.
	struct FCaseSensitiveKeyFuncs : DefaultKeyFuncs<FString>
	{
		static bool Matches(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
		static uint32 GetKeyHash(const FString& Key) { return FCrc::StrCrc32(*Key); }
	};
	static TSet<FString, FCaseSensitiveKeyFuncs> NamesNotInIndex;
	if (!NamesNotInIndex.Contains(PythonName))
	{
		TArray<FName> Modules;
		for (const FString& Path : Paths)
		{
			UE::UnrealConsole::NativeClassIndex::FindModulesForType(Path, Modules, ESearchCase::CaseSensitive);
		}
		if (Modules.IsEmpty() && NamesNotInIndex.Num() < 4096)
		{
			NamesNotInIndex.Add(PythonName);
		}
		for (FName Module : Modules)
		{
			StartModuleForPythonName(Module, PythonName);
		}
	}

	// A type can also be registered without its module started, when its DLL is only loaded as another module's
	// import. Returning it unstarted would leave that module's subsystems uncreated.
	TArray<UObject*> Candidates;
	for (const FString& Path : Paths)
	{
		int32 LeafStart = INDEX_NONE;
		Path.FindLastChar(TEXT(':'), LeafStart);
		const FName LeafName(*Path.Mid(LeafStart + 1), FNAME_Find);
		if (LeafName.IsNone())
		{
			continue;
		}

		Candidates.Reset();
		StaticFindAllObjectsFast(Candidates, UField::StaticClass(), LeafName);
		for (UObject* Candidate : Candidates)
		{
			const UPackage* Package = Candidate->GetPackage();
			FNameBuilder PackageName(Package->GetFName());
			if (!FPackageName::IsScriptPackage(PackageName.ToView()) || !Candidate->GetPathName(Package).Equals(Path, ESearchCase::CaseSensitive))
			{
				continue;
			}
			if (StartModuleForPythonName(FPackageName::GetShortFName(Package->GetFName()), PythonName))
			{
				return CastChecked<UField>(Candidate);
			}
		}
	}
	return nullptr;
}

// Saving level content or an actor Blueprint reads the world partition class descriptor registry (UWorld,
// external actor and actor Blueprint GetAssetRegistryTags build actor descriptors - for a Blueprint, from its
// actor CDO - which assert IsInitialized()). WorldPartitionEditor owns it: its StartupModule initializes it
// unconditionally and its ShutdownModule tears it down after the exit purge. So this host loads that module rather
// than initializing the registry itself - loading a partitioned map loads the module anyway, and a registry
// already initialized here would trip its Initialize. Loading it costs ~190ms (mostly RegisterClasses), so it is
// deferred to the first world or actor PreSave, CDOs included, instead of every boot.
// OnObjectPreSave rather than UPackage::PreSavePackageWithContextEvent: only UEditorEngine::SavePackage
// broadcasts the latter, and with -nominimalengine this host saves through UPackage::SavePackage directly.
void FUnrealConsole::LoadWorldPartitionEditorOnFirstLevelSave(UObject* InObject, FObjectPreSaveContext InSaveContext)
{
	if (!InObject->IsA<UWorld>() && !InObject->IsA<AActor>())
	{
		return;
	}

	FCoreUObjectDelegates::OnObjectPreSave.Remove(WorldPartitionEditorPreSaveHandle);
	WorldPartitionEditorPreSaveHandle.Reset();

	FModuleManager::LoadModuleChecked<IModuleInterface>(TEXT("WorldPartitionEditor"));
}

// Phase names are compile-time literals with no characters JSON would escape, so they are written
// verbatim. The boot mode is recorded because the editor host skips the standalone prologue, leaving the
// two modes with different phase sets that a consumer has to reconcile.
static void WriteStartupProfileJson(const TArray<FTimingEntry>& Timings, UE::UnrealConsole::EUnrealConsoleBootMode Mode)
{
	FString OutputPath;
	if (!FParse::Value(FCommandLine::Get(), TEXT("profilejson="), OutputPath))
	{
		return;
	}

	const FString PlatformName(FPlatformProperties::IniPlatformName());

	FString Json = TEXT("{\n");
	Json += FString::Printf(TEXT("\t\"bootMode\": \"%s\",\n"),
		Mode == UE::UnrealConsole::EUnrealConsoleBootMode::Standalone ? TEXT("standalone") : TEXT("editor"));
	Json += FString::Printf(TEXT("\t\"changelist\": %u,\n"), FEngineVersion::Current().GetChangelist());
	Json += FString::Printf(TEXT("\t\"platform\": \"%s\",\n"), *PlatformName);
	Json += FString::Printf(TEXT("\t\"configuration\": \"%s\",\n"), LexToString(FApp::GetBuildConfiguration()));
	Json += TEXT("\t\"phases\": [\n");

	double PreviousTimeMs = 0.0;
	for (int32 Index = 0; Index < Timings.Num(); ++Index)
	{
		const FTimingEntry& Entry = Timings[Index];
		Json += FString::Printf(TEXT("\t\t{ \"phase\": \"%s\", \"line\": %d, \"timeMs\": %.3f, \"deltaMs\": %.3f }%s\n"),
			Entry.Desc, Entry.Line, Entry.TimeMs, Entry.TimeMs - PreviousTimeMs,
			Index + 1 < Timings.Num() ? TEXT(",") : TEXT(""));
		PreviousTimeMs = Entry.TimeMs;
	}

	Json += TEXT("\t]\n}\n");

	if (!FFileHelper::SaveStringToFile(Json, *OutputPath))
	{
		UE_LOGF(LogUnrealConsole, Warning, "Failed to write startup profile to %ls", *OutputPath);
	}
}

void FUnrealConsole::Startup(const FString& InCmdLine, UE::UnrealConsole::EUnrealConsoleBootMode Mode)
{
	TArray<FTimingEntry> StartupTimings;
	double Start = FPlatformTime::Seconds();

	LOG_TIME("start");

	// Low-level engine bring-up. The standalone program runs it here; the editor fast-boot (EditorHost)
	// already ran it before loading this module, so we skip straight to the plugin mounts + tail.
	if (Mode == UE::UnrealConsole::EUnrealConsoleBootMode::Standalone)
	{
		// -nullrhi / -ddc / -pakdir augmentation + FCommandLine::Set now live in BringUpUnrealConsole below;
		// read projectdir= straight from InCmdLine (it's in the raw command line, and this runs before the
		// bring-up publishes FCommandLine).
		FString OverrideProjectDir;
		if (FParse::Value(*InCmdLine, TEXT("projectdir="), OverrideProjectDir, false))
		{
			OverrideProjectDir = OverrideProjectDir.Replace(TEXT("\\"), TEXT("/"));
			if (!OverrideProjectDir.EndsWith(TEXT("/")))
			{
				OverrideProjectDir += TEXT("/");
			}
			FPlatformMisc::SetOverrideProjectDir(OverrideProjectDir);
		}
		FApp::SetProjectName(TEXT("UnrealConsole"));

		// Shared platform + low-level bring-up (message-box/output-device/pak setup through
		// CoreUObject/Projects/AssetRegistry) — see UnrealConsolePrologue.h. Standalone: the pak layer is
		// fatal (content lives only in the install pak) and the relocated binary remaps /Engine + /Game.
		// LOG_TIME expands to the local StartupTimings/Start so it can't cross the header; adapt it here.
		auto LogPhase = [&StartupTimings, Start](const TCHAR* Phase)
		{
			StartupTimings.Add({ 0, Phase, (FPlatformTime::Seconds() - Start) * 1000.0 });
			UE_LOGF(LogUnrealConsole, Display, ":::::: [%ls] +%.1fms", Phase, (FPlatformTime::Seconds() - Start) * 1000.0);
			GLog->Flush();
		};
		UE::UnrealConsole::FPrologueParams PrologueParams{
			/*CommandLine*/ InCmdLine,
			/*OnPostCoreUObjectLoaded*/ []()
			{
				// /Engine + /Game foreign-content remap (program-side; the editor host doesn't need it).
				UE::ForeignContent::MaybeRemapEngineMountPoint();
				UE::ForeignContent::MaybeRemapGameMountPoint();
			}
		};
		UE::UnrealConsole::BringUpUnrealConsole(UE::UnrealConsole::EUnrealConsoleBootMode::Standalone, PrologueParams, LogPhase);

		// Plugin discovery + content-mount registration (runs after AssetRegistry so its
		// OnContentPathMounted listener catches each new mount).
		{
			TArray<FString> ExtraPluginRoots;
			FString ProjectDirArg;
			if (FParse::Value(*InCmdLine, TEXT("projectdir="), ProjectDirArg, false))
			{
				const FString Plugins = FPaths::ConvertRelativePathToFull(FPaths::Combine(ProjectDirArg, TEXT("Plugins")));
				if (FPaths::DirectoryExists(Plugins))
				{
					ExtraPluginRoots.Add(Plugins);
				}
			}
			bool bAddedEnginePluginsRoot = false;
			FString EngineDirArg;
			if (FParse::Value(*InCmdLine, TEXT("enginedir="), EngineDirArg, false))
			{
				const FString Plugins = FPaths::ConvertRelativePathToFull(FPaths::Combine(EngineDirArg, TEXT("Plugins")));
				if (FPaths::DirectoryExists(Plugins))
				{
					ExtraPluginRoots.Add(Plugins);
					bAddedEnginePluginsRoot = true;
				}
			}
			if (!bAddedEnginePluginsRoot && !ProjectDirArg.IsEmpty())
			{
				FString Cur = FPaths::ConvertRelativePathToFull(ProjectDirArg);
				while (!Cur.IsEmpty())
				{
					const FString Candidate = FPaths::Combine(Cur, TEXT("Engine"), TEXT("Plugins"));
					if (FPaths::DirectoryExists(Candidate))
					{
						ExtraPluginRoots.Add(Candidate);
						break;
					}
					const FString Parent = FPaths::GetPath(Cur);
					if (Parent == Cur) { break; }
					Cur = Parent;
				}
			}

			for (const FString& Root : ExtraPluginRoots)
			{
				IPluginManager::Get().AddPluginSearchPath(Root, /*bRefresh*/false);
			}

			IPluginManager::Get().RefreshPluginsList();
		}
	}

	// Register content-dir mount points for every discovered content plugin (e.g. /Interchange), so
	// Interchange's pipeline assets (/Interchange/Pipelines/Default*) resolve. Runs for BOTH modes: the
	// Standalone branch above refreshed the plugin list; the editor host discovered plugins before handoff
	// and loaded AssetRegistry, so its OnContentPathMounted listener still catches each new mount. Stays
	// plugin-side (not in the shared header) because it uses the plugin's ForeignContent marker.
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
	{
		if (!Plugin->CanContainContent())
		{
			continue;
		}
		const FString ContentDir = Plugin->GetContentDir();
		if (!FPaths::DirectoryExists(ContentDir))
		{
			continue;
		}
		FPackageName::RegisterMountPoint(Plugin->GetMountedAssetPath(), ContentDir);
		UE::ForeignContent::MarkPluginMounted(
			Plugin->GetName(), FPaths::ConvertRelativePathToFull(ContentDir));
	}
	LOG_TIME("plugin mounts");

	// --- Editor / plugin tail (runs for both the program and the editor fast-boot) ---

	FModuleManager::Get().LoadModule(TEXT("UnrealEd"));
	LOG_TIME("unrealed");

	const TCHAR* MockMaterialName = TEXT("/Engine/Transient.MockDefaultMaterial");
	{
		TArray<FString> KeysToSet;
		GConfig->ForEachValueInSection(TEXT("/Script/Engine.Engine"), GEngineIni,
			[&KeysToSet](FName KeyName, const FString& /*Value*/)
			{
				FString Key = KeyName.ToString();
				if (Key.Contains(TEXT("Default")) && Key.Contains(TEXT("Material")) && !Key.Contains(TEXT("Color")))
				{
					KeysToSet.Add(Key);
				}
			},
			/*bUseExpandedValues=*/false);
		for (const FString& Key : KeysToSet)
		{
			GConfig->SetString(TEXT("/Script/Engine.Engine"), *Key, MockMaterialName, GEngineIni);
		}
	}
	NewObject<UMaterial>(GetTransientPackage(), UMaterial::StaticClass(),
		FName(TEXT("MockDefaultMaterial")), RF_Transient | RF_MarkAsRootSet);
	LOG_TIME("mock material");

	FModuleManager::Get().LoadModule(TEXT("Sockets"));
	FModuleManager::Get().LoadModule(TEXT("Networking"));
	FModuleManager::Get().LoadModule(TEXT("Engine"));
	FModuleManager::Get().LoadModule(TEXT("AnimationDataController"));
	FModuleManager::Get().LoadModule(TEXT("PropertyAccessEditor"));
	// AudioEditor registers the SoundCue graph editor (USoundCue::SetSoundCueAudioEditor). Without it,
	// USoundCue::PostLoad's GIsEditor branch null-derefs GetSoundCueAudioEditor() when loading any asset
	// that references a SoundCue — common in gameplay actors dumped via DumpAsset.
	FModuleManager::Get().LoadModule(TEXT("AudioEditor"));
	// Registers the "Default" virtualization factory (static init in the Virtualization module) so a lazy
	// payload pull mounts FVirtualizationManager instead of FNullVirtualizationSystem. Without it, loading
	// any asset with a virtualized (>= MinPayloadLength) bulk payload — e.g. UEFN content — pulls 0 bytes
	// and crashes in PostLoad (UCurveLinearColorAtlas::UpdateTextures). Runs for both boot modes.
	FModuleManager::Get().LoadModule(TEXT("Virtualization"));
	LOG_TIME("engine modules");

	// The monolithic host registers every subsystem class it links, whether or not its module started, so without
	// this every world and editor collection would initialize subsystems against modules that never ran StartupModule.
	// They arrive when their module starts instead.
	FSubsystemCollectionBase::SetRequireLoadedModuleForAllSubsystems(true);

	// FEngineLoop::PreInit fills the scalability CVar cache, and this boot skips it. Saving a loaded level
	// registers its components (ULevel::PreSaveFromRoot), and primitive registration reads the cache through
	// GetCachedScalabilityCVars(), which asserts bInitialized. UEngine::PreExit unregisters the sink; with
	// -nominimalengine it stays registered, which is harmless since it is a static function.
	extern ENGINE_API void InitializeRenderingCVarsCaching();
	InitializeRenderingCVarsCaching();
	LOG_TIME("rendering cvars cache");

	if (FParse::Param(FCommandLine::Get(), TEXT("p4")))
	{
		// The curated boot skips ConfigureEnabledPlugins, so plugins the project enables (PerforceSourceControl
		// is Editor-only enabled in FortniteGame.uproject) never get bEnabled, and the virtualization Perforce
		// backend refuses to connect unless IPlugin::IsEnabled() is true. Force-enable it directly — fast, and
		// bypasses the TargetAllowList/project-descriptor gating the curated boot can't satisfy.
		if (!IPluginManager::Get().EnableSingleDiscoveredCodePlugin(TEXT("PerforceSourceControl")))
		{
			UE_LOGF(LogUnrealConsole, Error, "Could not enable the PerforceSourceControl plugin; the virtualization "
				"Perforce backend will refuse to connect and virtualized payloads will not pull.");
		}

		FModuleManager::Get().LoadModule(TEXT("SourceControl"));
		FModuleManager::Get().LoadModule(TEXT("PerforceSourceControl"));
		ISourceControlModule::Get().SetProvider(FName(TEXT("Perforce")));
		const ISourceControlProvider::FInitResult InitResult =
			ISourceControlModule::Get().GetProvider().Init(ISourceControlProvider::EInitFlags::AttemptConnection);
		UE_LOGF(LogUnrealConsole, Display, "Source control: Perforce provider connection %ls",
			InitResult.bIsAvailable ? TEXT("established") : TEXT("FAILED (auto-checkout on save will not work)"));
	}
	LOG_TIME("source control");

	// FEngineLoop runs this phase from AppInit, which this boot never calls, so nothing registered for it
	// ran. The asset registry's gatherer preloader is registered here, and without it constructing the
	// gatherer - any path scan - asserts check(bInitialized). Its registrants want config, GIsEditor and the
	// project directories, all of which are set by now.
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::IniSystemReady);
	LOG_TIME("ini system ready");

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::PreObjectSystemReady);
	ProcessNewlyLoadedUObjects();
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::ObjectSystemReady);
	LOG_TIME("uobject register");

	PrewarmGameThreadOnlySingletons(StartupTimings, Start);

	FModuleManager::Get().LoadModule(TEXT("PythonScriptPluginPreload"));
	FModuleManager::Get().LoadModule(TEXT("PythonScriptPlugin"));
	FModuleManager::Get().LoadModule(TEXT("InterchangeImport"));
	// The default Interchange pipeline assets (/Interchange/Pipelines/Default*) reference generic
	// pipeline classes (InterchangeGenericAssetsPipeline / *TexturePipeline / *MaterialPipeline, ...)
	// from /Script/InterchangePipelines. Without this module those classes don't exist, the pipeline
	// assets fail to load, and imports run with no pipeline ("nothing to import").
	FModuleManager::Get().LoadModule(TEXT("InterchangePipelines"));
	FModuleManager::Get().LoadModule(TEXT("TypedElementFramework"));
	RegisterEngineElements();
	LOG_TIME("python/elements");

	// Enable automatic newly-loaded-object processing NOW, before the MCP + toolset modules (and any late,
	// run-phase module) load below. It creates each C++ module's /Script package + UClasses BEFORE that
	// module's StartupModule runs. ModelContextProtocolEditor's StartupModule requires this: it calls
	// OverrideBPTypeForClass, which dereferences the class's package — with the gate off its own classes are
	// unconstructed and it access-violates in the editor -unrealconsole path (the monolithic exe hides this,
	// since its classes register at static init). This also covers late loads like DumpAssetCommandlet
	// pulling in NiagaraEditor (whose StartupModule constructs a UScriptStruct needing /Script/NiagaraEditor).
	// Matches FEngineLoop::PreInit's final step; the manual ProcessNewlyLoadedUObjects() flushes below are
	// now redundant-but-harmless safety passes.
	FModuleManager::Get().StartProcessingNewlyLoadedObjects();
	LOG_TIME("start processing newly-loaded objects");

	// Python's unreal.<Name> misses can start modules from here on; not before, for the reason above
	IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
	if (Python != nullptr)
	{
		FOnPythonResolveMissingUnrealName& Resolver = Python->OnResolveMissingUnrealName();
		if (ensureMsgf(!Resolver.IsBound(), TEXT("Another resolver already owns OnResolveMissingUnrealName")))
		{
			Resolver.BindStatic(&ResolveMissingPythonName);
			UE::UnrealConsole::AddShutdownCleanup(TEXT("Python resolver"), []()
			{
				if (IPythonScriptPlugin* PythonAtShutdown = IPythonScriptPlugin::Get())
				{
					PythonAtShutdown->OnResolveMissingUnrealName().Unbind();
				}
			});
		}
	}

	const TCHAR* McpStartupCmdLine = FCommandLine::Get();
	if (FParse::Param(McpStartupCmdLine, TEXT("mcp")) && !FParse::Param(McpStartupCmdLine, TEXT("interactive")))
	{
		FModuleManager::Get().LoadModule(TEXT("HTTPServer"));
		// ToolsetRegistry only (Engine-free core). ToolsetRegistryEngine - the GEngine-backed
		// WorldContextObject resolver - is skipped because no engine exists at this point: the minimal
		// engine is created further down, after this block. So WorldContextObject params
		// on dispatched tools stay unset. That ordering, not an absence of GEngine, is what makes this
		// skip correct now - creating the engine before this block would let the resolver work.
		FModuleManager::Get().LoadModule(TEXT("ToolsetRegistry"));
		FModuleManager::Get().LoadModule(TEXT("ModelContextProtocol"));
		FModuleManager::Get().LoadModule(TEXT("ModelContextProtocolEngine"));
		// ModelContextProtocolEditor owns the ToolsetRegistry->MCP bridge (the list_toolsets/
		// describe_toolset/call_tool meta-tools + the adapter manager). Its StartupModule hooks
		// OnRefreshTools and registers the meta-tools at OnPostEngineInit (which this boot broadcasts);
		// headless it simply skips the GEditor-subsystem re-register hook. Loading it here replaces
		// UnrealConsole's former hand-rolled adapter — we only register our own toolset classes below.
		FModuleManager::Get().LoadModule(TEXT("ModelContextProtocolEditor"));

		// Toolset coverage is opt-in via the AllToolsets aggregator (EnabledByDefault=false): the standalone
		// UnrealConsole.exe builds it in; the editor -unrealconsole path only if a dev enabled it. Load each
		// aggregated toolset plugin's modules HERE — only in MCP mode — so plain REPL/commandlet/daemon
		// sessions never pay for ~25 editor modules. Walk AllToolsets' plugin list rather than hardcoding names.
		// Gate each load on ModuleExists (the module is built/known) rather than IPlugin::IsEnabled(): the
		// curated boot skips the normal plugin-enable configuration, so IsEnabled() is unreliable here. When
		// AllToolsets wasn't built into this binary, ModuleExists is false for its modules and we skip silently.
		if (const TSharedPtr<IPlugin> AllToolsets = IPluginManager::Get().FindPlugin(TEXT("AllToolsets")); AllToolsets.IsValid())
		{
			int32 NumToolsetModules = 0;
			for (const FPluginReferenceDescriptor& ToolsetRef : AllToolsets->GetDescriptor().Plugins)
			{
				if (!ToolsetRef.bEnabled)
				{
					continue;
				}
				const TSharedPtr<IPlugin> ToolsetPlugin = IPluginManager::Get().FindPlugin(ToolsetRef.Name);
				if (!ToolsetPlugin.IsValid())
				{
					continue;
				}
				for (const FModuleDescriptor& ModuleDesc : ToolsetPlugin->GetDescriptor().Modules)
				{
					if (FModuleManager::Get().ModuleExists(*ModuleDesc.Name.ToString())
						&& !FModuleManager::Get().IsModuleLoaded(ModuleDesc.Name))
					{
						FModuleManager::Get().LoadModule(ModuleDesc.Name);
						if (FModuleManager::Get().IsModuleLoaded(ModuleDesc.Name))
						{
							++NumToolsetModules;
						}
					}
				}
			}
			// Belt-and-suspenders flush before the scan below. The auto-register gate is already on (enabled
			// above), so freshly-loaded toolset UClasses should already be constructed; this pass just
			// guarantees it before the TObjectIterator scan.
			ProcessNewlyLoadedUObjects();
			UE_LOGF(LogUnrealConsole, Display, "Loaded %d toolset module(s) via AllToolsets", NumToolsetModules);
		}

		// Register UnrealConsole's own toolset classes (and any AllToolsets class whose module didn't
		// self-register) into the ToolsetRegistry. The ModelContextProtocolEditor adapter loaded above
		// exposes whatever ends up in the registry over MCP — no UnrealConsole-side adapter needed.
		for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
		{
			UClass* ToolsetClass = *ClassIt;
			if (ToolsetClass->HasAnyClassFlags(CLASS_Abstract))
			{
				continue;
			}
			if (ToolsetClass == UToolsetDefinition::StaticClass()
				|| !ToolsetClass->ImplementsInterface(UToolsetProvider::StaticClass()))
			{
				continue;
			}
			// Skip the registry's automation fixtures, which must never reach a live registry.
			const FString PackageName = ToolsetClass->GetOutermost()->GetName();
			if (PackageName == TEXT("/Script/ToolsetRegistryEditor")
				|| PackageName == TEXT("/Script/ToolsetCore"))
			{
				continue;
			}
			if (PackageName == TEXT("/Script/ToolsetRegistry"))
			{
				const FString ClassName = ToolsetClass->GetName();
				if (ClassName.Contains(TEXT("Test"), ESearchCase::CaseSensitive) ||
					ClassName.Contains(TEXT("Fake"), ESearchCase::CaseSensitive))
				{
					continue;
				}
			}
			UE::UnrealConsole::MCP::RegisterToolsetClass(ToolsetClass);
		}
	}
	LOG_TIME("mcp setup");

	// Finalize UClass registration for every module loaded above (Python / Interchange / MCP / toolsets).
	// In a monolithic build these register at static-init before Startup; as runtime DLLs loaded during
	// the tail they need an explicit pass here, or later commandlet lookups (e.g. PythonScriptCommandlet
	// for RunPython / RunCommandlet) fail with "Commandlet class not found".
	ProcessNewlyLoadedUObjects();
	LOG_TIME("process loaded classes");

	GIsEditor = true;
	GIsImportingT3D = true;
	LOG_TIME("editor flags");

	WorldPartitionEditorPreSaveHandle = FCoreUObjectDelegates::OnObjectPreSave.AddRaw(this, &FUnrealConsole::LoadWorldPartitionEditorOnFirstLevelSave);
	// The binding is raw, so it must not outlive this instance. A no-op if a save already removed it.
	UE::UnrealConsole::AddShutdownCleanup(TEXT("world partition editor pre-save"), [this]()
	{
		FCoreUObjectDelegates::OnObjectPreSave.Remove(WorldPartitionEditorPreSaveHandle);
		WorldPartitionEditorPreSaveHandle.Reset();
	});

	// Engine object, for the code that dereferences GEngine/GEditor unconditionally, and the place to hang
	// on-demand initialization off the engine's own entry points. It goes here because both paths that build
	// an engine - FEngineLoop::Init and HandleCommandletExecution - construct and initialize it before
	// broadcasting OnPostEngineInit. -nominimalengine leaves GEngine null, for comparing against the old boot.
	// The loop has static storage duration because UEngine keeps a raw pointer to it for as long as the
	// engine lives.
	if (!FParse::Param(FCommandLine::Get(), TEXT("nominimalengine")))
	{
		static FUCNullEngineLoop NullEngineLoop;

		// EditorFramework owns UPlacementSubsystem, which is what turns an asset into an actor -
		// spawning a class does not need it, but placing an asset resolves its factory through that
		// subsystem and quietly produces nothing when it is missing. Loading it here rather than with
		// the other modules keeps it off -nominimalengine boots, and still lands inside both ordering
		// constraints: before the editor subsystem collection is built below, so the collection picks
		// the subsystem up, and before the OnPostEngineInit broadcast the subsystem hooks to register
		// its factories.
		FModuleManager::Get().LoadModule(TEXT("EditorFramework"));

		// Close the DisregardForGC window before the engine exists, as FEngineLoop does - it closes it in
		// PreInitPostStartupScreen, well before GEngine->Init. Everything created while the window is open
		// is rooted when it closes, and the editor world must not be: loading a map destroys the current
		// world, and CheckForWorldGCLeaks fails fatally if a collection cannot free it. Single-shot boots
		// need this too, because while the window is open CollectGarbage is a no-op and the same check
		// fails. RunConsole's later call for long-lived sessions then finds the window closed and returns.
		FlushAsyncLoading();
		UUnrealConsoleHostToolset::EnableGarbageCollectionForLongLivedSession();

		// Both globals, GUnrealEd left null - the same assignment HandleCommandletExecution makes
		// for every -run= commandlet. GEditor is what the editor-side asserts actually test; the
		// level-instance editor module is one of them.
		UUnrealConsoleMinimalEngine* MinimalEngine = NewObject<UUnrealConsoleMinimalEngine>(GetTransientPackage());
		GEngine = MinimalEngine;
		GEditor = MinimalEngine;
		GEngine->Init(&NullEngineLoop);
		UE::UnrealConsole::AddShutdownCleanup(TEXT("minimal engine"), []()
		{
			// Flush first for the reason FEngineLoop::Exit gives: PreExit shuts systems down, and
			// in-flight loading afterwards crashes. Shutdown's later flush stays for the rest of shutdown.
			FlushAsyncLoading();

			// Stock Exit broadcasts this immediately before GEngine->PreExit whenever GIsEditor, which
			// this host sets - and GEditor is a real UEditorEngine, so editor-side listeners have
			// teardown to run before the editor subsystems go away.
			if (GIsEditor)
			{
				FEditorDelegates::OnEditorPreExit.Broadcast();
			}

			GEngine->PreExit();
		});

		// FEngineLoop::Init sets this once the engine has started, and editor code gates real work on it:
		// UEditorEngine::Cleanse, which runs the collection a map load depends on, does nothing without it.
		// Cleared again in Shutdown.
		GIsRunning = true;
		LOG_TIME("minimal engine");
	}

	FCoreDelegates::GetOnPostEngineInit().Broadcast();
	LOG_TIME("post-init");

	double PrevTimeMs = 0.0;
	for (const FTimingEntry& Entry : StartupTimings)
	{
		UE_LOGF(LogUnrealConsole, Display, ":::::: [%ls] Line %d, time: %.3fms (+%.3fms)", Entry.Desc, Entry.Line, Entry.TimeMs, Entry.TimeMs - PrevTimeMs);
		PrevTimeMs = Entry.TimeMs;
	}

	WriteStartupProfileJson(StartupTimings, Mode);
}

namespace UE::UnrealConsole
{
	namespace Private
	{
		struct FShutdownCleanup
		{
			FString Name;
			TUniqueFunction<void()> Cleanup;
		};
		static TArray<FShutdownCleanup> ShutdownCleanups;
		static bool bShutdownCleanupsRan = false;

		static void RunShutdownCleanups()
		{
			check(IsInGameThread());
			while (ShutdownCleanups.Num() > 0)
			{
				FShutdownCleanup Entry = ShutdownCleanups.Pop(EAllowShrinking::No);
				UE_LOGF(LogUnrealConsole, Log, "Shutdown cleanup: %ls", *Entry.Name);
				Entry.Cleanup();
			}
			bShutdownCleanupsRan = true;
		}
	} // namespace Private

	void AddShutdownCleanup(const TCHAR* Name, TUniqueFunction<void()>&& Cleanup)
	{
		check(IsInGameThread());
		// Nothing is left to run it, so the system would stay up through the rest of shutdown
		if (!ensureMsgf(!Private::bShutdownCleanupsRan, TEXT("'%s' registered a shutdown cleanup after the cleanups ran; it won't run"), Name))
		{
			return;
		}
		Private::ShutdownCleanups.Add({ Name, MoveTemp(Cleanup) });
	}
} // namespace UE::UnrealConsole

void FUnrealConsole::Shutdown()
{
	RequestEngineExit(TEXT("Quitting"));

	// Toolset->MCP adapter teardown is handled by ModelContextProtocolEditor's ShutdownModule.
	if (IModelContextProtocolModule* MCP = IModelContextProtocolModule::Get())
	{
		MCP->StopServer();
	}

	// Runs the engine's teardown too. Everything here goes before the app-level delegates, which is the order
	// FEngineLoop::Exit uses: it reaches GEngine->PreExit() long before AppPreExit() broadcasts OnPreExit.
	// The other way round, every OnPreExit/OnExit listener's teardown would run while the subsystem
	// collections and the editor world were still standing.
	UE::UnrealConsole::Private::RunShutdownCleanups();

	// Other modules' ShutdownModule reach AssetTools through FAssetToolsModule::Get(), whose UObject is gone by the
	// time UnloadModulesAtShutdown runs them. FEngineLoop::Exit unloads it at this point for the same reason, so
	// those callers see the module as unloaded instead.
	FModuleManager::Get().UnloadModule("AssetTools", true);

	FCoreDelegates::OnPreExit.Broadcast();
	FCoreDelegates::OnExit.Broadcast();

	GIsRunning = 0;
	GLogConsole = nullptr;

	FlushAsyncLoading();

	IBulkDataRegistry::Shutdown();
	IPackageResourceManager::Shutdown();
	FModuleManager::Get().UnloadModule("AssetRegistry", true);

#if WITH_ENGINE
	UE::DerivedData::IoStore::TearDownIoDispatcher();
#endif
	FIoDispatcher::Shutdown();

	// Pairs with the Initialize in Startup, and must run before the UnloadModulesAtShutdown pass below.
	// GVirtualizationSystem is a Core global owning a manager from the Virtualization module; left to static
	// destruction its backend dtors hit FEventRef after TLazySingleton<TEventPool> is gone, tripping check(Ptr).
	// Mirrors FEngineLoop::Exit.
	UE::Virtualization::Shutdown();

	ShutdownRenderingThread();

	if (GCardRepresentationAsyncQueue != nullptr)
	{
		GCardRepresentationAsyncQueue->Shutdown();
		delete GCardRepresentationAsyncQueue;
		GCardRepresentationAsyncQueue = nullptr;
	}

	{
		SCOPED_BOOT_TIMING("UnloadModulesAtShutdown");
		FModuleManager::Get().UnloadModulesAtShutdown();
	}

	IStreamingManager::Shutdown();
	if (GThreadPool != nullptr)
	{
		GThreadPool->Destroy();
		delete GThreadPool;
		GThreadPool = nullptr;
	}

	// GLargeThreadPool only exists under WITH_EDITOR (QueuedThreadPool.h). This boot heap-allocates it
	// (Startup's low-level block / UnrealConsoleBoot), unlike the original program which never owned it — so
	// we both Destroy() AND delete it here, mirroring GThreadPool above. The wrapper (GThreadPool) is torn
	// down first, then the pool it wraps (FQueuedThreadPoolWrapper::Destroy does not free the wrapped pool).
#if WITH_EDITOR
	if (GLargeThreadPool != nullptr)
	{
		GLargeThreadPool->Destroy();
		delete GLargeThreadPool;
		GLargeThreadPool = nullptr;
	}
#endif

	if (GBackgroundPriorityThreadPool != nullptr)
	{
		GBackgroundPriorityThreadPool->Destroy();
	}

	FTaskGraphInterface::Shutdown();
}
