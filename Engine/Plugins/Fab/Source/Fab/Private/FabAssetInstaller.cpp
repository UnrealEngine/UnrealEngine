// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FabAssetInstaller.h"

#include "FabCatalogParser.h"
#include "FabLog.h"
#include "FabWorkflowFactoryRegistry.h"
#include "FabWorkflowTracker.h"

#include "Async/Async.h"

#include "Workflows/FabWorkflow.h"
#include "Workflows/GenericImportWorkflow.h"
#include "Workflows/MetaHumanImportWorkflow.h"
#include "Workflows/PackImportWorkflow.h"
#include "Workflows/PluginInstallWorkflow.h"
#include "Workflows/QuixelImportWorkflow.h"

namespace
{
	/** An http or https url, or a path on the internal build share. See NormalizeDownloadUrl for why. */
	bool IsFetchableLocation(const FString& Location)
	{
		return Location.StartsWith(TEXT("https://"))
			|| Location.StartsWith(TEXT("http://"))
			|| FabCatalogParser::IsInternalShareUrl(Location);
	}

	/**
	 * The CDN roots joined as the pack and plugin workflows take them, without any root the editor
	 * must not fetch from.
	 *
	 * Kept unconverted: BuildPatchServices reads any root that is not http from the file system, so a
	 * root on the internal share works as a UNC path.
	 */
	FString JoinCdnRoots(const FFabAssetMetadata& AssetMetadata)
	{
		TArray<FString> Roots;
		for (const FString& Root : AssetMetadata.DistributionPointBaseUrls)
		{
			if (IsFetchableLocation(Root))
			{
				Roots.Add(Root);
			}
			else
			{
				FAB_LOG_ERROR("Ignoring a CDN root for %ls that the editor does not fetch from.", *AssetMetadata.AssetId);
			}
		}

		return FString::Join(Roots, TEXT(","));
	}
}

FString FabAssetInstaller::NormalizeDownloadUrl(const FString& DownloadUrl)
{
	if (!IsFetchableLocation(DownloadUrl))
	{
		FAB_LOG_ERROR("Refusing a download location that is not http, https or the internal build share.");
		return FString();
	}

	if (FabCatalogParser::IsInternalShareUrl(DownloadUrl))
	{
		return TEXT("file://") + DownloadUrl.RightChop(2);
	}

	return DownloadUrl;
}

