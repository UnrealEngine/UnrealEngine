// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FuelPythonSupport.h"

#include "Fuel.h"
#include "IPythonScriptPlugin.h"
#include "MCP/FuelToolsetCatalog.h"
#include "NativeClassIndex.h"
#include "OnDemandModules.h"

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Crc.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PythonScriptTypes.h"
#include "Templates/Tuple.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/CoreRedirects.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectThreadContext.h"

// The paths within a /Script package that a type Python calls PythonName may have. A ScriptName, current or
// deprecated, names its type directly, and a type that has one is exposed under nothing else - not its engine name
// nor its redirected old names. Otherwise Python uses the engine name, dropping an enum's E prefix
// (unreal.SpriteCollisionMode for ESpriteCollisionMode) but keeping the C++ prefix of one that starts with a digit
// (unreal.U3DThing for U3DThing), and a core redirect's old name is a deprecated name. Python names a delegate
// signature Foo for FFoo, and flattens one declared in a class into Owner_Foo under the owner's Python name; a
// top-level delegate's own name can contain '_', so every split is a candidate.
static TArray<FString> GetPythonNameObjectPaths(const FString& PythonName)
{
	using namespace UE::Fuel;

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
			UE::Fuel::NativeClassIndex::FindModulesForType(Path, Modules, ESearchCase::CaseSensitive);
		}
		if (Modules.IsEmpty() && NamesNotInIndex.Num() < 4096)
		{
			NamesNotInIndex.Add(PythonName);
		}
		for (FName Module : Modules)
		{
			UE::Fuel::OnDemandModules::StartModule(Module, *(TEXT("Python unreal.") + PythonName));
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
			if (UE::Fuel::OnDemandModules::StartModule(FPackageName::GetShortFName(Package->GetFName()), *(TEXT("Python unreal.") + PythonName)))
			{
				return CastChecked<UField>(Candidate);
			}
		}
	}
	return nullptr;
}

// Python looked up an attribute an instance of Type doesn't have: find the function libraries with a ScriptMethod that
// Python would expose on Type or a type it derives from under that name, starting their modules if this host never
// did, and hand them back for Python to wrap. Names no library declares start nothing.
static TArray<const UClass*> ResolveMissingPythonMethod(const UStruct* Type, const FString& PythonName)
{
	using namespace UE::Fuel;

	if (!Type || !NativeClassIndex::HasScriptMethodNamed(PythonName))
	{
		return {};
	}

	TArray<NativeClassIndex::FScriptMethodLibrary> Libraries;
	for (const UStruct* Struct = Type; Struct; Struct = Struct->GetSuperStruct())
	{
		NativeClassIndex::FindScriptMethodLibraries(Struct->GetName(), PythonName, Libraries);
	}
	if (const UClass* Class = Cast<UClass>(Type))
	{
		for (const UClass* ClassWithInterfaces = Class; ClassWithInterfaces; ClassWithInterfaces = ClassWithInterfaces->GetSuperClass())
		{
			for (const FImplementedInterface& Interface : ClassWithInterfaces->Interfaces)
			{
				if (Interface.Class)
				{
					NativeClassIndex::FindScriptMethodLibraries(Interface.Class->GetName(), PythonName, Libraries);
				}
			}
		}
	}

	TArray<const UClass*> LibraryClasses;
	for (const NativeClassIndex::FScriptMethodLibrary& Library : Libraries)
	{
		if (!OnDemandModules::StartModule(Library.Module, *FString::Printf(TEXT("Python %s.%s"), *Type->GetName(), *PythonName)))
		{
			continue;
		}
		const FTopLevelAssetPath ClassPath(FName(*(TEXT("/Script/") + Library.Module.ToString())), FName(*Library.ClassName));
		if (const UClass* LibraryClass = FindObject<UClass>(ClassPath))
		{
			LibraryClasses.AddUnique(LibraryClass);
		}
	}
	return LibraryClasses;
}

// Content modules whose start-up scripts are held back, by plugin name
static TSet<FString> GDeferredContentModules;

