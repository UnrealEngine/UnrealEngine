// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "USDPregenInterchangeModule.h"

#include "USDPregenContext.h"
#include "USDPregenSettings.h"
#include "UsdPregenWrappers/JsonStoragePlugin.h"
#include "UsdPregenWrappers/Manifest.h"
#include "UsdPregenWrappers/ManifestTypes.h"
#include "UsdPregenWrappers/SceneDiscovery.h"
#include "UsdPregenWrappers/StoragePlugin.h"
#include "UsdPregenWrappers/StoragePluginRegistry.h"
#include "UsdPregenWrappers/Target.h"

#include "UnrealUSDWrapper.h"
#include "Usd/InterchangeUsdDefinitions.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

#include "InterchangeAssetImportData.h"
#include "InterchangeManager.h"
#include "InterchangeSceneImportAsset.h"
#include "InterchangeSourceData.h"
#include "InterchangeUsdTranslator.h"
#include "Nodes/InterchangeUserDefinedAttribute.h"

#include "Animation/Skeleton.h"
#include "AssetCompilingManager.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture.h"
#include "FileHelpers.h"
#include "HAL/IConsoleManager.h"
#include "LevelSequence.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY_STATIC(LogUSDPregenInterchange, Log, All);

static FString GPregenDiscoveryPluginName;
static FAutoConsoleVariableRef CVarPregenDiscoveryPluginName(
	TEXT("USD.Pregen.DiscoveryPluginName"),
	GPregenDiscoveryPluginName,
	TEXT("Name of the pregen discovery plugin to use. Empty uses the built-in default.")
);

static FString GPregenStoragePluginName = TEXT("uobject_storage");
static FAutoConsoleVariableRef CVarPregenStoragePluginName(
	TEXT("USD.Pregen.StoragePluginName"),
	GPregenStoragePluginName,
	TEXT("Name of the pregen storage plugin to use for manifests.")
);

static bool GPregenAutoGenerateVersions = false;
static FAutoConsoleVariableRef CVarPregenAutoGenerateVersions(
	TEXT("USD.Pregen.AutoGenerateVersions"),
	GPregenAutoGenerateVersions,
	TEXT("If true, automatically generates version hashes from the layer stack when no version is authored.")
);

namespace UE::USDPregenInterchange::Private
{
	// Returns the AssetImportData for the given Object, falling back to its PreviewSkeletalMesh's
	// AssetImportData when the Object is a Skeleton or PhysicsAsset (which the SkeletalMesh
	// factory creates as side effects without ever stamping AssetImportData on them). The
	// SkeletalMesh's factory node walks up to the same pregen target via the ancestor walk in
	// OnAssetDoneNative, so its prim path is a valid substitute for routing the Skeleton /
	// PhysicsAsset products into the correct manifest.
	UInterchangeAssetImportData* GetImportDataFromObject(UObject* Object)
	{
		if (!Object)
		{
			return nullptr;
		}

		if (UInterchangeAssetImportData* ImportData = UInterchangeAssetImportData::GetFromObject(Object))
		{
			return ImportData;
		}

		// These assets don't have AssetImportData, so we need to climb through the PreviewMesh
		//
		// TODO: Maybe just add AssetImportData to these? We'll end up using the prim paths from other assets
		// by doing this...
		USkeletalMesh* PreviewMesh = nullptr;
		if (const USkeleton* Skeleton = Cast<USkeleton>(Object))
		{
			PreviewMesh = Skeleton->GetPreviewMesh();
		}
		else if (const UPhysicsAsset* PhysicsAsset = Cast<UPhysicsAsset>(Object))
		{
			PreviewMesh = PhysicsAsset->GetPreviewMesh();
		}

		if (PreviewMesh)
		{
			return UInterchangeAssetImportData::GetFromObject(PreviewMesh);
		}

		return nullptr;
	}

	// RAII guard pairing StoragePlugin::Initialize with Shutdown.
	//
	// Held via TSharedRef so the async OnSceneImportDoneNative lambda capture is
	// the natural owner: Shutdown runs once, after the lambda is destroyed and
	// all manifest ops have completed. Early-return failure paths in ImportFile
	// also drop the ref and trigger Shutdown - unless Initialize itself failed,
	// in which case the bInitialized flag suppresses it.
	struct FScopedStorageInit
	{
		UE::UsdPregen::FStoragePlugin Storage;
		bool bInitialized = false;

		explicit FScopedStorageInit(UE::UsdPregen::FStoragePlugin InStorage)
			: Storage(MoveTemp(InStorage))
		{
		}

		bool Initialize()
		{
			bInitialized = Storage.Initialize();
			return bInitialized;
		}

		~FScopedStorageInit()
		{
			if (bInitialized)
			{
				Storage.Shutdown();
			}
		}

