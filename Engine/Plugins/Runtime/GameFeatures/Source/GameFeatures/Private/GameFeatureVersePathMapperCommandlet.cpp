// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameFeatureVersePathMapperCommandlet.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryState.h"
#include "Async/ParallelFor.h"
#include "Containers/StringConv.h"
#include "CoreGlobals.h"
#include "Engine/AssetManager.h"
#include "GameFeatureData.h"
#include "GameFeaturesProjectPolicies.h"
#include "GameFeaturesSubsystem.h"
#include "GameFeaturesSubsystemSettings.h"
#include "IO/IoDispatcherInternal.h"
#include "Misc/App.h"
#include "Misc/Compression.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "Misc/TVariant.h"
#include "Serialization/MemoryWriter.h"
#include "String/Split.h"
#include "HAL/FileManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Interfaces/IPluginManager.h"
#include "Logging/StructuredLog.h"
#include "InstallBundleUtils.h"
#include "JsonObjectConverter.h"
#include "Algo/Transform.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameFeatureVersePathMapperCommandlet)

DEFINE_LOG_CATEGORY_STATIC(LogGameFeatureVersePathMapper, Log, All);

namespace GameFeatureVersePathMapper
{
	struct FArgs
	{
		FString DevARPath;

		/**
		 * From -ReferencedSet=path. Non-empty enables DevAR row filtering against the cook's ReferencedSet.txt
		 * (written by JoinCookOutputs). Legacy callers that don't pass the flag run unfiltered.
		 */
		FString ReferencedSetPath;

		FString OutputPath;

		const ITargetPlatform* TargetPlatform = nullptr;

		bool bWithDynamicCookPlugins = true;

		bool bSerializeVerseLookupBinary = false;

		static TOptional<FArgs> Parse(const TCHAR* CmdLineParams)
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Display, "Parsing command line");

			FArgs Args;

			// Optional path to dev asset registry
			FString DevARFilename;
			if (FParse::Value(CmdLineParams, TEXT("-DevAR="), DevARFilename))
			{
				if (IFileManager::Get().FileExists(*DevARFilename) && FPathViews::GetExtension(DevARFilename) == TEXTVIEW("bin"))
				{
					UE_LOGFMT(LogGameFeatureVersePathMapper, Display, "Using dev asset registry path '{Path}'", DevARFilename);
					Args.DevARPath = DevARFilename;
				}
				else
				{
					UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "-DevAR did not specify a valid path.");
					return {};
				}
			}

			// Required output path
			if (!FParse::Value(CmdLineParams, TEXT("-Output="), Args.OutputPath))
			{
				UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "-Output is required.");
				return {};
			}

			// Required target platform
			FString TargetPlatformName;
			if (FParse::Value(CmdLineParams, TEXT("-Platform="), TargetPlatformName))
			{
				if (const ITargetPlatform* TargetPlatform = GetTargetPlatformManagerRef().FindTargetPlatform(TargetPlatformName))
				{
					UE_LOGFMT(LogGameFeatureVersePathMapper, Display, "Using target platform '{Platform}'", TargetPlatformName);
					Args.TargetPlatform = TargetPlatform;
				}
				else
				{
					UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Could not find target platfom '{Platform}'.", TargetPlatformName);
					return {};
				}
			}
			else
			{
				UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "-Platform is required.");
				return {};
			}

			bool bSkipDynamicCooked = false;
			if (FParse::Bool(CmdLineParams, TEXT("-SkipDynamicCookPlugins="), bSkipDynamicCooked))
			{
				Args.bWithDynamicCookPlugins = !bSkipDynamicCooked;
			}

			FString ReferencedSetFilename;
			if (FParse::Value(CmdLineParams, TEXT("-ReferencedSet="), ReferencedSetFilename))
			{
				if (IFileManager::Get().FileExists(*ReferencedSetFilename))
				{
					Args.ReferencedSetPath = MoveTemp(ReferencedSetFilename);
				}
				else
				{
					UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "-ReferencedSet did not specify a valid path.");
					return {};
				}
			}

			Args.bSerializeVerseLookupBinary = FParse::Param(CmdLineParams, TEXT("WriteLookupBinary"));

			return Args;
		}
	};

	static const TMap<FString, TArray<FString>> GetImplicitDependenciesConfig()
	{
		TMap<FString, TArray<FString>> Result;

		FConfigFile DependentPluginsConfig;
		FConfigCacheIni::LoadLocalIniFile(DependentPluginsConfig, TEXT("DependentPlugins"), true);

		TArray<FString> ConfigLines;
		DependentPluginsConfig.GetArray(
			TEXT("/Script/DependentPluginsEditor.DependentPluginsSettings"),
			TEXT("DependentPlugins"),
			ConfigLines);

		for (const FString& ConfigLine : ConfigLines)
		{
			FString PluginName;
			if (FParse::Value(*ConfigLine, TEXT("Plugin="), PluginName))
			{
				PluginName = PluginName.Replace(TEXT("\""), TEXT(""));

				const int32 MarkerStart = ConfigLine.Find(TEXT("DependentPlugins=("), ESearchCase::CaseSensitive);
				if (MarkerStart != INDEX_NONE)
				{
					const int32 ListStart = MarkerStart + FCString::Strlen(TEXT("DependentPlugins=("));
					const int32 ListEnd = ConfigLine.Find(TEXT(")"), ESearchCase::CaseSensitive, ESearchDir::FromStart, ListStart);
					if (ListEnd != INDEX_NONE)
					{
						TArray<FString> Dependencies;
						ConfigLine.Mid(ListStart, ListEnd - ListStart).ParseIntoArray(Dependencies, TEXT(","), true);

						for (FString& Dependency : Dependencies)
						{
							Dependency = Dependency.Replace(TEXT("\""), TEXT("")).TrimStartAndEnd();
						}

						Result.FindOrAdd(PluginName).Append(MoveTemp(Dependencies));
					}
				}
			}
		}

		return Result;
	}

	FString GetVerseAppDomain()
	{
		FString AppDomain;
		if (!GConfig->GetString(TEXT("Verse"), TEXT("AppDomain"), AppDomain, GGameIni))
		{
			AppDomain = FPaths::Combine(TEXTVIEW("/"), FString(FApp::GetProjectName()) + TEXTVIEW(".com"));
		}
		AppDomain.RemoveFromEnd(TEXTVIEW("/"));
		return AppDomain;
	}

	FString GetAltVerseAppDomain()
	{
		FString AppDomain;
		if (!GConfig->GetString(TEXT("Verse"), TEXT("AltAppDomain"), AppDomain, GGameIni))
		{
			AppDomain = {};
		}
		AppDomain.RemoveFromEnd(TEXTVIEW("/"));
		return AppDomain;
	}

	class FInstallBundleResolver
	{
		TArray<TPair<FString, TArray<FRegexPattern>>> BundleRegexList;
		TMap<FString, FString> RegexMatchCache;
		FTransactionallySafeRWLock CachedRegexMatchLock;

	public:
		FInstallBundleResolver(const TCHAR* IniPlatformName = nullptr)
		{
			FConfigFile MaybeLoadedConfig;
			const FConfigFile* InstallBundleConfig = IniPlatformName ?
				GConfig->FindOrLoadPlatformConfig(MaybeLoadedConfig, *GInstallBundleIni, IniPlatformName) :
				GConfig->FindConfigFile(GInstallBundleIni);

			// We want to load regex even if PlatformChunkID=-1 to make sure we map GFPs that are not packaged
			BundleRegexList = InstallBundleUtil::LoadBundleRegexFromConfig(*InstallBundleConfig);
		}

		FString Resolve(const FStringView& PluginName, const FString& ChunkPattern)
		{
			FString InstallBundleName = UGameFeaturesSubsystem::Get().GetInstallBundleName(PluginName);
			if (InstallBundleName.IsEmpty() && !ChunkPattern.IsEmpty())
			{
				{
					UE::TReadScopeLock ReadLock(CachedRegexMatchLock);
					if (FString* CachedInstallBundleName = RegexMatchCache.Find(ChunkPattern))
					{
						InstallBundleName = *CachedInstallBundleName;
						return InstallBundleName;
					}
				}
				if (InstallBundleUtil::MatchBundleRegex(BundleRegexList, ChunkPattern, InstallBundleName))
				{
					UE::TWriteScopeLock WriteLock(CachedRegexMatchLock);
					RegexMatchCache.Add(ChunkPattern, InstallBundleName);
				}
			}

			return InstallBundleName;
		}
	};

	FConfigCacheIni* GetPlatformConfigCacheIni(const FString& IniPlatformName)
	{
#if WITH_EDITOR
		FConfigCacheIni* ConfigCache = FConfigCacheIni::ForPlatform(FName(IniPlatformName));
		if (!ConfigCache)
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Warning, "Failed to find config for {PlatformName}", *IniPlatformName);
			ConfigCache = GConfig;
		}
