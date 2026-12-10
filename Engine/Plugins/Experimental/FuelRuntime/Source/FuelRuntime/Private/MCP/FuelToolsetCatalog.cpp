// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FuelToolsetCatalog.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Fuel.h"
#include "FuelMcpIntegration.h"
#include "FuelPythonSupport.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Hash/xxhash.h"
#include "Interfaces/IPluginManager.h"
#include "IPythonScriptPlugin.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "OnDemandModules.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Templates/SharedPointer.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/ToolsetJsonSchema.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "UObject/Class.h"
#include "UObject/Package.h"

namespace UE::Fuel::ToolsetCatalog
{
	namespace Private
	{
		using UE::ToolsetRegistry::FToolset;
		using UE::ToolsetRegistry::FToolsetJsonSchema;
		using UE::ToolsetRegistry::FToolsetRegistry;

		// Bumped when the file's layout or what a stand-in needs from it changes
		static constexpr int32 CatalogVersion = 1;

		struct FCatalogToolset
		{
			FString Name;
			FString Version;
			FString Description;
			bool bAnswersUnattributedCalls = true;
			TSharedPtr<FJsonObject> Schema;
		};

		struct FCatalogPlugin
		{
			FString Key;
			TArray<FCatalogToolset> Toolsets;
		};

		static bool GIsActive = false;
		static FString GCatalogPath;

		// The catalog as read, by plugin
		static TMap<FName, FCatalogPlugin> GCatalog;

		// Each toolset plugin's key this boot, from its files and the files of the code that hosts toolsets
		static TMap<FName, FString> GPluginKeys;

		// Plugins whose toolsets are stand-ins this boot
		static TSet<FName> GCoveredPlugins;

		// Covered plugins loaded since boot, whose stand-ins have given way to the toolsets they stand in for
		static TSet<FName> GLoadedCoveredPlugins;

		// Modules of covered plugins, by module
		static TMap<FName, FName> GCoveredPluginModules;

		// What plugins loaded at boot registered, by plugin
		static TMap<FName, TSet<FString>> GRecordedToolsets;

		// Toolsets registered before a start-up script started, by its plugin
		static TMap<FName, TSet<FString>> GStartupScriptSnapshots;

		// Kept for the process lifetime: a stand-in that gives way can still be running the call that made it give way
		static TArray<TSharedPtr<FToolset>> GStandIns;

		static bool GIsDirty = false;
		static bool GIsWriteQueued = false;

		static void AppendFileStamps(const FString& Directory, FStringView Extension, TArray<FString>& OutStamps)
		{
			IFileManager::Get().IterateDirectoryStatRecursively(*Directory, [&Directory, Extension, &OutStamps](const TCHAR* Path, const FFileStatData& Stat)
			{
				const FStringView PathView(Path);
				if (Stat.bIsDirectory || !PathView.EndsWith(Extension, ESearchCase::IgnoreCase) || PathView.Contains(TEXT("__pycache__")))
				{
					return true;
				}
				OutStamps.Add(FString::Printf(TEXT("%.*s|%lld|%lld"), PathView.Len() - Directory.Len(), PathView.GetData() + Directory.Len(), Stat.FileSize, Stat.ModificationTime.GetTicks()));
				return true;
			});
		}

		static void AppendPluginStamps(const IPlugin& Plugin, TArray<FString>& OutStamps)
		{
			const FString DescriptorFile = Plugin.GetDescriptorFileName();
			OutStamps.Add(FString::Printf(TEXT("%s|%lld|%lld"), *FPaths::GetCleanFilename(DescriptorFile), IFileManager::Get().FileSize(*DescriptorFile), IFileManager::Get().GetTimeStamp(*DescriptorFile).GetTicks()));
			const FString ModuleExtension = FString(TEXT(".")) + FPlatformProcess::GetModuleExtension();
			AppendFileStamps(Plugin.GetBaseDir() / TEXT("Binaries") / FPlatformProcess::GetBinariesSubdirectory(), ModuleExtension, OutStamps);
			AppendFileStamps(Plugin.GetContentDir() / TEXT("Python"), TEXT(".py"), OutStamps);
		}