		FScopedStorageInit(const FScopedStorageInit&) = delete;
		FScopedStorageInit& operator=(const FScopedStorageInit&) = delete;
	};

	// Extracts the USD prim path from an imported asset by reading the prim path
	// attribute from its factory node (Interchange automatically moves user attributes
	// from translated nodes to factory nodes).
	FString GetPrimPathFromAsset(UObject* Asset)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(GetPrimPathFromAsset)

		UInterchangeAssetImportData* ImportData = GetImportDataFromObject(Asset);
		if (!ImportData)
		{
			return FString();
		}

		const UInterchangeBaseNode* FactoryNode = ImportData->GetStoredFactoryNode(ImportData->NodeUniqueID);
		if (!FactoryNode)
		{
			return FString();
		}

		// DuplicateAllUserDefinedAttribute prefixes keys with the source node's display label when
		// copying to factory nodes (e.g. "MeshNodeName._USDPrimPath_"). For some asset types
		// like collapsed meshes we may have multiple prim paths from different translated nodes.
		// We always want the shortest (rootmost) path
		TArray<FInterchangeUserDefinedAttributeInfo> AttributeInfos = UInterchangeUserDefinedAttributesAPI::GetUserDefinedAttributeInfos(FactoryNode);
		FString ShortestPrimPath;
		for (const FInterchangeUserDefinedAttributeInfo& Info : AttributeInfos)
		{
			if (!Info.Name.Contains(UE::Interchange::USD::PrimPathAttributeKeyString))
			{
				continue;
			}

			FString CandidatePath;
			TOptional<FString> PayloadKey;
			if (UInterchangeUserDefinedAttributesAPI::GetUserDefinedAttribute(FactoryNode, Info.Name, CandidatePath, PayloadKey))
			{
				if (!CandidatePath.IsEmpty()
					&& (ShortestPrimPath.IsEmpty() || CandidatePath.Len() < ShortestPrimPath.Len()))
				{
					ShortestPrimPath = CandidatePath;
				}
			}
		}
		return ShortestPrimPath;
	}

	// Returns the SceneImport_XXXX.uasset used in a previous scene import for the given SourceFilePath.
	// This mirrors InterchangeManager's SceneImport_XXXX asset auto-detection in UInterchangeManager::ImportInternal.
	// DestinationName can't be used for the subfolder since Interchange sanitizes it and cannot contain a path.
	UObject* FindExistingSceneImportAsset(const FString& SourceFilePath, const FString& ContentPath)
	{
		FString BaseName = FPaths::GetBaseFilename(SourceFilePath);
		FString SceneAssetName = FString::Printf(TEXT("SceneImport_%s"), *BaseName);
		FString FullPackagePath = FPaths::Combine(ContentPath, FUSDPregenInterchangeModule::GetSceneFolderSubPath(SourceFilePath), SceneAssetName);
		UPackage* ExistingPkg = FindPackage(nullptr, *FullPackagePath);
		if (!ExistingPkg)
		{
			ExistingPkg = LoadPackage(nullptr, *FullPackagePath, LOAD_NoWarn | LOAD_Quiet);
		}
		if (ExistingPkg)
		{
			return StaticFindObject(nullptr, ExistingPkg, *SceneAssetName);
		}
		return nullptr;
	}

	// Convert pregen's TArray<FString> of USD purpose tokens (e.g.
	// ["render", "proxy"]) into the EUsdPurpose bitmask shape that
	// UInterchangeUsdTranslatorSettings::GeometryPurpose uses
	int32 ConvertPregenPurposesToTranslatorBitmask(const TArray<FString>& Purposes)
	{
		int32 Mask = 0;
		for (const FString& Purpose : Purposes)
		{
			if (Purpose.Equals(TEXT("default"), ESearchCase::IgnoreCase))
			{
				// EUsdPurpose::Default is implicit; nothing to set.
			}
			else if (Purpose.Equals(TEXT("proxy"), ESearchCase::IgnoreCase))
			{
				Mask |= static_cast<int32>(EUsdPurpose::Proxy);
			}
			else if (Purpose.Equals(TEXT("render"), ESearchCase::IgnoreCase))
			{
				Mask |= static_cast<int32>(EUsdPurpose::Render);
			}
			else if (Purpose.Equals(TEXT("guide"), ESearchCase::IgnoreCase))
			{
				Mask |= static_cast<int32>(EUsdPurpose::Guide);
			}
			else
			{
				UE_LOGF(LogUSDPregenInterchange, Warning,
					"Pregen: unrecognized USD purpose token '%ls' - ignoring when configuring translator",
					*Purpose);
			}
		}
		return Mask;
	}

	// Convert pregen's TArray<FString> of USD kind tokens (e.g.
	// ["component", "subcomponent"]) into the EUsdDefaultKind bitmask
	// shape that UInterchangeUsdTranslatorSettings::KindsToCollapse uses
	int32 ConvertPregenKindsToTranslatorBitmask(const TArray<FString>& Kinds)
	{
		int32 Mask = 0;
		for (const FString& Kind : Kinds)
		{
			if (Kind.Equals(TEXT("model"), ESearchCase::IgnoreCase))
			{
				Mask |= static_cast<int32>(EUsdDefaultKind::Model);
			}
			else if (Kind.Equals(TEXT("component"), ESearchCase::IgnoreCase))
			{
				Mask |= static_cast<int32>(EUsdDefaultKind::Component);
			}
			else if (Kind.Equals(TEXT("group"), ESearchCase::IgnoreCase))
			{
				Mask |= static_cast<int32>(EUsdDefaultKind::Group);
			}
			else if (Kind.Equals(TEXT("assembly"), ESearchCase::IgnoreCase))
			{
				Mask |= static_cast<int32>(EUsdDefaultKind::Assembly);
			}
			else if (Kind.Equals(TEXT("subcomponent"), ESearchCase::IgnoreCase))
			{
				Mask |= static_cast<int32>(EUsdDefaultKind::Subcomponent);
			}
			else
			{
				UE_LOGF(LogUSDPregenInterchange, Warning,
					"Pregen: unrecognized USD prim kind token '%ls' - ignoring when configuring translator",
					*Kind);
			}
		}
		return Mask;
	}

	// Convert a UInterchangeUsdTranslatorSettings::GeometryPurpose
	// bitmask into the pregen TArray<FString> token form. Always emits
	// "default" since the translator considers default-purpose prims
	// implicit while the pregen SceneTracker requires the token to be
	// explicit when the purposes array is non-empty
	TArray<FString> ConvertTranslatorPurposesToPregen(int32 Mask)
	{
		TArray<FString> Out;
		Out.Add(TEXT("default"));
		if (Mask & static_cast<int32>(EUsdPurpose::Proxy))
		{
			Out.Add(TEXT("proxy"));
		}
		if (Mask & static_cast<int32>(EUsdPurpose::Render))
		{
			Out.Add(TEXT("render"));
		}
		if (Mask & static_cast<int32>(EUsdPurpose::Guide))
		{
			Out.Add(TEXT("guide"));
		}
		return Out;
	}

	// Convert a UInterchangeUsdTranslatorSettings::KindsToCollapse
	// bitmask into the pregen TArray<FString> token form. Returns an
	// empty array when the bitmask is zero.
	TArray<FString> ConvertTranslatorKindsToPregen(int32 Mask)
	{
		TArray<FString> Out;
		if (Mask & static_cast<int32>(EUsdDefaultKind::Model))
		{
			Out.Add(TEXT("model"));
		}
		if (Mask & static_cast<int32>(EUsdDefaultKind::Component))
		{
			Out.Add(TEXT("component"));
		}
		if (Mask & static_cast<int32>(EUsdDefaultKind::Group))
		{
			Out.Add(TEXT("group"));
		}
		if (Mask & static_cast<int32>(EUsdDefaultKind::Assembly))
		{
			Out.Add(TEXT("assembly"));
		}
		if (Mask & static_cast<int32>(EUsdDefaultKind::Subcomponent))
		{
			Out.Add(TEXT("subcomponent"));
		}
		return Out;
	}

	FPregenDiscoveryOptions MakeDiscoveryOptions(const FPregenImportOptions& ImportOptions)
	{
		FPregenDiscoveryOptions Options = ImportOptions.DiscoveryOptions;
		Options.DiscoveryMode = EPregenDiscoveryMode::ComposedPermutationOnly;
		Options.AssetIdentifierFallback = EPregenIdentifierFallbackMode::FirstDirectReferenceOrPayload;

		if (Options.DiscoveryPluginName.IsEmpty())
		{
			Options.DiscoveryPluginName = GPregenDiscoveryPluginName;
		}

		if (GPregenAutoGenerateVersions && Options.AssetVersionFallback == EPregenVersionFallbackMode::None)
		{
			Options.AssetVersionFallback = EPregenVersionFallbackMode::ResolvedLayerStackFilesAndTimestamps;
		}

		// TODO: Somehow preload with the current Interchange preset asset content path once that is implemented
		// Options.ImportSettingsIdentifier = ???;

		return Options;
	}

	FPregenStorageOptions MakeStorageOptions(const FPregenImportOptions& ImportOptions)
	{
		FPregenStorageOptions Options = ImportOptions.StorageOptions;

		if (Options.StoragePluginName.IsEmpty())
		{
			Options.StoragePluginName = GPregenStoragePluginName;
		}

		if (Options.PackageSubPathTemplate.IsEmpty())
		{
			Options.PackageSubPathTemplate = GetDefault<UUSDPregenSettings>()->PackageSubPathTemplate;
		}

		return Options;
	}

	// Apply the import's permutation overlay (if any) to Stage by sublayering the
	// overlay onto the stage's session layer. Session-layer opinions compose
	// stronger than anything in the root layer's stack.
	bool ApplyPermutationOverlay(UE::FUsdStage& Stage, const FString& PermutationLayerPath)
	{
		if (PermutationLayerPath.IsEmpty())
		{
			return true;
		}

		UE::FSdfLayer SessionLayer = Stage.GetSessionLayer();
		if (!SessionLayer)
		{
			UE_LOGF(LogUSDPregenInterchange, Error, "Stage has no session layer; cannot apply permutation overlay '%ls'", *PermutationLayerPath);
			return false;
		}

		SessionLayer.InsertSubLayerPath(PermutationLayerPath);
		return true;
	}
}	 // namespace UE::USDPregenInterchange::Private