#else
		FConfigCacheIni* ConfigCache = GConfig;
#endif
		return ConfigCache;
	}

	static bool PlatformChunksAreAlwaysResident(const ITargetPlatform* TargetPlatform /*= nullptr*/)
	{
		const FString& IniPlatformName = TargetPlatform ? TargetPlatform->IniPlatformName() : FPlatformProperties::IniPlatformName();
		FConfigCacheIni* ConfigCache = GetPlatformConfigCacheIni(IniPlatformName);

		bool bPlatformAlwaysResident = false;
		if (!ConfigCache->GetBool(TEXT("GameFeaturePlugins"), TEXT("bGFPAreAlwaysResident"), bPlatformAlwaysResident, GInstallBundleIni))
		{
			if (TargetPlatform)
			{
				bPlatformAlwaysResident = TargetPlatform->IsServerOnly() || TargetPlatform->HasEditorOnlyData();
			}
			else
			{
				// DS and cooked editor should always resolve to file protocol for now.
				bPlatformAlwaysResident = IsRunningDedicatedServer() || GIsEditor;
			}
		}

		return bPlatformAlwaysResident;
	}

	static FString GetChunkPatternFormat(const FString& IniPlatformName)
	{
		FConfigCacheIni* ConfigCache = GetPlatformConfigCacheIni(IniPlatformName);

		FString ChunkPatternFormat;
		if (!ConfigCache->GetString(TEXT("GameFeaturePlugins"), TEXT("GFPBundleRegexMatchPatternFormat"), ChunkPatternFormat, GInstallBundleIni))
		{
			ChunkPatternFormat = TEXTVIEW("chunk{Chunk}.pak");
		}

		return ChunkPatternFormat;
	}

	static FString GetChunkPattern(const FString& ChunkPatternFormat, const FString& ChunkName)
	{
		return FString::Format(*ChunkPatternFormat, FStringFormatNamedArguments{ {TEXT("Chunk"), ChunkName} });
	}

	static FString GetChunkPattern(const FString& ChunkPatternFormat, int32 Chunk)
	{
		return FString::Format(*ChunkPatternFormat, FStringFormatNamedArguments{ {TEXT("Chunk"), Chunk} });
	}

	static FString GetDevARPathForPlatform(FStringView PlatformName)
	{
		return FPaths::Combine(
			FPaths::ProjectSavedDir(), 
			TEXTVIEW("Cooked"), 
			PlatformName, 
			FApp::GetProjectName(), 
			TEXTVIEW("Metadata"), 
			TEXTVIEW("DevelopmentAssetRegistry.bin"));
	}

	static FString GetDevARPath(const FArgs& Args)
	{
		if (!Args.DevARPath.IsEmpty())
		{
			return Args.DevARPath;
		}

		if (Args.TargetPlatform)
		{
			return GetDevARPathForPlatform(Args.TargetPlatform->PlatformName());
		}

		return {};
	}

	/**
	 * ReferencedSet.txt v1 contract (written by UE::Cook::FCookDirector::WriteReferencedSet / JoinCookOutputs):
	 *   - Line 1: # Version 1 header.
	 *   - Subsequent lines: one package path per line; comments may begin with `#`; blank lines are ignored.
	 * FName comparison is case-insensitive, so package names stored in the set match AssetData.PackageName
	 * regardless of the cooker's case normalization.
	 */
	static bool TryLoadReferencedSetFromFile(const FString& FilePath, TSet<FName>& OutReferencedPackages)
	{
		TArray<FString> LoadedLines;
		if (!FFileHelper::LoadFileToStringArray(LoadedLines, *FilePath))
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Failed to read ReferencedSet file '{Path}'", FilePath);
			return false;
		}
		if (LoadedLines.IsEmpty())
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "ReferencedSet file '{Path}' is empty.", FilePath);
			return false;
		}

		// First non-empty line must be the recognized version header; anything else indicates a format
		// we don't understand yet and we refuse to silently misinterpret the body.
		bool bHeaderValidated = false;
		for (const FString& Line : LoadedLines)
		{
			const FStringView Trimmed = FStringView(Line).TrimStartAndEnd();
			if (Trimmed.IsEmpty())
			{
				continue;
			}
			if (!Trimmed.StartsWith(TEXTVIEW("# Version 1")))
			{
				UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "ReferencedSet file '{Path}' has unexpected header '{Line}'; expected '# Version 1'.", ("Path", FilePath), ("Line", FString(Trimmed)));
				return false;
			}
			bHeaderValidated = true;
			break;
		}
		if (!bHeaderValidated)
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "ReferencedSet file '{Path}' contained no header line.", FilePath);
			return false;
		}

		for (const FString& Line : LoadedLines)
		{
			const FStringView Trimmed = FStringView(Line).TrimStartAndEnd();
			if (Trimmed.IsEmpty() || Trimmed.StartsWith(TEXT('#')))
			{
				continue;
			}
			OutReferencedPackages.Add(FName(Trimmed));
		}

		if (OutReferencedPackages.IsEmpty())
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "ReferencedSet file '{Path}' contained no package lines.", FilePath);
			return false;
		}

		return true;
	}

	template<class EnumeratorFunc>
	static TMap<FString, int32> FindGFPChunksImpl(const EnumeratorFunc& Enumerator, const TSet<FName>* ReferencedPackageNames)
	{
		const IAssetRegistry& AR = IAssetRegistry::GetChecked();

		FARFilter RawFilter;
#if !WITH_EDITORONLY_DATA
		// work-around for in-memory FAssetData not having chunks set
		RawFilter.bIncludeOnlyOnDiskAssets = true;
#endif
		RawFilter.bRecursiveClasses = true;
		RawFilter.ClassPaths.Add(UGameFeatureData::StaticClass()->GetClassPathName());

		FARCompiledFilter Filter;
		AR.CompileFilter(RawFilter, Filter);

		TMap<FString, int32> GFPChunks;

		FNameBuilder PackagePathBuilder;
		auto FindGFDChunks = [&PackagePathBuilder, &GFPChunks, ReferencedPackageNames](const FAssetData& AssetData) -> bool
		{
			int32 ChunkId = -1;
			if (AssetData.GetChunkIDs().Num() > 0)
			{
				ChunkId = AssetData.GetChunkIDs()[0];
				if (AssetData.GetChunkIDs().Num() > 1)
				{
					UE_LOGFMT(LogGameFeatureVersePathMapper, Warning, "Multiple Chunks found for {Package}, using chunk {Chunk}", AssetData.PackageName, ChunkId);
				}
			}
			AssetData.PackageName.ToString(PackagePathBuilder);
			if (FStringView(PackagePathBuilder.GetData(), PackagePathBuilder.Len()).StartsWith(TEXT("/Game/Developers")))
			{
				// Ignore "Developers" data
				return true;
			}
			// DevAR produced by a prior incremental cook may still contain UGameFeatureData rows for
			// plugins that have since been disabled or removed. BuildLookup resolves each row to a
			// plugin via IPluginManager::FindPlugin and emits errors for rows whose plugin no longer
			// exists. ReferencedSet (written by this cook's JoinCookOutputs) is the authoritative list
			// of packages actually referenced by the cook session, so we intersect the DevAR
			// enumeration against it to drop stale rows.
			if (ReferencedPackageNames)
			{
				if (!ReferencedPackageNames->Contains(AssetData.PackageName))
				{
					return true;
				}
			}
			FStringView PackageRoot = FPathViews::GetMountPointNameFromPath(PackagePathBuilder);
			GFPChunks.Emplace(PackageRoot, ChunkId);

			return true;
		};

		Enumerator(Filter, FindGFDChunks);

		// Find any GFPs that don't have content and assign them to chunk0
		const UGameFeaturesSubsystemSettings* GameFeaturesSettings = GetDefault<UGameFeaturesSubsystemSettings>();
		IPluginManager& PluginMan = IPluginManager::Get();
		TArray<TSharedRef<IPlugin>> AllPlugins = PluginMan.GetDiscoveredPlugins();
		for (const TSharedRef<IPlugin>& Plugin : AllPlugins)
		{
			if (Plugin->CanContainContent())
			{
				continue;
			}

			if (GFPChunks.Contains(Plugin->GetName()))
			{
				continue;
			}

			if (!GameFeaturesSettings->IsValidGameFeaturePlugin(Plugin->GetDescriptorFileName()))
			{
				continue;
			}

			GFPChunks.Emplace(Plugin->GetName(), 0);
		}

		return GFPChunks;
	}

	static TMap<FString, int32> FindGFPChunks(const FAssetRegistryState& DevAR, const TSet<FName>* ReferencedPackageNames)
	{
		return FindGFPChunksImpl([&DevAR](const FARCompiledFilter& Filter, TFunctionRef<bool(const FAssetData&)> Callback)
		{
			DevAR.EnumerateAssets(Filter, {}, Callback, 
				UE::AssetRegistry::EEnumerateAssetsFlags::AllowUnmountedPaths | 
				UE::AssetRegistry::EEnumerateAssetsFlags::AllowUnfilteredArAssets);
		}, ReferencedPackageNames);
	}

	static TMap<FString, int32> FindGFPChunks()
	{
		const IAssetRegistry& AR = IAssetRegistry::GetChecked();
		return FindGFPChunksImpl([&AR](const FARCompiledFilter& Filter, TFunctionRef<bool(const FAssetData&)> Callback)
		{
			AR.EnumerateAssets(Filter, Callback, UE::AssetRegistry::EEnumerateAssetsFlags::AllowUnmountedPaths);
		}, nullptr);
	}

	TArray<FDLCInfo> FindGFPToDLC(const ITargetPlatform* TargetPlatform)
	{
		FConfigFile* InstallBundleConfig = nullptr;
		if (TargetPlatform)
		{
			FConfigFile MaybeLoadedConfig;
			const FString IniPlatformName = TargetPlatform->IniPlatformName();
			InstallBundleConfig = GConfig->FindOrLoadPlatformConfig(MaybeLoadedConfig, *GInstallBundleIni, *IniPlatformName);
		}
		else
		{
			InstallBundleConfig = GConfig->FindConfigFile(GInstallBundleIni);
		}

		TArray<FDLCInfo> FoundDLCInfo;
		const FString DLCInfoSectionPrefix(TEXT("DLCInfo "));
		for (const TPair<FString, FConfigSection>& Pair : *InstallBundleConfig)
		{
			const FString& Section = Pair.Key;
			if (!Section.StartsWith(DLCInfoSectionPrefix))
				continue;

			FString InstallBundleName;
			if (!InstallBundleConfig->GetString(*Section, TEXT("InstallBundleName"), InstallBundleName))
				continue;

			TArray<FString> Plugins;
			if (!InstallBundleConfig->GetArray(*Section, TEXT("Plugins"), Plugins))
				continue;

			FString DLCAndBundle = Section.RightChop(DLCInfoSectionPrefix.Len());
			FStringView DLCAndBundleView = FStringView(DLCAndBundle);
			FStringView DLCName;
			FStringView DLCBundleName;
			if (!UE::String::SplitFirstChar(DLCAndBundleView, TEXT('#'), DLCName, DLCBundleName))
			{
				DLCName = DLCAndBundleView;
			}
			FDLCInfo& NewDLCInfo = FoundDLCInfo.Emplace_GetRef();
			NewDLCInfo.DLCName = DLCName;
			NewDLCInfo.InstallBundleName = MoveTemp(InstallBundleName);
			NewDLCInfo.Plugins = MoveTemp(Plugins);
		}

		return FoundDLCInfo;
	}

	static bool IsChunkAlwaysResident(TConstArrayView<int32> AlwaysResidentChunks, int32 Chunk)
	{
		return Chunk < 0 || AlwaysResidentChunks.Contains(Chunk);
	}

	// Filter GFPs cooked of out of band
	static bool IsGFPUpluginInBaseBuild(FStringView GFPName)
	{
		// Consider a GFP part of the base build if its plugin was added outside of the
		// GFP statemachine. If there are cases where this doesn't hold, then its probably
		// better to generate an explicit manifest.

		UGameFeaturesSubsystem& GFPSys = UGameFeaturesSubsystem::Get();

		bool bGFPAddedUplugin = false;

		FString GFPURL;
		if (GFPSys.GetPluginURLByName(GFPName, GFPURL))
		{
			GFPSys.GetGameFeatureControlsUPlugin(GFPURL, bGFPAddedUplugin);
		}

		return !bGFPAddedUplugin;
	}

	bool FDepthFirstGameFeatureSorter::Visit(const FName Plugin, TFunctionRef<void(FName, const FString&)> AddOutput)
	{
		const FGameFeaturePluginInfo* MaybePluginInfo = GfpInfoMap.Find(Plugin);
		if (!MaybePluginInfo)
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "DepthFirstGameFeatureSorter: could not find {PluginName}", Plugin);
			return false;
		}
		const FGameFeaturePluginInfo& PluginInfo = *MaybePluginInfo;

		// Add a scope here to make sure VisitState isn't used later. It can become invalid if VisitedPlugins is resized
		{
			EVisitState& VisitState = VisitedPlugins.FindOrAdd(Plugin, EVisitState::None);
			if (VisitState == EVisitState::Visiting)
			{
				UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "DepthFirstGameFeatureSorter: Cycle detected in plugin dependencies with {PluginName}", Plugin);
				return false;
			}

			if (VisitState == EVisitState::Visited)
			{
				return true;
			}

			VisitState = EVisitState::Visiting;
		}

		for (const FName DepPlugin : PluginInfo.Dependencies)
		{
			if (!Visit(DepPlugin, AddOutput))
			{
				return false;
			}
		}

		VisitedPlugins.FindChecked(Plugin) = EVisitState::Visited;
		if (bIncludeVirtualNodes || !PluginInfo.GfpUri.IsEmpty()) // An empty URI means this is virtual node that only exists for Verse path resolution
		{
			AddOutput(Plugin, PluginInfo.GfpUri);
		}
		return true;
	}

	bool FDepthFirstGameFeatureSorter::Sort(TFunctionRef<FName()> GetNextRootPlugin, TFunctionRef<void(FName, const FString&)> AddOutput)
	{
		for (FName RootPlugin = GetNextRootPlugin(); !RootPlugin.IsNone(); RootPlugin = GetNextRootPlugin())
		{
			if (!Visit(RootPlugin, AddOutput))
			{
				return false;
			}
		}
		return true;
	}

	bool FDepthFirstGameFeatureSorter::Sort(TConstArrayView<FName> RootPlugins, TFunctionRef<void(FName, const FString&)> AddOutput)
	{
		return Sort(
			[RootPlugins, i = int32(0)]() mutable -> FName
			{
				if (!RootPlugins.IsValidIndex(i))
				{
					return {};
				}
				return RootPlugins[i++];
			},
			AddOutput);
	}

	bool FDepthFirstGameFeatureSorter::Sort(TConstArrayView<FName> RootPlugins, TArray<FName>& OutPlugins)
	{
		return Sort(
			[RootPlugins, i = int32(0)]() mutable -> FName
			{
				if (!RootPlugins.IsValidIndex(i))
				{
					return {};
				}
				return RootPlugins[i++];
			}, 
			[&OutPlugins](FName OutPlugin, const FString& URI)
			{
				OutPlugins.Add(OutPlugin);
			});
	}

	// =========================================================================================
	//  GameFeatureVersePaths.bin format
	// -----------------------------------------------------------------------------------------
	//  JSON is the single format. The .bin is simply the exact UTF-8 bytes of the .json,
	//  standard-gzip compressed
	// =========================================================================================
	FString GetVerseLookupBinaryPath(FStringView PlatformName)
	{
		if (PlatformName.IsEmpty())
		{
			return FPaths::Combine(FPaths::ProjectDir(), TEXT("GameFeatureVersePaths.bin"));
		}
		return FPaths::Combine(
			FPaths::ProjectSavedDir(), TEXT("Cooked"), PlatformName,
			FApp::GetProjectName(), TEXT("GameFeatureVersePaths.bin"));
	}

	// Parses the canonical JSON document into the lookup — the reverse of the JSON writer in
	// UGameFeatureVersePathMapperCommandlet::Main. GfpVersePathMap is stored gfpName -> versePath, but the
	// lookup keys on versePath (VersePathToGfpMap), so the map is inverted here. Verse-path keys are added
	// verbatim to the case-sensitive map, preserving casing (e.g. mixed-case V_ virtual nodes).
	static bool TryParseLookupFromJson(const FString& JsonText, FGameFeatureVersePathLookup& Lookup)
	{
		TSharedPtr<FJsonObject> Root;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "JSON lookup: failed to parse JSON document");
			return false;
		}

		Lookup.VersePathToGfpMap.Empty();
		Lookup.GfpInfoMap.Empty();

		const TSharedPtr<FJsonObject>* VersePathMap = nullptr;
		if (Root->TryGetObjectField(TEXT("GfpVersePathMap"), VersePathMap) && VersePathMap)
		{
			for (const auto& Pair : (*VersePathMap)->Values)
			{
				FString VersePath;
				if (Pair.Value.IsValid() && Pair.Value->TryGetString(VersePath))
				{
					Lookup.VersePathToGfpMap.Add(MoveTemp(VersePath), FName(*Pair.Key));
				}
			}
		}

		const TSharedPtr<FJsonObject>* InfoMap = nullptr;
		if (Root->TryGetObjectField(TEXT("GfpInfoMap"), InfoMap) && InfoMap)
		{
			for (const auto& Pair : (*InfoMap)->Values)
			{
				const TSharedPtr<FJsonObject>* InfoObj = nullptr;
				if (!Pair.Value.IsValid() || !Pair.Value->TryGetObject(InfoObj) || !InfoObj)
				{
					continue;
				}

				FGameFeaturePluginInfo Info;
				(*InfoObj)->TryGetStringField(TEXT("GfpUri"), Info.GfpUri);

				const TArray<TSharedPtr<FJsonValue>>* Deps = nullptr;
				if ((*InfoObj)->TryGetArrayField(TEXT("Dependencies"), Deps) && Deps)
				{
					Info.Dependencies.Reserve(Deps->Num());
					for (const TSharedPtr<FJsonValue>& Dep : *Deps)
					{
						FString DepStr;
						if (Dep.IsValid() && Dep->TryGetString(DepStr))
						{
							Info.Dependencies.Emplace(*DepStr);
						}
					}
				}

				const TArray<TSharedPtr<FJsonValue>>* ImplicitDeps = nullptr;
				if ((*InfoObj)->TryGetArrayField(TEXT("ImplicitDependencies"), ImplicitDeps) && ImplicitDeps)
				{
					Info.ImplicitDependencies.Reserve(ImplicitDeps->Num());
					for (const TSharedPtr<FJsonValue>& Impl : *ImplicitDeps)
					{
						FString ImplStr;
						if (Impl.IsValid() && Impl->TryGetString(ImplStr))
						{
							Info.ImplicitDependencies.Emplace(*ImplStr);
						}
					}
				}

				Lookup.GfpInfoMap.Add(FName(*Pair.Key), MoveTemp(Info));
			}
		}

		return true;
	}

	// Builds the canonical JSON document object from the lookup, mirroring the writer in Main (same schema
	// and FDepthFirstGameFeatureSorter reverse-topological ordering). Used by the SaveLookupBinary save
	// path to produce the exact JSON text that is then gzip-compressed into the .bin.
	static TSharedRef<FJsonObject> BuildLookupJsonObject(const FGameFeatureVersePathLookup& Lookup)
	{
		TSharedRef<FJsonObject> OutJsonObject = MakeShared<FJsonObject>();

		{
			// Reversing the VersePathToGfpMap makes it more natural for the registration API.
			TMap<FName, TSharedRef<FJsonValueString>> TempGfpVersePathMap;
			TempGfpVersePathMap.Reserve(Lookup.VersePathToGfpMap.Num());
			for (const TPair<FString, FName>& Pair : Lookup.VersePathToGfpMap)
			{
				TempGfpVersePathMap.Emplace(Pair.Value, MakeShared<FJsonValueString>(Pair.Key));
			}

			TSharedRef<FJsonObject> GfpVersePathMap = MakeShared<FJsonObject>();
			FDepthFirstGameFeatureSorter Sorter(Lookup.GfpInfoMap, true /*bIncludeVirtualNodes*/);
			Sorter.Sort(
				[It = TempGfpVersePathMap.CreateConstIterator()]() mutable -> FName
				{
					if (!It)
					{
						return {};
					}
					FName Plugin = It.Key();
					++It;
					return Plugin;
				},
				[&TempGfpVersePathMap, GfpVersePathMap](FName OutPlugin, const FString& OutGfpUri)
				{
					GfpVersePathMap->SetField(OutPlugin.ToString(), TempGfpVersePathMap.FindChecked(OutPlugin));
				});

			OutJsonObject->SetField(TEXT("GfpVersePathMap"), MakeShared<FJsonValueObject>(GfpVersePathMap));
		}

		{
			TSharedRef<FJsonObject> GfpInfoMap = MakeShared<FJsonObject>();
			for (const TPair<FName, FGameFeaturePluginInfo>& Pair : Lookup.GfpInfoMap)
			{
				TSharedRef<FJsonObject> GfpInfo = MakeShared<FJsonObject>();
				GfpInfo->SetField(TEXT("GfpUri"), MakeShared<FJsonValueString>(Pair.Value.GfpUri));

				TArray<TSharedPtr<FJsonValue>> Dependencies;
				Dependencies.Reserve(Pair.Value.Dependencies.Num());
				Algo::Transform(Pair.Value.Dependencies, Dependencies, [](FName Name) { return MakeShared<FJsonValueString>(Name.ToString()); });
				GfpInfo->SetField(TEXT("Dependencies"), MakeShared<FJsonValueArray>(MoveTemp(Dependencies)));

				TArray<TSharedPtr<FJsonValue>> ImplicitDependencies;
				ImplicitDependencies.Reserve(Pair.Value.ImplicitDependencies.Num());
				Algo::Transform(Pair.Value.ImplicitDependencies, ImplicitDependencies, [](FName Name) { return MakeShared<FJsonValueString>(Name.ToString()); });
				GfpInfo->SetField(TEXT("ImplicitDependencies"), MakeShared<FJsonValueArray>(MoveTemp(ImplicitDependencies)));

				GfpInfoMap->SetField(Pair.Key.ToString(), MakeShared<FJsonValueObject>(GfpInfo));
			}
			OutJsonObject->SetField(TEXT("GfpInfoMap"), MakeShared<FJsonValueObject>(GfpInfoMap));
		}

		return OutJsonObject;
	}

	bool LoadLookupFromFile(const FString& FilePath, FGameFeatureVersePathLookup& OutLookup)
	{
		if (FPaths::GetExtension(FilePath).Equals(TEXT("json"), ESearchCase::IgnoreCase))
		{
			FString JsonText;
			if (!FFileHelper::LoadFileToString(JsonText, *FilePath))
			{
				UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Lookup load: failed to read JSON file '{Path}'", FilePath);
				return false;
			}
			if (!TryParseLookupFromJson(JsonText, OutLookup))
			{
				UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Lookup load: failed to parse JSON file '{Path}'", FilePath);
				return false;
			}
			return true;
		}

		// Treated as the gzip-compressed .bin.
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *FilePath))
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Lookup load: failed to read binary file '{Path}'", FilePath);
			return false;
		}

		// gzip (RFC 1952) must begin with 0x1F 0x8B. This is a format check on a .bin (not json-vs-bin
		// auto-detection): a .bin that is not gzip is corrupt/wrong, so we fail rather than guess.
		if (Bytes.Num() < 4 || Bytes[0] != 0x1F || Bytes[1] != 0x8B)
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Lookup load: '{Path}' is not gzip-compressed (expected gzip-compressed .bin)", FilePath);
			return false;
		}

		// Size the output from the gzip ISIZE trailer (last 4 bytes, little-endian = uncompressed size mod
		// 2^32; our JSON is well under 4GB).
		const int64 NumBytes = Bytes.Num();
		const uint32 UncompressedSize =
			  static_cast<uint32>(Bytes[NumBytes - 4])
			| (static_cast<uint32>(Bytes[NumBytes - 3]) << 8)
			| (static_cast<uint32>(Bytes[NumBytes - 2]) << 16)
			| (static_cast<uint32>(Bytes[NumBytes - 1]) << 24);

		TArray<uint8> JsonUtf8;
		JsonUtf8.SetNumUninitialized(static_cast<int64>(UncompressedSize));
		if (!FCompression::UncompressMemory(NAME_Gzip, JsonUtf8.GetData(), static_cast<int64>(UncompressedSize), Bytes.GetData(), NumBytes))
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Lookup load: gzip decompression failed for '{Path}' (expected {Size} bytes)", ("Path", FilePath), ("Size", UncompressedSize));
			return false;
		}

		const FString JsonText(FUTF8ToTCHAR(FUtf8StringView(reinterpret_cast<const UTF8CHAR*>(JsonUtf8.GetData()), static_cast<int32>(UncompressedSize))));
		if (!TryParseLookupFromJson(JsonText, OutLookup))
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Lookup load: failed to parse decompressed JSON from '{Path}'", FilePath);
			return false;
		}
		return true;
	}

	bool SaveLookupBinary(FArchive& Ar, const FGameFeatureVersePathLookup& Lookup)
	{
		// Save path: serialize the canonical JSON to UTF-8, then write it standard-gzip compressed
		// (byte-for-byte what the C# writer emits, and what `gunzip` yields back as the JSON).
		TSharedRef<FJsonObject> JsonObject = BuildLookupJsonObject(Lookup);
		TArray<uint8> JsonUtf8;
		{
			FMemoryWriter JsonBytesWriter(JsonUtf8);
			TSharedRef<TJsonWriter<UTF8CHAR>> JsonWriter = TJsonWriterFactory<UTF8CHAR>::Create(&JsonBytesWriter);
			if (!FJsonSerializer::Serialize(JsonObject, JsonWriter))
			{
				UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Binary lookup: failed to serialize JSON for compression");
				return false;
			}
		}

		int32 CompressedBound = FCompression::CompressMemoryBound(NAME_Gzip, JsonUtf8.Num());
		TArray<uint8> Compressed;
		Compressed.SetNumUninitialized(CompressedBound);
		int64 CompressedSize = CompressedBound;
		if (!FCompression::CompressMemory(NAME_Gzip, Compressed.GetData(), CompressedSize, JsonUtf8.GetData(), JsonUtf8.Num()))
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Binary lookup: gzip compression failed");
			return false;
		}
		Compressed.SetNum(static_cast<int32>(CompressedSize));
		Ar.Serialize(Compressed.GetData(), CompressedSize);
		return !Ar.IsError();
	}

	TOptional<FGameFeatureVersePathLookup> BuildLookup(
		const ITargetPlatform* TargetPlatform /*= nullptr*/,
		const FAssetRegistryState* DevAR /*= nullptr*/,
		EBuildLookupOptions Options /*= EBuildLookupOptions::None*/,
		const TSet<FName>* ReferencedPackageNames /*= nullptr*/)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE_STR("GameFeatureVersePathMapper::BuildLookup");

		// At runtime in a cooked build (no cook target platform), prefer the pre-built binary produced by the commandlet.
		// The binary provides a stable mapping that does not depend on the AR being loaded or mounted,
		// which is not guaranteed in cooked builds after map load and AR unmounting.
		
		const bool bHasCookedData = FIoDispatcherInternal::HasPackageData();