// Content modules released by content that imports their Python types, which run their scripts whether or not one of
// their plugin's modules has loaded
static TSet<FString> GContentModulesReleasedByImport;

// A plugin's start-up script is written against its modules, and the types it names would start them and everything
// they depend on. Hold it back until one of the plugin's modules starts. A plugin with toolsets registers them there,
// and an agent can only find a registered toolset, so its script waits only when the toolset catalog stands in for them.
static bool ShouldDeferContentModuleStartup(const FPythonContentModuleInfo& ContentModule)
{
	// This host mounts plugin content itself, so the plugin manager reports these plugins neither enabled nor mounted.
	// The content module is the plugin's when its Python folder is the plugin's.
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(ContentModule.Name);
	if (!Plugin || !FPaths::IsSamePath(Plugin->GetContentDir() / TEXT("Python"), ContentModule.PythonPath))
	{
		return false;
	}
	const bool bReleasedByImport = GContentModulesReleasedByImport.Contains(ContentModule.Name);

	const FPluginDescriptor& Descriptor = Plugin->GetDescriptor();
	if (Descriptor.Plugins.ContainsByPredicate([](const FPluginReferenceDescriptor& Reference) { return Reference.Name == TEXT("ToolsetRegistry"); }))
	{
		if (!bReleasedByImport && UE::Fuel::ToolsetCatalog::ShouldDeferToolsetStartupScript(*Plugin))
		{
			GDeferredContentModules.Add(ContentModule.Name);
			return true;
		}
		GDeferredContentModules.Remove(ContentModule.Name);
		UE::Fuel::ToolsetCatalog::OnStartupScriptStarting(*Plugin);
		return false;
	}
	if (bReleasedByImport || Descriptor.Modules.IsEmpty())
	{
		return false;
	}
	for (const FModuleDescriptor& Module : Descriptor.Modules)
	{
		if (FModuleManager::Get().IsModuleLoaded(Module.Name))
		{
			GDeferredContentModules.Remove(ContentModule.Name);
			return false;
		}
	}

	GDeferredContentModules.Add(ContentModule.Name);
	return true;
}

// Held-back content modules released since, with what released them (for the log)
static TArray<TPair<FString, FString>> GReadyContentModules;
static bool GIsReadyTickerQueued = false;

// A start-up script is running. Ready scripts its module starts release wait until it has finished, not run inside it,
// where they could import from a script that is only partly run.
static bool GIsRunningStartupScripts = false;

static void QueueReadyStartupScriptsTick()
{
	if (!GReadyContentModules.IsEmpty() && !GIsReadyTickerQueued)
	{
		GIsReadyTickerQueued = true;
		FTSTicker::GetCoreTicker().AddTicker(TEXT("FuelDeferredPythonStartup"), 0.0f, [](float)
		{
			GIsReadyTickerQueued = false;
			UE::Fuel::PythonSupport::RunReadyStartupScripts();
			return false;
		});
	}
}

// A loaded module releases its plugin's held-back script. It runs once the module start that loaded it has finished,
// not from inside the module load: at the end of the outermost on-demand start, or for a module loaded some other way,
// at the end of the command that loaded it or on the next tick, whichever comes first.
static void OnModuleLoadedForDeferredStartup(FName Module)
{
	for (auto It = GDeferredContentModules.CreateIterator(); It; ++It)
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(*It);
		if (Plugin && Plugin->GetDescriptor().Modules.ContainsByPredicate([Module](const FModuleDescriptor& Descriptor) { return Descriptor.Name == Module; }))
		{
			GReadyContentModules.Emplace(*It, FString::Printf(TEXT("module '%s'"), *Module.ToString()));
			It.RemoveCurrent();
		}
	}
	QueueReadyStartupScriptsTick();
}