		static FString HashStamps(TArray<FString>& Stamps)
		{
			Stamps.Sort();
			const FTCHARToUTF8 Utf8(*FString::Join(Stamps, TEXT("\n")));
			return FString::Printf(TEXT("%016llx"), FXxHash64::HashBuffer(Utf8.Get(), Utf8.Length()).Hash);
		}

		// What every toolset also depends on: the registry that builds them, the host that lists them, the list of
		// toolset plugins, and the executable, which holds all of their code in a monolithic build
		static const FString& GetHostStamps()
		{
			static const FString HostStamps = []()
			{
				TArray<FString> Stamps;
				for (const TCHAR* HostPlugin : { TEXT("ToolsetRegistry"), TEXT("ModelContextProtocol"), TEXT("FuelRuntime"), TEXT("AllToolsets") })
				{
					if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(HostPlugin))
					{
						AppendPluginStamps(*Plugin, Stamps);
					}
				}
				const FString Executable = FPlatformProcess::ExecutablePath();
				Stamps.Add(FString::Printf(TEXT("%s|%lld|%lld"), *FPaths::GetCleanFilename(Executable), IFileManager::Get().FileSize(*Executable), IFileManager::Get().GetTimeStamp(*Executable).GetTicks()));
				return HashStamps(Stamps);
			}();
			return HostStamps;
		}

		static const FString& GetPluginKey(const IPlugin& Plugin)
		{
			const FName PluginName(*Plugin.GetName());
			if (const FString* Key = GPluginKeys.Find(PluginName))
			{
				return *Key;
			}
			TArray<FString> Stamps;
			Stamps.Add(GetHostStamps());
			AppendPluginStamps(Plugin, Stamps);
			return GPluginKeys.Add(PluginName, HashStamps(Stamps));
		}

		// Plugins with a module loaded before the catalog was read; their toolsets are registered at boot without it
		static TSet<FName> GPluginsLoadedAtStart;

		static bool HasLoadedModule(const IPlugin& Plugin)
		{
			for (const FModuleDescriptor& Module : Plugin.GetDescriptor().Modules)
			{
				if (FModuleManager::Get().IsModuleLoaded(Module.Name))
				{
					return true;
				}
			}
			return false;
		}

		// The plugin that defines a toolset, from its name: "Module.Class" for a native class, "package.module.Class"
		// for a Python one. Crediting whatever registered while a plugin loaded isn't enough: loading one plugin can
		// register toolsets defined by others.
		static FName FindDefiningPlugin(const FString& ToolsetName)
		{
			static TMap<FName, FName> ModuleOwners;
			static TMap<FString, FName> PythonPackageOwners;
			static bool bHasOwners = false;
			if (!bHasOwners)
			{
				bHasOwners = true;
				for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
				{
					const FName PluginName(*Plugin->GetName());
					for (const FModuleDescriptor& Module : Plugin->GetDescriptor().Modules)
					{
						ModuleOwners.Add(Module.Name, PluginName);
					}
					if (!Plugin->CanContainContent())
					{
						continue;
					}
					TMap<FString, FName>& PackageOwners = PythonPackageOwners;
					IFileManager::Get().IterateDirectory(*(Plugin->GetContentDir() / TEXT("Python")), [&PackageOwners, PluginName](const TCHAR* Path, bool bIsDirectory)
					{
						if (!bIsDirectory && FPaths::GetExtension(Path) != TEXT("py"))
						{
							return true;
						}
						// A package two plugins share has no single owner; NAME_None sends it to the fallback
						const FString Package = FPaths::GetBaseFilename(Path);
						if (const FName* Owner = PackageOwners.Find(Package); Owner != nullptr && *Owner != PluginName)
						{
							PackageOwners.Add(Package, NAME_None);
						}
						else
						{
							PackageOwners.Add(Package, PluginName);
						}
						return true;
					});
				}
			}

			int32 DotIndex = INDEX_NONE;
			if (!ToolsetName.FindChar(TEXT('.'), DotIndex))
			{
				return NAME_None;
			}
			const FString Head = ToolsetName.Left(DotIndex);
			if (ToolsetName.Find(TEXT("."), ESearchCase::CaseSensitive, ESearchDir::FromStart, DotIndex + 1) == INDEX_NONE)
			{
				if (const FName* Owner = ModuleOwners.Find(FName(*Head)))
				{
					return *Owner;
				}
			}
			if (const FName* Owner = PythonPackageOwners.Find(Head))
			{
				return *Owner;
			}
			return NAME_None;
		}