#if !WITH_EDITOR
		// cooked editor assumed all plugins will be file type.
		if (TargetPlatform == nullptr && bHasCookedData)
		{
			FGameFeatureVersePathLookup BinaryLookup;
			const FString BinaryPath = GetVerseLookupBinaryPath();
			// BinaryPath ends in .bin, so this takes the gzip branch. A load failure here is not fatal:
			// the runtime falls back to an AR scan below (that resilience is separate from format dispatch).
			if (LoadLookupFromFile(BinaryPath, BinaryLookup))
			{
				UE_LOGFMT(LogGameFeatureVersePathMapper, Log, "BuildLookup: loaded from binary '{Path}'", BinaryPath);
			}
			else
			{
				UE_LOGFMT(LogGameFeatureVersePathMapper, Log, "BuildLookup: failed to load binary '{Path}', falling back to AR scan", BinaryPath);
			}
			if (BinaryLookup.GfpInfoMap.Num() > 0)
			{
				return BinaryLookup;
			}
		}
#endif // !WITH_EDITOR

		const TMap<FString, int32> GFPChunks = DevAR ? FindGFPChunks(*DevAR, ReferencedPackageNames) : FindGFPChunks();
		const TArray<FDLCInfo> DLCInfos = FindGFPToDLC(TargetPlatform);
		IPluginManager& PluginMan = IPluginManager::Get();

		FInstallBundleResolver InstallBundleResolver(TargetPlatform ? *TargetPlatform->IniPlatformName() : nullptr);

		const FString AppDomain = GameFeatureVersePathMapper::GetVerseAppDomain();
		const FString GameFeatureRootVersePath = UGameFeatureVersePathMapperCommandlet::GetGameFeatureRootVersePath();
		
		const FString& IniPlatformName = TargetPlatform ? TargetPlatform->IniPlatformName() : FPlatformProperties::IniPlatformName();
		const FString ChunkPatternFormat = GetChunkPatternFormat(IniPlatformName);
		const bool bPlatformChunksAreAlwaysResident = PlatformChunksAreAlwaysResident(TargetPlatform);

		TMap<int32, FString> ChunkIdStringOverride;
		UAssetManager::Get().GetPakChunkIdToStringMapping(IniPlatformName, ChunkIdStringOverride);

		FString TargetPlatformName = TargetPlatform ? TargetPlatform->IniPlatformName() : FPlatformMisc::GetUBTPlatform();
		if (TargetPlatformName.Equals(TEXT("Windows"), ESearchCase::IgnoreCase))
		{
			// legacy change of windows -> win64 as that's how SupportedTargetPlatforms expects windows.
			TargetPlatformName = TEXT("Win64");
		}
		struct FGFPBundleInfo
		{
			TVariant<int32, FString> ChunkOrBundle;
			FGameFeaturePluginInfo GfpInfo;
			bool bSkipped = false;
		};
		TMap<FString, FGFPBundleInfo> GFPToChunkOrBundle;
		GFPToChunkOrBundle.Reserve(GFPChunks.Num());
		for (const TPair<FString, int32>& Pair : GFPChunks)
		{
			FGFPBundleInfo& NewChunkOrBundle = GFPToChunkOrBundle.Add(Pair.Key);
			NewChunkOrBundle.ChunkOrBundle.Set<int32>(Pair.Value);
		}

		if (EnumHasAnyFlags(Options, EBuildLookupOptions::WithAllDiscoveredPlugins))
		{
			// The asset registry drops a GFP's GameFeatureData when its content is unmounted, for example when the GFP is deactivated
			// down to Installed, so take the GFPs from the plugin manager as well; a GFP found only there goes to chunk 0.
			const UGameFeaturesSubsystemSettings* GameFeaturesSettings = GetDefault<UGameFeaturesSubsystemSettings>();
			for (const TSharedRef<IPlugin>& Plugin : PluginMan.GetDiscoveredPlugins())
			{
				if (!GFPToChunkOrBundle.Contains(Plugin->GetName()) && GameFeaturesSettings->IsValidGameFeaturePlugin(Plugin->GetDescriptorFileName()))
				{
					GFPToChunkOrBundle.Add(Plugin->GetName()).ChunkOrBundle.Set<int32>(0);
				}
			}
		}
		
		for (const FDLCInfo& DLC : DLCInfos)
		{
			for (const FString& Plugin : DLC.Plugins)
			{
				FGFPBundleInfo& NewChunkOrBundle = GFPToChunkOrBundle.FindOrAdd(Plugin);
				if (NewChunkOrBundle.ChunkOrBundle.IsType<int32>())
				{
					if (NewChunkOrBundle.ChunkOrBundle.Get<int32>() == 0)
					{
						NewChunkOrBundle.ChunkOrBundle.Set<FString>(DLC.InstallBundleName);
					}
				}
				else
				{
					// hasn't been set yet.
					NewChunkOrBundle.ChunkOrBundle.Set<FString>(DLC.InstallBundleName);
				}
			}
		}

		auto PluginIsDynamicCooked = [](const TSharedRef<IPlugin>& Plugin) -> bool
			{
				bool bDynamicModule = false;
				if (TSharedPtr<const FGameFeaturePluginDetails> PluginDetails = UGameFeaturesSubsystem::Get().GetBuiltInGameFeaturePluginDetails(Plugin))
				{
					const TSharedPtr<FJsonValue>& CookBehavior = PluginDetails->AdditionalMetadata.FindRef(PLUGIN_TEXT("CookBehavior"));
					if (CookBehavior.IsValid() && CookBehavior->Type == EJson::Object)
					{
						FString CookType;
						CookBehavior->AsObject()->TryGetStringField(TEXT("Type"), CookType);
						bDynamicModule = CookType.Compare(TEXT("ContentWorker"), ESearchCase::IgnoreCase) == 0;
					}
				}
				return bDynamicModule;
			};

		UGameFeaturesSubsystem& GameFeaturesSubsystem = UGameFeaturesSubsystem::Get();
		const UGameFeaturesProjectPolicies& Policy = GameFeaturesSubsystem.GetPolicy();
		// Force single threaded in editor builds as there is some non-threadsafe code in the policy
		const EParallelForFlags ParallelForFlags = WITH_EDITOR ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None;
		ParallelFor(GFPToChunkOrBundle.Num(), [&GFPToChunkOrBundle, &PluginIsDynamicCooked, &PluginMan, &Policy, &ChunkIdStringOverride, &InstallBundleResolver, Options, TargetPlatformName, ChunkPatternFormat, bPlatformChunksAreAlwaysResident, bHasCookedData](int32 Index)
			{
				TPair<FString, FGFPBundleInfo>& PluginGFPInfoPair = GFPToChunkOrBundle.Get(FSetElementId::FromInteger(Index));
				const FString& PluginName = PluginGFPInfoPair.Key;
				FGFPBundleInfo& ChunkOrBundle = PluginGFPInfoPair.Value;

				TSharedPtr<IPlugin> Plugin = PluginMan.FindPlugin(PluginName);
				if (!Plugin)
				{
					UE_LOGFMT(LogGameFeatureVersePathMapper, Warning, "Could not find uplugin {PluginName}", PluginName);
					return;
				}

				FStringView PluginNameView(PluginName);
				if (EnumHasAnyFlags(Options, EBuildLookupOptions::OnlyBaseBuildPlugins))
				{
					if (!IsGFPUpluginInBaseBuild(PluginNameView))
					{
						ChunkOrBundle.bSkipped = true;
						return;
					}
				}

				// Skip plugins that won't be enabled on the platform.
				if (!Plugin->GetDescriptor().SupportsTargetPlatform(TargetPlatformName))
				{
					ChunkOrBundle.bSkipped = true;
					return;
				}
			
				if (!EnumHasAnyFlags(Options, EBuildLookupOptions::WithDynamicCookPlugins) && PluginIsDynamicCooked(Plugin.ToSharedRef()))
				{
					ChunkOrBundle.bSkipped = true;
					return;
				}
				
				FString InstallBundleName;
				if (ChunkOrBundle.ChunkOrBundle.IsType<FString>() && !ChunkOrBundle.ChunkOrBundle.Get<FString>().IsEmpty())
				{
					// Allow a specific bundle to be defined for a plugin.
					InstallBundleName = UGameFeaturesSubsystem::Get().GetInstallBundleName(PluginNameView);
					if (InstallBundleName.IsEmpty())
					{
						InstallBundleName = ChunkOrBundle.ChunkOrBundle.Get<FString>();
					}
				}
				else
				{
					const bool bIsChunkAlwaysResident = bPlatformChunksAreAlwaysResident;
					FString ChunkPattern;
					if (bIsChunkAlwaysResident)
					{
						// pass. ChunkPattern is empty.
					}
					else if (ChunkIdStringOverride.Contains(ChunkOrBundle.ChunkOrBundle.Get<int32>()))
					{
						FString NamedChunkStr = Plugin->GetName();

						TSharedPtr<FJsonObject> ObjectPtr;
						FString FileContents;
						const FString& PluginDescriptorFilename = Plugin->GetDescriptorFileName();
						if (FFileHelper::LoadFileToString(FileContents, *PluginDescriptorFilename))
						{
							TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(FileContents);
							if (FJsonSerializer::Deserialize(Reader, ObjectPtr) && ObjectPtr.IsValid())
							{
								FString CookToNamePakChunk;
								if (ObjectPtr->TryGetStringField(TEXT("CookToNamePakChunk"), CookToNamePakChunk))
								{
									NamedChunkStr = CookToNamePakChunk;
								}
							}
						}

						// Named chunks "chunk<Name>.pak" form; the staged pak filename
						// is pakchunk<Name>-<platform>... and GetPakchunkIndexFromPakFile resolves it by
						// reverse name->id lookup.
						ChunkPattern = GetChunkPattern(ChunkPatternFormat, NamedChunkStr);
					}
					else
					{
						ChunkPattern = GetChunkPattern(ChunkPatternFormat, ChunkOrBundle.ChunkOrBundle.Get<int32>());
					}
					InstallBundleName = bIsChunkAlwaysResident ? FString() : InstallBundleResolver.Resolve(PluginNameView, ChunkPattern);
				}

				const FString DescriptorFileName = FPaths::CreateStandardFilename(Plugin->GetDescriptorFileName());
				ChunkOrBundle.GfpInfo.GfpUri = (InstallBundleName.IsEmpty()) ?
					UGameFeaturesSubsystem::GetPluginURL_FileProtocol(DescriptorFileName) :
					UGameFeaturesSubsystem::GetPluginURL_InstallBundleProtocol(DescriptorFileName, InstallBundleName);

				ChunkOrBundle.GfpInfo.Dependencies.Reserve(Plugin->GetDescriptor().Plugins.Num());
				const FString PluginURLFromFile = UGameFeaturesSubsystem::GetPluginURL_FileProtocol(DescriptorFileName);
				for (const FPluginReferenceDescriptor& Dependency : Plugin->GetDescriptor().Plugins)
				{
					// Currently GameFeatureSubsystem only checks bEnabled to determine if it should wait on a dependency, so match that logic here
					if (!Dependency.bEnabled)
					{
						continue;
					}

					if (!GFPToChunkOrBundle.Contains(Dependency.Name))
					{
						// Dependency is not a GFP
						continue;
					}
#if WITH_EDITOR
					if (!bHasCookedData)
					{
						// if we are in uncooked then resolve dependencies as they might be stripped as part of the cook and packaging
						TValueOrError<FString, FString> DependencyURLInfo = Policy.ResolvePluginDependency(PluginURLFromFile, Dependency.Name);
						if (DependencyURLInfo.HasError() || DependencyURLInfo.GetValue().IsEmpty())
						{
							continue;
						}
					}
#endif // WITH_EDITOR
					if (!Dependency.IsSupportedTargetPlatform(TargetPlatformName))
					{
						continue;
					}
					TSharedPtr<IPlugin> DepPlugin = PluginMan.FindPlugin(Dependency.Name);
					if (!DepPlugin)
					{
						UE_LOGFMT(LogGameFeatureVersePathMapper, Warning, "Could not find uplugin dependency {PluginName}", Dependency.Name);
						continue;
					}
					if (!DepPlugin->GetDescriptor().SupportsTargetPlatform(TargetPlatformName))
					{
						continue;
					}

					if (!EnumHasAnyFlags(Options, EBuildLookupOptions::WithDynamicCookPlugins) && PluginIsDynamicCooked(DepPlugin.ToSharedRef()))
					{
						if (!PluginIsDynamicCooked(Plugin.ToSharedRef()))
						{
							UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Static plugin '{PluginName}' depends on dynamic plugin '{DependentPluginName}'. Remove the dependency or mark {PluginName} as CookBehavior.ContentWorker",
								("PluginName", Plugin->GetName()), ("DependentPluginName", Dependency.Name));
						}
						else
						{
							continue;
						}
					}

					ChunkOrBundle.GfpInfo.Dependencies.Emplace(FStringView(Dependency.Name));
				}
			}, ParallelForFlags);

		FGameFeatureVersePathLookup Output;
		Output.VersePathToGfpMap.Reserve(GFPToChunkOrBundle.Num());
		Output.GfpInfoMap.Reserve(GFPToChunkOrBundle.Num());
		const TMap<FString, TArray<FString>> ImplicitDependenciesConfig = GetImplicitDependenciesConfig();
		for (TPair<FString, FGFPBundleInfo>& Pair : GFPToChunkOrBundle)
		{
			const FString& PluginName = Pair.Key;

			TSharedPtr<IPlugin> Plugin = PluginMan.FindPlugin(PluginName);
			if (!Plugin)
			{
				continue;
			}
			if (Pair.Value.bSkipped)
			{
				continue;
			}

			const FName PluginFName(PluginName);
			FStringView PluginNameView(PluginName);
			Output.VersePathToGfpMap.Add(FPaths::Combine(GameFeatureRootVersePath, PluginNameView), PluginFName);

			const TArray<FString>* ImplicitDependencies = ImplicitDependenciesConfig.Find(PluginName);
			if (ImplicitDependencies && !ImplicitDependencies->IsEmpty())
			{
				Pair.Value.GfpInfo.ImplicitDependencies.Append(*ImplicitDependencies);
			}

			// Add a virtual GFP to support plugin specified Verse paths
			const FString& VersePath = Plugin->GetVersePath();
			if (!VersePath.IsEmpty() &&
				VersePath != AppDomain) // Filter out references to the root path, we don't wan't to allow resolving all content (and we don't register sub-paths)
			{
				// Add a virtual GFP with this Verse path that depends on this GFP
				FName& VirtualGFPName = Output.VersePathToGfpMap.FindOrAdd(VersePath);
				if (VirtualGFPName.IsNone())
				{
					VirtualGFPName = FName(FStringView(TEXTVIEW("V_") + VersePath));
				}

				FGameFeaturePluginInfo& GfpInfo = Output.GfpInfoMap.FindOrAdd(VirtualGFPName);
				GfpInfo.Dependencies.Add(PluginFName);
			}

			Output.GfpInfoMap.Add(PluginFName, MoveTemp(Pair.Value.GfpInfo));
		}

		check(Output.VersePathToGfpMap.Num() == Output.GfpInfoMap.Num());

		return Output;
	}
}