void UE::Fuel::PythonSupport::RunReadyStartupScripts()
{
	IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
	if (Python == nullptr || GReadyContentModules.IsEmpty())
	{
		return;
	}
	// A package load can start modules from PostLoad, where script can't call reflected functions or resolve names.
	// The scripts stay ready for the next drain: the end of the command, the next module start, or a tick.
	if (FUObjectThreadContext::Get().IsRoutingPostLoad)
	{
		return;
	}
	// A script can start modules and release more scripts, which run in this loop once it has finished
	if (GIsRunningStartupScripts)
	{
		return;
	}
	TGuardValue<bool> RunningGuard(GIsRunningStartupScripts, true);

	while (!GReadyContentModules.IsEmpty())
	{
		const TPair<FString, FString> Ready = GReadyContentModules[0];
		GReadyContentModules.RemoveAt(0);
		// Unloaded since it was held back, or loaded another way: loading it now would undo that
		if (Python->IsPythonContentModulePending(Ready.Key))
		{
			UE_LOGF(LogFuel, Display, "Running Python start-up script of plugin '%ls' for %ls", *Ready.Key, *Ready.Value);
			Python->LoadPythonContentModule(Ready.Key);
		}
	}
}

// A Python content module generates its types under /<Plugin>/Python, so content saved with one of them imports from there
static bool IsUnderPythonPackageOf(FStringView PackageName, const FString& ContentModuleName)
{
	const FString PackageRoot = TEXT("/") + ContentModuleName + TEXT("/Python");
	return PackageName.Equals(PackageRoot, ESearchCase::IgnoreCase)
		|| (PackageName.StartsWith(PackageRoot, ESearchCase::IgnoreCase) && PackageName[PackageRoot.Len()] == TEXT('/'));
}

// Scripts released by content that imports their Python types, not run yet, with the importing package (for the log)
static TArray<TPair<FString, FString>> GImportReleasedContentModules;

bool UE::Fuel::PythonSupport::ReleaseStartupScriptForPackage(FStringView PackageName)
{
	IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
	if (Python == nullptr)
	{
		return false;
	}

	FString ContentModuleName;
	bool bReleased = false;
	for (auto It = GDeferredContentModules.CreateIterator(); It; ++It)
	{
		if (IsUnderPythonPackageOf(PackageName, *It))
		{
			ContentModuleName = *It;
			It.RemoveCurrent();
			bReleased = true;
			break;
		}
	}
	// Released by a module load but not run yet: the importing package can't wait for the next drain
	if (!bReleased)
	{
		const int32 ReadyIndex = GReadyContentModules.IndexOfByPredicate([PackageName](const TPair<FString, FString>& Ready)
		{
			return IsUnderPythonPackageOf(PackageName, Ready.Key);
		});
		if (ReadyIndex != INDEX_NONE)
		{
			ContentModuleName = GReadyContentModules[ReadyIndex].Key;
			GReadyContentModules.RemoveAt(ReadyIndex);
			bReleased = true;
		}
	}
	// Unloaded since it was held back: loading it now would undo that
	if (!bReleased || !Python->IsPythonContentModulePending(ContentModuleName))
	{
		return false;
	}
	GContentModulesReleasedByImport.Add(ContentModuleName);
	GImportReleasedContentModules.Emplace(MoveTemp(ContentModuleName), FString(PackageName));
	return true;
}