		static TSet<FString> SnapshotToolsetNames()
		{
			TSet<FString> Names;
			if (FToolsetRegistry* Registry = FToolsetRegistry::Get())
			{
				Registry->ForEachToolset([&Names](const FString& Name, const FToolset&)
				{
					Names.Add(Name);
				});
			}
			return Names;
		}

		static void QueueWrite();

		static void Record(FName PluginName, const TSet<FString>& Before)
		{
			TSet<FString>& Recorded = GRecordedToolsets.FindOrAdd(PluginName);
			for (const FString& Name : SnapshotToolsetNames())
			{
				if (!Before.Contains(Name))
				{
					Recorded.Add(Name);
				}
			}
			GIsDirty = true;
			QueueWrite();
		}

		// Name filters and permission providers change what a toolset's schema shows, and the catalog keeps one schema
		static bool IsRegistryUnfiltered()
		{
			const FToolsetRegistry* Registry = FToolsetRegistry::Get();
			return Registry != nullptr
				&& Registry->GetBlockedNames().IsEmpty()
				&& Registry->GetAllowedNames().IsEmpty()
				&& Registry->GetToolsetPermissionProviders().IsEmpty();
		}

		static bool LoadCatalog()
		{
			FString Text;
			if (!FFileHelper::LoadFileToString(Text, *GCatalogPath))
			{
				return false;
			}
			TSharedPtr<FJsonObject> Root;
			if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid() || Root->GetIntegerField(TEXT("Version")) != CatalogVersion)
			{
				UE_LOGF(LogFuel, Display, "Ignoring toolset catalog %ls: unreadable or from another version", *GCatalogPath);
				return false;
			}
			// A different toolset list or executable can change any entry, including which plugins have one
			if (Root->GetStringField(TEXT("HostKey")) != GetHostStamps())
			{
				UE_LOGF(LogFuel, Display, "Ignoring toolset catalog %ls: the toolset list or the code hosting toolsets changed", *GCatalogPath);
				return false;
			}
			const TSharedPtr<FJsonObject>* Plugins = nullptr;
			if (!Root->TryGetObjectField(TEXT("Plugins"), Plugins))
			{
				return false;
			}
			for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& PluginValue : (*Plugins)->Values)
			{
				const TSharedPtr<FJsonObject> PluginObject = PluginValue.Value->AsObject();
				if (!PluginObject.IsValid())
				{
					continue;
				}
				FCatalogPlugin& Plugin = GCatalog.Add(FName(*PluginValue.Key));
				Plugin.Key = PluginObject->GetStringField(TEXT("Key"));
				for (const TSharedPtr<FJsonValue>& ToolsetValue : PluginObject->GetArrayField(TEXT("Toolsets")))
				{
					const TSharedPtr<FJsonObject> ToolsetObject = ToolsetValue->AsObject();
					const TSharedPtr<FJsonObject>* Schema = nullptr;
					if (!ToolsetObject.IsValid() || !ToolsetObject->TryGetObjectField(TEXT("Schema"), Schema))
					{
						continue;
					}
					FCatalogToolset& Toolset = Plugin.Toolsets.AddDefaulted_GetRef();
					Toolset.Name = ToolsetObject->GetStringField(TEXT("Name"));
					Toolset.Version = ToolsetObject->GetStringField(TEXT("Version"));
					Toolset.Description = ToolsetObject->GetStringField(TEXT("Description"));
					Toolset.bAnswersUnattributedCalls = ToolsetObject->GetBoolField(TEXT("AnswersUnattributedCalls"));
					Toolset.Schema = *Schema;
				}
			}
			return true;
		}

		static void WriteCatalog()
		{
			FToolsetRegistry* Registry = FToolsetRegistry::Get();
			if (Registry == nullptr)
			{
				return;
			}
			if (!IsRegistryUnfiltered())
			{
				UE_LOGF(LogFuel, Display, "Not writing toolset catalog %ls: toolset name filters or permission providers are active", *GCatalogPath);
				GIsDirty = false;
				return;
			}

			TSharedRef<FJsonObject> Plugins = MakeShared<FJsonObject>();
			int32 NumToolsets = 0;
			for (const FName PluginName : GCoveredPlugins)
			{
				const FCatalogPlugin* Plugin = GCatalog.Find(PluginName);
				if (Plugin == nullptr || GRecordedToolsets.Contains(PluginName))
				{
					continue;
				}
				TSharedRef<FJsonObject> PluginObject = MakeShared<FJsonObject>();
				PluginObject->SetStringField(TEXT("Key"), Plugin->Key);
				TArray<TSharedPtr<FJsonValue>> Toolsets;
				for (const FCatalogToolset& Toolset : Plugin->Toolsets)
				{
					TSharedRef<FJsonObject> ToolsetObject = MakeShared<FJsonObject>();
					ToolsetObject->SetStringField(TEXT("Name"), Toolset.Name);
					ToolsetObject->SetStringField(TEXT("Version"), Toolset.Version);
					ToolsetObject->SetStringField(TEXT("Description"), Toolset.Description);
					ToolsetObject->SetBoolField(TEXT("AnswersUnattributedCalls"), Toolset.bAnswersUnattributedCalls);
					ToolsetObject->SetObjectField(TEXT("Schema"), Toolset.Schema);
					Toolsets.Add(MakeShared<FJsonValueObject>(MoveTemp(ToolsetObject)));
				}
				NumToolsets += Toolsets.Num();
				PluginObject->SetArrayField(TEXT("Toolsets"), MoveTemp(Toolsets));
				Plugins->SetObjectField(PluginName.ToString(), MoveTemp(PluginObject));
			}
			// A toolset plugin loaded this boot gets an entry even if it defines nothing, so its start-up script waits next boot
			TMap<FName, TArray<FString>> ToolsetsByPlugin;
			TMap<FString, FName> CreditedPlugins;
			TSet<FString> MultiplyCredited;
			for (const TPair<FName, TSet<FString>>& Recorded : GRecordedToolsets)
			{
				ToolsetsByPlugin.FindOrAdd(Recorded.Key);
				for (const FString& Name : Recorded.Value)
				{
					const FName* Credited = CreditedPlugins.Find(Name);
					if (Credited != nullptr && *Credited != Recorded.Key)
					{
						MultiplyCredited.Add(Name);
					}
					CreditedPlugins.Add(Name, Recorded.Key);
				}
			}
			Registry->ForEachToolset([&ToolsetsByPlugin, &CreditedPlugins, &MultiplyCredited](const FString& Name, const FToolset&)
			{
				FName PluginName = FindDefiningPlugin(Name);
				if (PluginName.IsNone() && !MultiplyCredited.Contains(Name))
				{
					PluginName = CreditedPlugins.FindRef(Name);
				}
				if (PluginName.IsNone() || GPluginsLoadedAtStart.Contains(PluginName))
				{
					return;
				}
				if (GCoveredPlugins.Contains(PluginName) && !GLoadedCoveredPlugins.Contains(PluginName))
				{
					return;
				}
				ToolsetsByPlugin.FindOrAdd(PluginName).Add(Name);
			});

			for (const TPair<FName, TArray<FString>>& PluginToolsets : ToolsetsByPlugin)
			{
				const TSharedPtr<IPlugin> OwningPlugin = IPluginManager::Get().FindPlugin(PluginToolsets.Key.ToString());
				if (!OwningPlugin.IsValid())
				{
					continue;
				}
				TSharedRef<FJsonObject> PluginObject = MakeShared<FJsonObject>();
				PluginObject->SetStringField(TEXT("Key"), GetPluginKey(*OwningPlugin));
				TArray<TSharedPtr<FJsonValue>> Toolsets;
				for (const FString& Name : PluginToolsets.Value)
				{
					// Disabled toolsets aren't found; they aren't offered either
					const TSharedPtr<FToolset> Toolset = Registry->Find(Name);
					if (!Toolset.IsValid())
					{
						continue;
					}
					const FToolsetJsonSchema Schema = Toolset->GetJsonSchema();
					if (Schema.IsEmpty())
					{
						continue;
					}
					TSharedRef<FJsonObject> ToolsetObject = MakeShared<FJsonObject>();
					ToolsetObject->SetStringField(TEXT("Name"), Name);
					ToolsetObject->SetStringField(TEXT("Version"), Toolset->GetToolsetVersion());
					ToolsetObject->SetStringField(TEXT("Description"), Toolset->GetToolsetDescription());
					ToolsetObject->SetBoolField(TEXT("AnswersUnattributedCalls"), Toolset->AnswersUnattributedCalls());
					ToolsetObject->SetObjectField(TEXT("Schema"), Schema.GetJsonObject());
					Toolsets.Add(MakeShared<FJsonValueObject>(MoveTemp(ToolsetObject)));
				}
				NumToolsets += Toolsets.Num();
				PluginObject->SetArrayField(TEXT("Toolsets"), MoveTemp(Toolsets));
				Plugins->SetObjectField(PluginToolsets.Key.ToString(), MoveTemp(PluginObject));
			}

			TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
			Root->SetNumberField(TEXT("Version"), CatalogVersion);
			Root->SetStringField(TEXT("HostKey"), GetHostStamps());
			Root->SetObjectField(TEXT("Plugins"), Plugins);
			FString Text;
			FJsonSerializer::Serialize(Root, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
			if (FFileHelper::SaveStringToFile(Text, *GCatalogPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
			{
				UE_LOGF(LogFuel, Display, "Wrote toolset catalog %ls: %d plugin(s), %d toolset(s)", *GCatalogPath, Plugins->Values.Num(), NumToolsets);
				GIsDirty = false;
			}
			else
			{
				UE_LOGF(LogFuel, Warning, "Couldn't write toolset catalog %ls", *GCatalogPath);
			}
		}

		// Start-up scripts run before the first tick, so a write then has every toolset the boot registered
		static void QueueWrite()
		{
			if (GIsWriteQueued)
			{
				return;
			}
			GIsWriteQueued = true;
			FTSTicker::GetCoreTicker().AddTicker(TEXT("FuelToolsetCatalog"), 0.0f, [](float)
			{
				GIsWriteQueued = false;
				// A script that raised never reports finishing, but it has stopped by now
				TMap<FName, TSet<FString>> Unfinished = MoveTemp(GStartupScriptSnapshots);
				GStartupScriptSnapshots.Reset();
				for (const TPair<FName, TSet<FString>>& Snapshot : Unfinished)
				{
					Record(Snapshot.Key, Snapshot.Value);
				}
				if (GIsDirty)
				{
					WriteCatalog();
				}
				return false;
			});
		}

		static void RegisterToolsetClassesOfModules(const TSet<FName>& Modules)
		{
			TSet<FName> Packages;
			for (const FName Module : Modules)
			{
				Packages.Add(FName(*(TEXT("/Script/") + Module.ToString())));
			}
			MCP::RegisterToolsetClasses([&Packages](const UClass& Class)
			{
				return Packages.Contains(Class.GetOutermost()->GetFName());
			});
		}

		static bool LoadCoveredPlugin(FName PluginName, const FString& ForToolset, FString& OutError);

		class FStandInToolset final : public FToolset
		{
		public:
			FStandInToolset(FName InPluginName, const FCatalogToolset& InEntry)
				: PluginName(InPluginName)
				, Entry(InEntry)
			{
			}

			virtual FString GetToolsetName() const override
			{
				return Entry.Name;
			}

			virtual FString GetToolsetVersion() const override
			{
				return Entry.Version;
			}

			virtual FString GetToolsetDescription() const override
			{
				return Entry.Description;
			}

			virtual bool IsValid() const override
			{
				return !GLoadedCoveredPlugins.Contains(PluginName);
			}

			virtual bool AnswersUnattributedCalls() const override
			{
				return Entry.bAnswersUnattributedCalls;
			}

		protected:
			virtual TFuture<TValueOrError<FString, FString>> ExecuteToolInternal(const FString& ToolName, const FString& JsonInput, UE::ToolsetRegistry::FToolCallContext Context) override
			{
				FString Error;
				if (LoadCoveredPlugin(PluginName, Entry.Name, Error))
				{
					const TSharedPtr<FToolset> Toolset = FToolsetRegistry::Get()->Find(Entry.Name);
					if (Toolset.IsValid() && Toolset.Get() != this)
					{
						return Toolset->ExecuteTool(ToolName, JsonInput, MoveTemp(Context));
					}
					Error = FString::Printf(TEXT("Toolset '%s' didn't register when its plugin '%s' loaded"), *Entry.Name, *PluginName.ToString());
					// What the plugin registers changed without its files changing; record it again next boot
					GCoveredPlugins.Remove(PluginName);
					GIsDirty = true;
					QueueWrite();
				}
				UE_LOGF(LogFuel, Warning, "%ls", *Error);
				return MakeFulfilledPromise<TValueOrError<FString, FString>>(MakeError(MoveTemp(Error))).GetFuture();
			}

			virtual FToolsetJsonSchema GetJsonSchemaInternal() const override
			{
				return FToolsetJsonSchema(Entry.Schema.ToSharedRef());
			}

		private:
			FName PluginName;
			FCatalogToolset Entry;
		};

		static void CoverPlugin(const IPlugin& Plugin, const FCatalogPlugin& CatalogPlugin)
		{
			const FName PluginName(*Plugin.GetName());
			GCoveredPlugins.Add(PluginName);
			for (const FModuleDescriptor& Module : Plugin.GetDescriptor().Modules)
			{
				GCoveredPluginModules.Add(Module.Name, PluginName);
			}
			// Its toolsets are about to register for real, so its stand-ins mustn't hold their names
			if (HasLoadedModule(Plugin))
			{
				GLoadedCoveredPlugins.Add(PluginName);
			}
			FToolsetRegistry* Registry = FToolsetRegistry::Get();
			for (const FCatalogToolset& Toolset : CatalogPlugin.Toolsets)
			{
				TSharedPtr<FToolset> StandIn = MakeShared<FStandInToolset>(PluginName, Toolset);
				if (Registry->RegisterToolset(StandIn))
				{
					GStandIns.Add(MoveTemp(StandIn));
				}
			}
		}

		// Whether the catalog covers Plugin this boot, covering it the first time it's asked
		static bool IsCovered(const IPlugin& Plugin)
		{
			const FName PluginName(*Plugin.GetName());
			if (GCoveredPlugins.Contains(PluginName))
			{
				return true;
			}
			if (GRecordedToolsets.Contains(PluginName))
			{
				return false;
			}
			// The key is needed even without a catalog entry: writing the catalog reads it back
			const FString& PluginKey = GetPluginKey(Plugin);
			const FCatalogPlugin* CatalogPlugin = GCatalog.Find(PluginName);
			if (CatalogPlugin == nullptr || CatalogPlugin->Key != PluginKey)
			{
				return false;
			}
			CoverPlugin(Plugin, *CatalogPlugin);
			return true;
		}

		static bool LoadCoveredPlugin(FName PluginName, const FString& ForToolset, FString& OutError)
		{
			if (!IsInGameThread())
			{
				OutError = FString::Printf(TEXT("Toolset '%s' can only load its plugin on the game thread"), *ForToolset);
				return false;
			}
			const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName.ToString());
			if (!Plugin.IsValid())
			{
				OutError = FString::Printf(TEXT("Toolset '%s' comes from plugin '%s', which isn't known"), *ForToolset, *PluginName.ToString());
				return false;
			}
			if (!GLoadedCoveredPlugins.Contains(PluginName))
			{
				UE_LOGF(LogFuel, Display, "Loading plugin '%ls' for a call to toolset '%ls'", *PluginName.ToString(), *ForToolset);
				GLoadedCoveredPlugins.Add(PluginName);
			}

			TSet<FName> Modules;
			for (const FModuleDescriptor& Module : Plugin->GetDescriptor().Modules)
			{
				if (FModuleManager::Get().ModuleExists(*Module.Name.ToString()))
				{
					OnDemandModules::StartModule(Module.Name, ForToolset);
					Modules.Add(Module.Name);
				}
			}
			// A toolset class can come from a module the plugin's modules depend on, which no one registers
			MCP::RegisterToolsetClasses([](const UClass&) { return true; });

			if (IPythonScriptPlugin* Python = IPythonScriptPlugin::Get())
			{
				if (Python->IsPythonContentModulePending(PluginName.ToString()))
				{
					Python->LoadPythonContentModule(PluginName.ToString());
				}
			}
			PythonSupport::RunReadyStartupScripts();
			return true;
		}

		static TSet<FName> GPluginsToFinishLoading;

		// Once part of a covered plugin starts, all its stand-ins give way, so the rest of it has to start too: the
		// module or script that started may not be the one that registers a given toolset
		static void FinishLoadingCoveredPlugin(FName PluginName)
		{
			if (!GLoadedCoveredPlugins.Contains(PluginName))
			{
				UE_LOGF(LogFuel, Display, "Loading the rest of plugin '%ls' after part of it started", *PluginName.ToString());
			}
			GLoadedCoveredPlugins.Add(PluginName);
			if (!GPluginsToFinishLoading.IsEmpty())
			{
				GPluginsToFinishLoading.Add(PluginName);
				return;
			}
			GPluginsToFinishLoading.Add(PluginName);
			// Not now: this runs while a module or script is part way through starting
			FTSTicker::GetCoreTicker().AddTicker(TEXT("FuelToolsetCatalogFinishLoading"), 0.0f, [](float)
			{
				TSet<FName> Plugins = MoveTemp(GPluginsToFinishLoading);
				GPluginsToFinishLoading.Reset();
				for (const FName Plugin : Plugins)
				{
					FString Error;
					if (!LoadCoveredPlugin(Plugin, TEXT("(rest of plugin)"), Error))
					{
						UE_LOGF(LogFuel, Warning, "%ls", *Error);
					}
				}
				return false;
			});
		}
	}

	void Initialize()
	{
		using namespace Private;
		check(IsInGameThread());
		GIsActive = true;
		GCatalogPath = FPaths::ProjectSavedDir() / TEXT("Fuel") / TEXT("ToolsetCatalog.json");
		if (FParse::Param(FCommandLine::Get(), TEXT("NoToolsetCatalog")))
		{
			UE_LOGF(LogFuel, Display, "Loading every toolset plugin at boot (-NoToolsetCatalog)");
		}
		else if (!IsRegistryUnfiltered())
		{
			UE_LOGF(LogFuel, Display, "Loading every toolset plugin at boot: toolset name filters or permission providers are active");
		}
		else if (LoadCatalog())
		{
			UE_LOGF(LogFuel, Display, "Read toolset catalog %ls: %d plugin(s)", *GCatalogPath, GCatalog.Num());
		}

		for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
		{
			if (HasLoadedModule(*Plugin))
			{
				GPluginsLoadedAtStart.Add(FName(*Plugin->GetName()));
			}
		}
		// A toolset can come from a plugin outside the toolset list that only a toolset plugin's load brought in. When
		// such a plugin changed, the plugin that brought it in may still be covered, so it's loaded here instead.
		TSet<FString> ListedToolsetPlugins;
		if (const TSharedPtr<IPlugin> AllToolsets = IPluginManager::Get().FindPlugin(TEXT("AllToolsets")))
		{
			for (const FPluginReferenceDescriptor& ToolsetRef : AllToolsets->GetDescriptor().Plugins)
			{
				ListedToolsetPlugins.Add(ToolsetRef.Name);
			}
		}
		TArray<TSharedRef<IPlugin>> ChangedUnlistedPlugins;
		for (const TPair<FName, FCatalogPlugin>& Entry : GCatalog)
		{
			const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(Entry.Key.ToString());
			if (Plugin.IsValid() && !IsCovered(*Plugin) && !ListedToolsetPlugins.Contains(Plugin->GetName()))
			{
				ChangedUnlistedPlugins.Add(Plugin.ToSharedRef());
			}
		}
		for (const TSharedRef<IPlugin>& Plugin : ChangedUnlistedPlugins)
		{
			LoadToolsetPlugin(*Plugin);
		}

		// A covered plugin's module can load before any of its tools is called. Its stand-ins give way before its
		// module starts, so toolsets it registers from StartupModule take their names.
		const FDelegateHandle ObjectsProcessedHandle = FModuleManager::Get().OnProcessLoadedObjectsCallback().AddLambda([](FName Module, bool)
		{
			if (const FName* PluginName = GCoveredPluginModules.Find(Module))
			{
				FinishLoadingCoveredPlugin(*PluginName);
			}
		});
		const FDelegateHandle ModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddLambda([](FName Module, EModuleChangeReason Reason)
		{
			if (Reason == EModuleChangeReason::ModuleLoaded && GCoveredPluginModules.Contains(Module))
			{
				RegisterToolsetClassesOfModules({ Module });
			}
		});
		// Name filters apply to stand-ins as to any toolset, but what a permission provider hides is worked out by the
		// real toolset, so a provider that registers after boot needs every covered plugin loaded
		const FDelegateHandle RegistryChangedHandle = FToolsetRegistry::Get()->OnToolsetRegistryChanged().AddLambda([](UE::ToolsetRegistry::EToolsetRegistryChange, TConstArrayView<FString>)
		{
			if (FToolsetRegistry::Get()->GetToolsetPermissionProviders().IsEmpty())
			{
				return;
			}
			for (const FName PluginName : GCoveredPlugins.Difference(GLoadedCoveredPlugins))
			{
				FinishLoadingCoveredPlugin(PluginName);
			}
		});
		QueueWrite();
		AddShutdownCleanup(TEXT("toolset catalog"), [ObjectsProcessedHandle, ModulesChangedHandle, RegistryChangedHandle]()
		{
			if (FToolsetRegistry* Registry = FToolsetRegistry::Get())
			{
				Registry->OnToolsetRegistryChanged().Remove(RegistryChangedHandle);
			}
			FModuleManager::Get().OnModulesChanged().Remove(ModulesChangedHandle);
			FModuleManager::Get().OnProcessLoadedObjectsCallback().Remove(ObjectsProcessedHandle);
			GIsActive = false;
			GCatalog.Empty();
			GPluginKeys.Empty();
			GCoveredPlugins.Empty();
			GLoadedCoveredPlugins.Empty();
			GCoveredPluginModules.Empty();
			GRecordedToolsets.Empty();
			GStartupScriptSnapshots.Empty();
			GStandIns.Empty();
			GPluginsLoadedAtStart.Empty();
			GPluginsToFinishLoading.Empty();
		});
	}

	int32 LoadToolsetPlugin(const IPlugin& ToolsetPlugin)
	{
		using namespace Private;
		if (IsCovered(ToolsetPlugin))
		{
			return 0;
		}

		const TSet<FString> Before = SnapshotToolsetNames();
		TSet<const UClass*> ToolsetClassesBefore;
		MCP::RegisterToolsetClasses([&ToolsetClassesBefore](const UClass& Class)
		{
			ToolsetClassesBefore.Add(&Class);
			return false;
		});
		TSet<FName> Modules;
		int32 NumLoaded = 0;
		for (const FModuleDescriptor& Module : ToolsetPlugin.GetDescriptor().Modules)
		{
			if (!FModuleManager::Get().ModuleExists(*Module.Name.ToString()))
			{
				continue;
			}
			Modules.Add(Module.Name);
			if (!FModuleManager::Get().IsModuleLoaded(Module.Name))
			{
				FModuleManager::Get().LoadModule(Module.Name);
				if (FModuleManager::Get().IsModuleLoaded(Module.Name))
				{
					++NumLoaded;
				}
			}
		}
		RegisterToolsetClassesOfModules(Modules);
		// A module the plugin links against can define toolsets too, and it loads with the plugin's DLLs without
		// going through the module manager, so its classes are found by being new
		MCP::RegisterToolsetClasses([&ToolsetClassesBefore](const UClass& Class)
		{
			return !ToolsetClassesBefore.Contains(&Class);
		});
		Record(FName(*ToolsetPlugin.GetName()), Before);
		return NumLoaded;
	}

	bool ShouldDeferToolsetStartupScript(const IPlugin& ToolsetPlugin)
	{
		using namespace Private;
		if (!GIsActive)
		{
			return false;
		}
		return IsCovered(ToolsetPlugin) && !GLoadedCoveredPlugins.Contains(FName(*ToolsetPlugin.GetName()));
	}

	void OnStartupScriptStarting(const IPlugin& ToolsetPlugin)
	{
		using namespace Private;
		if (!GIsActive)
		{
			return;
		}
		const FName PluginName(*ToolsetPlugin.GetName());
		if (IsCovered(ToolsetPlugin))
		{
			FinishLoadingCoveredPlugin(PluginName);
			return;
		}
		GStartupScriptSnapshots.Add(PluginName, SnapshotToolsetNames());
	}

	void OnStartupScriptFinished(FStringView PluginName)
	{
		using namespace Private;
		TSet<FString> Before;
		if (GStartupScriptSnapshots.RemoveAndCopyValue(FName(PluginName), Before))
		{
			Record(FName(PluginName), Before);
		}
	}
}