int32 UGameFeatureVersePathMapperCommandlet::Main(const FString& CmdLineParams)
{
	const TOptional<GameFeatureVersePathMapper::FArgs> MaybeArgs = GameFeatureVersePathMapper::FArgs::Parse(*CmdLineParams);
	if (!MaybeArgs)
	{
		// Parse function should print errors
		return 1;
	}
	const GameFeatureVersePathMapper::FArgs& Args = MaybeArgs.GetValue();

	FString DevArPath = GameFeatureVersePathMapper::GetDevARPath(Args);

	// If no DevAR path was provided, run against the global asset registry (BuildLookup supports DevAR=nullptr).
	// Filtering has nothing to filter in that mode, so we force it off regardless of the opt-in flag.
	FAssetRegistryState DevAR;
	const FAssetRegistryState* DevARPtr = nullptr;
	if (!DevArPath.IsEmpty())
	{
		if (!FPaths::FileExists(DevArPath))
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Could not find development asset registry at '{Path}'", DevArPath);
			return 1;
		}
		if (!FAssetRegistryState::LoadFromDisk(*DevArPath, FAssetRegistryLoadOptions(), DevAR))
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Failed to load development asset registry from {Path}", DevArPath);
			return 1;
		}
		DevARPtr = &DevAR;
	}
	else
	{
		UE_LOGFMT(LogGameFeatureVersePathMapper, Display, "No -DevAR= provided; using the global asset registry.");
	}

	// Filtering is opt-in: callers enable it by passing -ReferencedSet=path.
	// Absent the flag, the commandlet runs unfiltered.
	TSet<FName> ReferencedPackages;
	const TSet<FName>* ReferencedPackageNamesPtr = nullptr;
	if (!Args.ReferencedSetPath.IsEmpty() && DevARPtr)
	{
		if (!GameFeatureVersePathMapper::TryLoadReferencedSetFromFile(Args.ReferencedSetPath, ReferencedPackages))
		{
			return 1;
		}
		ReferencedPackageNamesPtr = &ReferencedPackages;
		UE_LOGFMT(LogGameFeatureVersePathMapper, Display, "Filtering DevAR GFP enumeration using ReferencedSet '{Path}' ({Count} packages)", ("Path", Args.ReferencedSetPath), ("Count", ReferencedPackages.Num()));
	}

	GameFeatureVersePathMapper::EBuildLookupOptions BuildOptions = GameFeatureVersePathMapper::EBuildLookupOptions::None;
	if (Args.bWithDynamicCookPlugins)
	{
		BuildOptions |= GameFeatureVersePathMapper::EBuildLookupOptions::WithDynamicCookPlugins;
	}
	TOptional<GameFeatureVersePathMapper::FGameFeatureVersePathLookup> MaybeLookup = GameFeatureVersePathMapper::BuildLookup(Args.TargetPlatform, DevARPtr, BuildOptions, ReferencedPackageNamesPtr);
	if (!MaybeLookup)
	{
		// BuildLookup will emit errors
		return 1;
	}
	GameFeatureVersePathMapper::FGameFeatureVersePathLookup& Lookup = *MaybeLookup;

	// Write the binary before building the JSON: the JSON builder MoveTemps GfpUri out of each entry.
	if (Args.TargetPlatform && Args.bSerializeVerseLookupBinary)
	{
		const FString BinaryOutputPath = GameFeatureVersePathMapper::GetVerseLookupBinaryPath(Args.TargetPlatform->PlatformName());
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(BinaryOutputPath));

		TArray<uint8> Data;
		FMemoryWriter MemoryWriter(Data, true);
		if (!GameFeatureVersePathMapper::SaveLookupBinary(MemoryWriter, Lookup))
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Failed to serialize binary lookup to {Path}", BinaryOutputPath);
			return 1;
		}
		if (!FFileHelper::SaveArrayToFile(Data, *BinaryOutputPath))
		{
			UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Failed to write binary lookup to {Path}", BinaryOutputPath);
			return 1;
		}
		UE_LOGFMT(LogGameFeatureVersePathMapper, Display, "Wrote binary lookup to {Path}", BinaryOutputPath);
	}

	TSharedRef<FJsonObject> OutJsonObject = MakeShared<FJsonObject>();
	{
		{
			// Reversing the VersePathToGfpMap makes it more natural for the registration API
			TMap<FName, TSharedRef<FJsonValueString>> TempGfpVersePathMap;
			TempGfpVersePathMap.Reserve(Lookup.VersePathToGfpMap.Num());
			for (const TPair<FString, FName>& Pair : Lookup.VersePathToGfpMap)
			{
				TempGfpVersePathMap.Emplace(Pair.Value, MakeShared<FJsonValueString>(Pair.Key));
			}

			TSharedRef<FJsonObject> GfpVersePathMap = MakeShared<FJsonObject>();

			// Sort the reversed map in dependency order
			GameFeatureVersePathMapper::FDepthFirstGameFeatureSorter Sorter(Lookup.GfpInfoMap, true /*bIncludeVirtualNodes*/);
			Sorter.Sort(
				[It = TempGfpVersePathMap.CreateConstIterator()]() mutable -> FName
				{
					if (!It)
					{
						return {};
					}
					FName Plugin = It.Key();
					++It;
					return Plugin;
				},
				[&TempGfpVersePathMap, GfpVersePathMap](FName OutPlugin, const FString& OutGfpUri)
				{
					GfpVersePathMap->SetField(OutPlugin.ToString(), TempGfpVersePathMap.FindChecked(OutPlugin));
				});

			OutJsonObject->SetField(TEXT("GfpVersePathMap"), MakeShared<FJsonValueObject>(GfpVersePathMap));
		}

		{
			TSharedRef<FJsonObject> GfpInfoMap = MakeShared<FJsonObject>();
			for (TPair<FName, FGameFeaturePluginInfo>& Pair : Lookup.GfpInfoMap)
			{
				TSharedRef<FJsonObject> GfpInfo = MakeShared<FJsonObject>();
				GfpInfo->SetField(TEXT("GfpUri"), MakeShared<FJsonValueString>(MoveTemp(Pair.Value.GfpUri)));

				TArray<TSharedPtr<FJsonValue>> Dependencies;
				Dependencies.Reserve(Pair.Value.Dependencies.Num());
				Algo::Transform(Pair.Value.Dependencies, Dependencies, [](FName Name) { return MakeShared<FJsonValueString>(Name.ToString()); });
				GfpInfo->SetField(TEXT("Dependencies"), MakeShared<FJsonValueArray>(MoveTemp(Dependencies)));

				TArray<TSharedPtr<FJsonValue>> ImplicitDependencies;
				ImplicitDependencies.Reserve(Pair.Value.ImplicitDependencies.Num());
				Algo::Transform(Pair.Value.ImplicitDependencies, ImplicitDependencies, [](FName Name) { return MakeShared<FJsonValueString>(Name.ToString()); });
				GfpInfo->SetField(TEXT("ImplicitDependencies"), MakeShared<FJsonValueArray>(MoveTemp(ImplicitDependencies)));

				GfpInfoMap->SetField(Pair.Key.ToString(), MakeShared<FJsonValueObject>(GfpInfo));
			}

			OutJsonObject->SetField(TEXT("GfpInfoMap"), MakeShared<FJsonValueObject>(GfpInfoMap));
		}
	}

	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Args.OutputPath));

	TUniquePtr<FArchive> FileWriter(IFileManager::Get().CreateFileWriter(*Args.OutputPath));
	TSharedRef<TJsonWriter<UTF8CHAR>> JsonWriter = TJsonWriterFactory<UTF8CHAR>::Create(FileWriter.Get());
	if (!FJsonSerializer::Serialize(OutJsonObject, JsonWriter))
	{
		UE_LOGFMT(LogGameFeatureVersePathMapper, Error, "Failed to save output file at {Path}", Args.OutputPath);
		return 1;
	}

	return 0;
}

/*static*/ FString UGameFeatureVersePathMapperCommandlet::GetGameFeatureRootVersePath()
{
	return FPaths::Combine(GameFeatureVersePathMapper::GetVerseAppDomain(), TEXTVIEW("GameFeatures"));
}