void UE::Fuel::PythonSupport::RunStartupScriptsForImports()
{
	IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
	if (Python == nullptr)
	{
		return;
	}
	// A script can't call reflected functions from PostLoad. Leave these to the next drain: the importing package
	// loads without their types, which fails its exports of them but doesn't end the process.
	if (FUObjectThreadContext::Get().IsRoutingPostLoad)
	{
		for (TPair<FString, FString>& Released : GImportReleasedContentModules)
		{
			UE_LOGF(LogFuel, Warning, "Python start-up script of plugin '%ls' can't run during PostLoad; %ls loads without its types", *Released.Key, *Released.Value);
			Released.Value = TEXT("an import during PostLoad of ") + Released.Value;
			GReadyContentModules.Add(MoveTemp(Released));
		}
		GImportReleasedContentModules.Reset();
		QueueReadyStartupScriptsTick();
		return;
	}

	// Run now, not through the ready list: the importing package can't load without the type. Nested: a script here
	// can load content needing another released script, and that load runs it first.
	if (GImportReleasedContentModules.IsEmpty())
	{
		return;
	}
	{
		TGuardValue<bool> RunningGuard(GIsRunningStartupScripts, true);
		while (!GImportReleasedContentModules.IsEmpty())
		{
			const TPair<FString, FString> Released = GImportReleasedContentModules[0];
			GImportReleasedContentModules.RemoveAt(0);
			if (Python->IsPythonContentModulePending(Released.Key))
			{
				UE_LOGF(LogFuel, Display, "Running Python start-up script of plugin '%ls' for an import of %ls", *Released.Key, *Released.Value);
				Python->LoadPythonContentModule(Released.Key);
			}
		}
	}
	// Scripts these released by starting modules; does nothing while an outer script is still running
	UE::Fuel::PythonSupport::RunReadyStartupScripts();
}

void UE::Fuel::PythonSupport::BindResolvers()
{
	IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
	if (Python == nullptr)
	{
		return;
	}

	FOnPythonResolveMissingUnrealName& Resolver = Python->OnResolveMissingUnrealName();
	if (ensureMsgf(!Resolver.IsBound(), TEXT("Another resolver already owns OnResolveMissingUnrealName")))
	{
		Resolver.BindStatic(&ResolveMissingPythonName);
		UE::Fuel::AddShutdownCleanup(TEXT("Python resolver"), []()
		{
			if (IPythonScriptPlugin* PythonAtShutdown = IPythonScriptPlugin::Get())
			{
				PythonAtShutdown->OnResolveMissingUnrealName().Unbind();
			}
		});
	}

	FOnPythonResolveMissingUnrealMethod& MethodResolver = Python->OnResolveMissingUnrealMethod();
	if (ensureMsgf(!MethodResolver.IsBound(), TEXT("Another resolver already owns OnResolveMissingUnrealMethod")))
	{
		MethodResolver.BindStatic(&ResolveMissingPythonMethod);
		UE::Fuel::AddShutdownCleanup(TEXT("Python method resolver"), []()
		{
			if (IPythonScriptPlugin* PythonAtShutdown = IPythonScriptPlugin::Get())
			{
				PythonAtShutdown->OnResolveMissingUnrealMethod().Unbind();
			}
		});
	}

	FOnPythonShouldDeferContentModuleStartup& DeferStartup = Python->OnShouldDeferContentModuleStartup();
	if (ensureMsgf(!DeferStartup.IsBound(), TEXT("Another host already owns OnShouldDeferContentModuleStartup")))
	{
		DeferStartup.BindStatic(&ShouldDeferContentModuleStartup);
		const FDelegateHandle ContentModuleLoadedHandle = Python->OnPythonContentModuleLoaded().AddLambda([](const FPythonContentModuleInfo& ContentModule)
		{
			UE::Fuel::ToolsetCatalog::OnStartupScriptFinished(ContentModule.Name);
		});
		const FDelegateHandle ModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddLambda([](FName Module, EModuleChangeReason Reason)
		{
			if (Reason == EModuleChangeReason::ModuleLoaded && !GDeferredContentModules.IsEmpty())
			{
				OnModuleLoadedForDeferredStartup(Module);
			}
		});
		UE::Fuel::AddShutdownCleanup(TEXT("Python deferred start-up scripts"), [ModulesChangedHandle, ContentModuleLoadedHandle]()
		{
			FModuleManager::Get().OnModulesChanged().Remove(ModulesChangedHandle);
			if (IPythonScriptPlugin* PythonAtShutdown = IPythonScriptPlugin::Get())
			{
				PythonAtShutdown->OnPythonContentModuleLoaded().Remove(ContentModuleLoadedHandle);
				PythonAtShutdown->OnShouldDeferContentModuleStartup().Unbind();
			}
			GDeferredContentModules.Empty();
			GReadyContentModules.Empty();
			GContentModulesReleasedByImport.Empty();
		});
	}
}