// static
void FUSDPregenInterchangeModule::ApplyDiscoveryOptionsToTranslatorSettings(const FPregenDiscoveryOptions& DiscoveryOptions, UInterchangeUsdTranslatorSettings* Settings)
{
	using namespace UE::USDPregenInterchange::Private;

	if (!Settings)
	{
		return;
	}

	if (!DiscoveryOptions.InitialPath.IsEmpty())
	{
		Settings->PrimsToImport = { DiscoveryOptions.InitialPath };
	}
	if (!DiscoveryOptions.Purposes.IsEmpty())
	{
		Settings->GeometryPurpose = ConvertPregenPurposesToTranslatorBitmask(DiscoveryOptions.Purposes);
	}
	if (!DiscoveryOptions.KindsToCollapse.IsEmpty())
	{
		Settings->KindsToCollapse = ConvertPregenKindsToTranslatorBitmask(DiscoveryOptions.KindsToCollapse);
	}
	Settings->bUseSchemaForCollapsing = DiscoveryOptions.bUseSchemaForCollapsing;
	Settings->bUsePrimKindsForCollapsing = DiscoveryOptions.bUsePrimKindsForCollapsing;

	// Persist to GEditorPerProjectIni. The translator's GetSettings()
	// duplicates from the CDO and then calls LoadSettings(), which would
	// otherwise overlay our mutation with whatever the user previously
	// stashed in the INI via the import dialog. SaveSettings() ensures the
	// LoadSettings round-trip reads back exactly what we just wrote.
	Settings->SaveSettings();
}