void FabAssetInstaller::InstallAsset(FFabWorkflowTracker& Tracker, const FString& DownloadUrl, const FFabAssetMetadata& AssetMetadata)
{
	if (Tracker.IsProcessing(AssetMetadata.AssetId))
	{
		FAB_LOG("The listing with Id %ls is already being processed.", *AssetMetadata.AssetId);
		return;
	}

	FAB_LOG("Add listing to project - %ls", *AssetMetadata.AssetId);
	FAB_LOG("Listing type - %ls", *AssetMetadata.AssetType);

	const FString FinalDownloadUrl = NormalizeDownloadUrl(DownloadUrl);
	if (FinalDownloadUrl.IsEmpty())
	{
		return;
	}

	if (AssetMetadata.AssetType == "unreal-engine")
	{
		const FString BaseUrls = JoinCdnRoots(AssetMetadata);
		FAB_LOG("Base Url %ls", *BaseUrls);

		const TSharedPtr<FPackImportWorkflow> PackImportWorkflow = MakeShared<FPackImportWorkflow>(
			AssetMetadata.AssetId, AssetMetadata.AssetName, FinalDownloadUrl, BaseUrls);
		Tracker.Track(PackImportWorkflow, AssetMetadata.AssetId);

		// Weak, because the tracker owns the workflow. A task still queued when the module shuts down
		// then finds it gone and does nothing - a strong capture would run it after shutdown, and its
		// download would load BuildPatchServices again with nothing left to unload it.
		const TWeakPtr<FPackImportWorkflow> WeakPackImportWorkflow = PackImportWorkflow;
		AsyncTask(ENamedThreads::Type::GameThread, [WeakPackImportWorkflow]()
		{
			if (const TSharedPtr<FPackImportWorkflow> Workflow = WeakPackImportWorkflow.Pin())
			{
				Workflow->Execute();
			}
		});
		return;
	}

	if (AssetMetadata.IsQuixel)
	{
		const TSharedPtr<FQuixelImportWorkflow> QuixelImportWorkflow = MakeShared<FQuixelImportWorkflow>(
			AssetMetadata.AssetId, AssetMetadata.AssetName, FinalDownloadUrl);
		Tracker.Track(QuixelImportWorkflow, AssetMetadata.AssetId);
		QuixelImportWorkflow->Execute();
		return;
	}

	if (AssetMetadata.AssetType == "gltf" || AssetMetadata.AssetType == "glb" || AssetMetadata.AssetType == "fbx")
	{
		const TSharedPtr<FGenericImportWorkflow> InterchangeImportWorkflow = MakeShared<FGenericImportWorkflow>(
			AssetMetadata.AssetId, AssetMetadata.AssetName, FinalDownloadUrl);
		Tracker.Track(InterchangeImportWorkflow, AssetMetadata.AssetId);
		InterchangeImportWorkflow->Execute();
		return;
	}

	if (AssetMetadata.AssetType == "metahuman")
	{
		const TSharedPtr<FMetaHumanImportWorkflow> MetaHumanImportWorkflow = MakeShared<FMetaHumanImportWorkflow>(
			AssetMetadata.AssetId, AssetMetadata.AssetName, FinalDownloadUrl);
		Tracker.Track(MetaHumanImportWorkflow, AssetMetadata.AssetId);
		MetaHumanImportWorkflow->Execute();
		return;
	}

	if (const TSharedPtr<IFabWorkflowFactory> ImportWorkflowFactory = FFabWorkflowFactoryRegistry::GetFactory(AssetMetadata.AssetType))
	{
		// Create is a registered extension point that other plugins implement, and it is allowed to
		// decline. The four branches above build their workflow with MakeShared and so cannot fail;
		// this one can, which is why Tracker.Track rejects a null workflow rather than trusting it.
		const TSharedPtr<IFabWorkflow> ImportWorkflow = ImportWorkflowFactory->Create(AssetMetadata, FinalDownloadUrl);
		if (!ImportWorkflow)
		{
			FAB_LOG_ERROR("The workflow factory for asset type %ls produced no workflow.", *AssetMetadata.AssetType);
			return;
		}

		Tracker.Track(ImportWorkflow, AssetMetadata.AssetId);
		ImportWorkflow->Execute();
		return;
	}

	FAB_LOG_ERROR("Asset type not handled %ls", *AssetMetadata.AssetType);
}

void FabAssetInstaller::InstallPlugin(
	FFabWorkflowTracker& Tracker,
	const FString& DownloadUrl,
	const FFabAssetMetadata& AssetMetadata,
	bool bInstallToEngine)
{
	if (Tracker.IsProcessing(AssetMetadata.AssetId))
	{
		FAB_LOG("The plugin with Id %ls is already being processed.", *AssetMetadata.AssetId);
		return;
	}

	FAB_LOG("Install plugin to %ls - %ls", bInstallToEngine ? TEXT("engine") : TEXT("project"), *AssetMetadata.AssetId);

	const FString FinalDownloadUrl = NormalizeDownloadUrl(DownloadUrl);
	if (FinalDownloadUrl.IsEmpty())
	{
		return;
	}

	const TSharedPtr<FPluginInstallWorkflow> PluginInstallWorkflow = MakeShared<FPluginInstallWorkflow>(
		AssetMetadata.AssetId,
		AssetMetadata.AssetName,
		FinalDownloadUrl,
		JoinCdnRoots(AssetMetadata),
		bInstallToEngine);

	Tracker.Track(PluginInstallWorkflow, AssetMetadata.AssetId);

	// Executed inline rather than deferred to a later tick as the pack branch above is. Both callers
	// are already on the game thread, and this keeps the timing of the browser API's plugin install
	// - the path that has always started this workflow - exactly as it was.
	PluginInstallWorkflow->Execute();
}