// static
FPregenDiscoveryOptions FUSDPregenInterchangeModule::ReadDiscoveryOptionsFromTranslatorSettings(const UInterchangeUsdTranslatorSettings* Settings)
{
	using namespace UE::USDPregenInterchange::Private;

	FPregenDiscoveryOptions Out;

	if (!Settings)
	{
		return Out;
	}

	Out.Purposes = ConvertTranslatorPurposesToPregen(Settings->GeometryPurpose);
	Out.KindsToCollapse = ConvertTranslatorKindsToPregen(Settings->KindsToCollapse);
	Out.bUseSchemaForCollapsing = Settings->bUseSchemaForCollapsing;
	Out.bUsePrimKindsForCollapsing = Settings->bUsePrimKindsForCollapsing;
	return Out;
}

void FUSDPregenInterchangeModule::StartupModule()
{
}

void FUSDPregenInterchangeModule::ShutdownModule()
{
}

void FUSDPregenInterchangeModule::ImportFile(
	const FPregenImportOptions& ImportOptions,
	FOnImportDone OnImportDone)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FUSDPregenInterchangeModule::ImportFile)

	using namespace UE::USDPregenInterchange::Private;

	auto NotifyFailedImport = [&ImportOptions, &OnImportDone]()
		{
			if (OnImportDone)
			{
				const bool bSuccess = false;
				const static TArray<FString> SavedPackageFilePaths;
				OnImportDone(ImportOptions, bSuccess, SavedPackageFilePaths);
			}
		};

	const FString& FilePath = ImportOptions.SourceFilePath;
	if (FilePath.IsEmpty())
	{
		UE_LOGF(LogUSDPregenInterchange, Error, "Pregen import has no source file path");

		NotifyFailedImport();

		return;
	}

	if (!ImportOptions.Title.IsEmpty())
	{
		UE_LOGF(LogUSDPregenInterchange, Log, "Pregen import: %ls (%ls)", *ImportOptions.Title, *FilePath);
	}

	const TArray<UE::FUsdStage> StagesBeforeOpen = UnrealUSDWrapper::GetAllStagesFromCache();

	const bool bUseStageCache = false;
	const bool bForceReloadLayersFromDisk = true;
	const EUsdInitialLoadSet InitialLoadSet = EUsdInitialLoadSet::LoadAll;
	UE::FUsdStage EntryStage = UnrealUSDWrapper::OpenStage(*FilePath, InitialLoadSet, bUseStageCache, bForceReloadLayersFromDisk);
	if (!EntryStage)
	{
		UE_LOGF(LogUSDPregenInterchange, Error, "Failed to open USD stage: %ls", *FilePath);

		NotifyFailedImport();

		return;
	}

	// If the stage was already in the cache before our OpenStage, we're reusing
	// someone else's stage which may have unrelated session-layer mods. We can't fix
	// this without breaking that other consumer, so just warn and continue.
	if (StagesBeforeOpen.Contains(EntryStage))
	{
		UE_LOGF(
			LogUSDPregenInterchange,
			Warning,
			"Pregen import: stage for '%ls' was already opened in the USD utils stage cache, and may be affected as the layers were reloaded from disk.",
			*FilePath
		);
	}

	if (!ApplyPermutationOverlay(EntryStage, ImportOptions.PermutationLayerPath))
	{
		NotifyFailedImport();

		return;
	}

	FPregenStorageOptions StorageOptions = MakeStorageOptions(ImportOptions);
	UE::UsdPregen::FStoragePlugin Storage = UE::UsdPregen::FStoragePluginRegistry::GetInstance().Create(StorageOptions);
	if (!Storage.IsValid())
	{
		UE_LOGF(LogUSDPregenInterchange, Error, "Failed to create storage plugin: %ls", *StorageOptions.StoragePluginName);

		NotifyFailedImport();

		return;
	}

	TSharedRef<FScopedStorageInit> ScopedStorage = MakeShared<FScopedStorageInit>(MoveTemp(Storage));
	if (!ScopedStorage->Initialize())
	{
		UE_LOGF(LogUSDPregenInterchange, Error, "Failed to initialize storage plugin: %ls", *StorageOptions.StoragePluginName);

		NotifyFailedImport();

		return;
	}

	// Import via Interchange
	UUSDPregenContext* PregenContext = NewObject<UUSDPregenContext>();
	PregenContext->SetUsdStage(EntryStage);
	PregenContext->InputDiscoveryOptions = MakeDiscoveryOptions(ImportOptions);
	PregenContext->Storage = ScopedStorage->Storage;
	PregenContext->AllowedTargetUid = ImportOptions.TargetUid;

	UInterchangeSourceData* SourceData = NewObject<UInterchangeSourceData>();
	SourceData->SetFilename(FilePath);
	SourceData->SetContextObjectByTag(UE::Interchange::USD::USDContextTag, PregenContext);

	UInterchangeManager& InterchangeManager = UInterchangeManager::GetInterchangeManager();
	if (!InterchangeManager.CanTranslateSourceData(SourceData))
	{
		UE_LOGF(LogUSDPregenInterchange, Error, "Interchange cannot translate source data: %ls", *FilePath);

		NotifyFailedImport();

		return;
	}

	// Save and override CVars
	static IConsoleVariable* InstancingCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("USD.InstancingAwareTranslation"));
	bool bPreviousInstancingValue = true;
	if (InstancingCVar)
	{
		bPreviousInstancingValue = InstancingCVar->GetBool();
		InstancingCVar->Set(false);
	}

	// Push the discovery-relevant fields onto the translator settings so they drive
	// translation. Only for automated imports: interactive imports show the translator
	// settings dialog, which lets the user configure these on top of their existing
	// translator settings. Writing them here would clobber those (e.g. reset the
	// collapsing toggles). The pregen context reads whatever settings are active at
	// discovery time either way (UUSDPregenContext::EnsureDiscoveryComplete).
	if (ImportOptions.bAutomated)
	{
		FUSDPregenInterchangeModule::ApplyDiscoveryOptionsToTranslatorSettings(
			PregenContext->InputDiscoveryOptions,
			GetMutableDefault<UInterchangeUsdTranslatorSettings>()
		);
	}

	// Map from target UID string -> accumulated manifest with all products for that target
	TSharedRef<TMap<FString, UE::UsdPregen::FManifest>> AccumulatedManifests = MakeShared<TMap<FString, UE::UsdPregen::FManifest>>();

	// Final on-disk package files. Note this is only populated when ImportOptions.bAutoSavePackages is true.
	TSharedRef<TArray<FString>> SavedPackageFilePaths = MakeShared<TArray<FString>>();
	TSharedRef<bool> bSuccess = MakeShared<bool>(true);

	const FString AllowedTargetUid = ImportOptions.TargetUid;
	TWeakObjectPtr<UUSDPregenContext> WeakPregenContext{PregenContext};

	// TODO: Provide the ImportSettingsIdentifier as a preset whenever that is implemented
	// (and assuming we confirm the ImportSettingsIdentifier is a content path to a preset asset)
	FImportAssetParameters ImportAssetParameters;
	ImportAssetParameters.bIsAutomated = ImportOptions.bAutomated;
	ImportAssetParameters.AssetCollisionHandling = EInterchangeAssetCollisionHandling::Ask;
	ImportAssetParameters.OverridePipelines = GetDefault<UUSDPregenSettings>()->Pipelines;

	// TODO: This would also be done from the pipeline's PostFactoryPipeline if needed
	ImportAssetParameters.OnAssetDoneNative.BindLambda(
		[WeakPregenContext, AccumulatedManifests, bSuccess, AllowedTargetUid](UObject* Asset)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FUSDPregenInterchangeModule::OnAssetDoneNative)

			// TODO: if bSuccess is false here it means we failed to save one or more packages when
			// bSavePackages was set to true (i.e. headless/worker mode)
			//
			// We probably want to:
			// 1. Clean up all the packages as best we can.
			// 2. Skip the manifest save.

			// Skip some assets for which we expect to not have a prim path anyway
			if (!Asset || Asset->IsA<UInterchangeSceneImportAsset>() || Asset->IsA<ULevelSequence>())
			{
				return;
			}

			UUSDPregenContext* PregenCtx = WeakPregenContext.Get();
			if (!PregenCtx || !PregenCtx->GetSceneDiscovery())
			{
				return;
			}

			FString PrimPath = GetPrimPathFromAsset(Asset);
			if (PrimPath.IsEmpty())
			{
				UE_LOGF(
					LogUSDPregenInterchange,
					Warning,
					"Pregen: Could not determine prim path for imported asset '%ls'",
					*Asset->GetPathName()
				);
				return;
			}

			// Walk up the prim path hierarchy to find the owning pregen target
			const TArray<UE::UsdPregen::FTargetUid>* TargetUids = nullptr;
			for (UE::FSdfPath SearchPrimPath{*PrimPath}; !SearchPrimPath.IsEmpty(); SearchPrimPath = SearchPrimPath.GetParentPath())
			{
				TargetUids = PregenCtx->GetSceneDiscoveryResults().Find(SearchPrimPath);
				if (TargetUids && !TargetUids->IsEmpty())
				{
					break;
				}
				TargetUids = nullptr;
			}

			if (!TargetUids)
			{
				// This asset's prim is not under any pregen target
				return;
			}

			const UE::UsdPregen::FTargetUid& TargetUid = (*TargetUids)[0];
			const FString TargetUidStr = TargetUid.GetString();

			// Skip targets that don't match the active allow-list (worker imports).
			// The pipeline already disables the corresponding factory nodes, but assets may
			// arrive here from prior pipelines or from translated subtrees that didn't match.
			if (!AllowedTargetUid.IsEmpty() && TargetUidStr != AllowedTargetUid)
			{
				return;
			}

			// Get the node UID from the asset's import data
			FString NodeUniqueId;
			if (UInterchangeAssetImportData* ImportData = UInterchangeAssetImportData::GetFromObject(Asset))
			{
				NodeUniqueId = ImportData->NodeUniqueID;
			}

			// Get the USD prim type from the entry stage
			FString UsdPrimType;
			if (UE::FUsdStage EntryStage = PregenCtx->GetUsdStage())
			{
				UE::FUsdPrim Prim = EntryStage.GetPrimAtPath(UE::FSdfPath(*PrimPath));
				if (Prim)
				{
					UsdPrimType = Prim.GetTypeName().ToString();
				}
			}

			// Find or create the in-memory manifest for this target. The
			// manifest's target uid is sourced from its attached TargetData,
			// so we must attach one before doing anything else.
			UE::UsdPregen::FManifest& Manifest = AccumulatedManifests->FindOrAdd(TargetUidStr);
			if (!Manifest.GetTargetData())
			{
				UE::UsdPregen::FTargetData TargetData
					= PregenCtx->GetSceneDiscovery()->GetTargetData(TargetUid);
				if (!TargetData)
				{
					AccumulatedManifests->Remove(TargetUidStr);
					UE_LOGF(
						LogUSDPregenInterchange,
						Warning,
						"Pregen: No target data available from traversal for target '%ls' - skipping product '%ls'",
						*TargetUidStr,
						*Asset->GetPathName()
					);
					return;
				}

				Manifest.SetTargetData(TargetData);

				// Stamp the effective discovery options (the ones discovery
				// actually ran with, after overlaying the live translator
				// settings) onto the manifest for tracking. This includes the
				// readable, unhashed importSettingsIdentifier; its hashed form
				// already lives as part of the TargetUid.
				Manifest.SetDiscoveryOptions(PregenCtx->GetEffectiveDiscoveryOptions());
			}

			UE::UsdPregen::FProduct NewProduct;
			NewProduct.UPackagePath = Asset->GetPathName();
			NewProduct.UClass = Asset->GetClass()->GetPathName();
			NewProduct.UNodeId = NodeUniqueId;
			NewProduct.UsdPrimPath = PrimPath;
			NewProduct.UsdPrimType = UsdPrimType;
			Manifest.AddProduct(NewProduct);

			UE_LOGF(
				LogUSDPregenInterchange,
				Verbose,
				"Pregen: Accumulated product '%ls' for target '%ls' (prim: %ls)",
				*Asset->GetPathName(),
				*TargetUidStr,
				*PrimPath
			);
		}
	);

	// Save packages, if requested.
	const bool bAutoSavePackages = ImportOptions.bAutoSavePackages;
	const bool bAutomated = ImportOptions.bAutomated;
	ImportAssetParameters.OnAssetsImportDoneNative.BindLambda([bAutoSavePackages, bAutomated, SavedPackageFilePaths, bSuccess, FilePath]
	(const TArray<UObject*>& ImportedAssets)
		{
			if (!bAutoSavePackages || !bAutomated)
			{
				return;
			}

			TRACE_CPUPROFILER_EVENT_SCOPE(FUSDPregenInterchangeModule::OnAssetsImportDoneNative)

			// Scope saving to the configured import content directory so we never touch random
			// unsaved assets that happen to be dirty in the worker's project. If the setting is
			// empty we cannot safely scope, so skip saving entirely rather than saving everything.
			FString ImportContentPath = GetDefault<UUSDPregenSettings>()->ImportContentPath.Path;
			if (ImportContentPath.IsEmpty())
			{
				*bSuccess = false;
				UE_LOGF(LogUSDPregenInterchange, Warning, "Pregen ImportContentPath is empty; skipping auto-save of packages for %ls", *FilePath);
				return;
			}
			if (!ImportContentPath.EndsWith(TEXT("/")))
			{
				ImportContentPath += TEXT("/");
			}

			// Collect dirty packages under the import content path.
			//
			// Ideally we'd use the provided list of ImportedAssets, but we run into trouble with the
			// VT/nonVT textures that are produced on-demand by InterchangeMaterialFactory's
			// GetVirtualTextureStreamingMatchedTexture() function. Those UObjects are additional to the
			// main UObject the factory produces, and don't get properly registered on the AsyncHelper
			// like the main object does from FTaskImportObject_GameThread. This means those VT/nonVT
			// textures will be missing from the ImportedAssets list, and we'd otherwise miss saving them.
			//
			// In the future we can hopefully register these ancillary objects properly so that they
			// naturally show up on the ImportedAssets list.
			TArray<UPackage*> DirtyPackages;
			FEditorFileUtils::GetDirtyPackages(
				DirtyPackages,
				[&ImportContentPath](UPackage* Package) -> bool
				{
					// Return true to IGNORE the package (not inside the pregen content folder path)
					return !Package || !Package->GetName().StartsWith(ImportContentPath);
				}
			);

			TArray<UObject*> DirtyAssets;
			DirtyAssets.Reserve(DirtyPackages.Num());
			for (UPackage* Package : DirtyPackages)
			{
				if (UObject* Asset = Package->FindAssetInPackage(RF_Public | RF_Standalone))
				{
					DirtyAssets.Add(Asset);
				}
			}

			FAssetCompilingManager::Get().FinishCompilationForObjects(DirtyAssets);

			for (UObject* Asset : DirtyAssets)
			{
				if (UTexture* Texture = Cast<UTexture>(Asset))
				{
					Texture->UpdateResource();
				}
				ThumbnailTools::GenerateThumbnailForObjectToSaveToDisk(Asset);
			}

			const bool bOnlyDirty = true;
			if (!UEditorLoadingAndSavingUtils::SavePackages(DirtyPackages, bOnlyDirty))
			{
				*bSuccess = false;
				UE_LOGF(LogUSDPregenInterchange, Error, "Failed to save one or more packages while processing file %ls", *FilePath);
				return;
			}

			TArray<FString> PackageFilePaths;
			PackageFilePaths.Reserve(DirtyPackages.Num());
			for (UPackage* Package : DirtyPackages)
			{
				PackageFilePaths.Add(FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension()));
			}

			*SavedPackageFilePaths = PackageFilePaths;
		});

	// Completion callback: store all accumulated manifests, optionally persist them,
	// restore CVars + translator settings, and fire OnImportDone.
	//
	// TODO: This is the only reason why we can't have most of this code inside the USDPregenPipeline: We need a single
	// callback executed exactly once after the import is complete, that we can use to save our manifests.
	//
	// TODO: This can possibly be combined with OnAssetsImportDoneNative above?
	ImportAssetParameters.OnSceneImportDoneNative.BindLambda(
		[
			bPreviousInstancingValue,
			AccumulatedManifests,
			ScopedStorage,
			SavedPackageFilePaths,
			bSuccess,
			bAutoSavePackages,
			ImportOptions,
			OnImportDone = MoveTemp(OnImportDone)
		](const TArray<UObject*>&)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FUSDPregenInterchangeModule::OnSceneImportDoneNative)

			// Store all accumulated manifests, then (optionally) persist them.
			TArray<UE::UsdPregen::FTargetUid> StoredTargets;
			for (TPair<FString, UE::UsdPregen::FManifest>& Pair : *AccumulatedManifests)
			{
				const FString& TargetUidStr = Pair.Key;
				UE::UsdPregen::FManifest& Manifest = Pair.Value;

				if (!Manifest.IsValid())
				{
					UE_LOGF(
						LogUSDPregenInterchange,
						Warning,
						"Pregen: Skipping invalid manifest for target '%ls'",
						*TargetUidStr
					);
					continue;
				}

				UE::UsdPregen::FTargetUid TargetUid = Manifest.GetTargetUid();

				UE::UsdPregen::FManifestPayload Payload = ScopedStorage->Storage.SerializeManifest(Manifest);
				UE::UsdPregen::FManifestSaveResult StoreResult = ScopedStorage->Storage.StoreManifestPayload(TargetUid, Payload);

				if (StoreResult.Status == UE::UsdPregen::EManifestSaveStatus::Saved)
				{
					UE_LOGF(
						LogUSDPregenInterchange,
						Verbose,
						"Pregen: Stored manifest for target '%ls' with %d product(s)",
						*TargetUidStr,
						Manifest.GetProducts().Num()
					);
					StoredTargets.Add(TargetUid);
				}
				else if (StoreResult.Status == UE::UsdPregen::EManifestSaveStatus::NotSaved)
				{
					UE_LOGF(
						LogUSDPregenInterchange,
						Verbose,
						"Pregen: Manifest for target '%ls' already exists, skipping: %ls",
						*TargetUidStr,
						*StoreResult.Message
					);
				}
				else
				{
					UE_LOGF(
						LogUSDPregenInterchange,
						Warning,
						"Pregen: Failed to store manifest for target '%ls': %ls",
						*TargetUidStr,
						*StoreResult.Message
					);
					*bSuccess = false;
				}
			}

			// In auto-save mode, also persist the manifests to their final destination.
			// For filesystem-backed plugins this is a no-op (Store already wrote to disk);
			// for UAsset-backed plugins this is what actually flushes the package out.
			if (bAutoSavePackages)
			{
				for (const UE::UsdPregen::FTargetUid& TargetUid : StoredTargets)
				{
					UE::UsdPregen::FManifestSaveResult PersistResult = ScopedStorage->Storage.PersistManifestPayload(TargetUid);
					if (PersistResult.Status == UE::UsdPregen::EManifestSaveStatus::Error)
					{
						UE_LOGF(
							LogUSDPregenInterchange,
							Warning,
							"Pregen: Failed to persist manifest for target '%ls': %ls",
							*TargetUid.GetString(),
							*PersistResult.Message
						);
						*bSuccess = false;
					}
				}
			}

			if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("USD.InstancingAwareTranslation")))
			{
				CVar->Set(bPreviousInstancingValue);
			}

			UE_LOGF(LogUSDPregenInterchange, Log, "Pregen import completed (success=%s, saved=%d)",
				*bSuccess ? "true" : "false",
				SavedPackageFilePaths->Num()
			);

			if (OnImportDone)
			{
				OnImportDone(ImportOptions, *bSuccess, *SavedPackageFilePaths);
			}
		}
	);

	const FString& ContentPath = GetDefault<UUSDPregenSettings>()->ImportContentPath.Path;

	// Check if this file was previously imported. If so, trigger reimport
	if (UObject* ExistingAsset = FindExistingSceneImportAsset(FilePath, ContentPath))
	{
		ImportAssetParameters.ReimportAsset = ExistingAsset;
	}

	InterchangeManager.ImportSceneAsync(ContentPath, SourceData, ImportAssetParameters);
}

FString FUSDPregenInterchangeModule::GetSceneFolderSubPath(const FString& SourceFilePath)
{
	FString BaseName = FPaths::GetBaseFilename(SourceFilePath);
	uint32 PathHash = GetTypeHash(SourceFilePath);
	FString FilePathHash = FString::Printf(TEXT("%08x"), PathHash);
	return FString::Printf(TEXT("scenes/%s_%s"), *BaseName, *FilePathHash);
}

IMPLEMENT_MODULE(FUSDPregenInterchangeModule, USDPregenInterchange)
