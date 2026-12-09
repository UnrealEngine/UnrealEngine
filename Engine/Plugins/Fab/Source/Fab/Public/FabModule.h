// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "FabCatalogTypes.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"

#include "Workflows/FabWorkflow.h"

#define MS_MODULE_NAME TEXT("Fab")

class IFabModule : public IModuleInterface
{
public:
	static inline IFabModule& Get()
	{
		return FModuleManager::LoadModuleChecked<IFabModule>(MS_MODULE_NAME);
	}

	static inline bool IsAvailable()
	{
		return FModuleManager::Get().IsModuleLoaded(MS_MODULE_NAME);
	}

	/**
	 * The module if it is loaded, null otherwise.
	 *
	 * Callers outside the Fab plugin must use this rather than Get(). Fab is optional in Launcher
	 * installs and the user can remove it, and Get() asserts when the module is absent. This never
	 * asks for a load, so it also returns null when the plugin is not enabled - though a plugin that
	 * lists Fab as a dependency, as FabToolset does, enables it even where the project does not.
	 */
	static inline IFabModule* GetPtr()
	{
		return FModuleManager::GetModulePtr<IFabModule>(MS_MODULE_NAME);
	}

	/**
	 * Starts the import of an already-resolved Fab asset.
	 *
	 * DownloadUrl must match the shape implied by AssetMetadata.AssetType: a BuildPatchServices
	 * manifest url for unreal-engine assets, with the CDN roots in DistributionPointBaseUrls, or a
	 * direct file url for the exchange formats.
	 *
	 * Fire and forget - this returns long before the asset is imported. An unreal-engine pack is
	 * queued for the next game-thread tick, so the call can return before that workflow starts. A
	 * call for an asset already in flight is ignored. Otherwise the asset counts as in flight from
	 * the moment this returns, unless AssetType is one neither this module nor a registered
	 * IFabWorkflowFactory handles, or the factory declines to create a workflow; those calls log an
	 * error and start nothing. Nothing is returned, so a caller that needs to know can check
	 * IsAssetOperationInProgress(AssetMetadata.AssetId) afterwards.
	 *
	 * Requires no Fab tab: the download and import are entirely native.
	 */
	virtual void InstallAsset(const FString& DownloadUrl, const FFabAssetMetadata& AssetMetadata) = 0;

	/**
	 * Starts the install of an already-resolved Fab code plugin.
	 *
	 * Separate from InstallAsset because a code plugin and an asset pack resolve to the same thing -
	 * a BuildPatchServices manifest with AssetType "unreal-engine" - and only the listing's
	 * distribution method says which is which. See FFabCatalogAssetFormat::DistributionMethod.
	 *
	 * Fire and forget, and a second call for an asset already in flight is ignored. The plugin is
	 * mounted when the download finishes, and the user is then asked to restart the editor; this
	 * returns long before either.
	 *
	 * Must be called on the game thread.
	 *
	 * @param bInstallToEngine true installs into the engine, which needs a writable engine
	 *        directory and explicit enablement in the .uproject. false installs into the project,
	 *        where the plugin is discovered on the next restart.
	 */
	virtual void InstallPlugin(
		const FString& DownloadUrl,
		const FFabAssetMetadata& AssetMetadata,
		bool bInstallToEngine) = 0;

	/**
	 * Whether a download or import is already running for this asset.
	 *
	 * The table is module-wide on purpose. Callers that start their own workflows must consult this
	 * rather than keeping a private list, or the same asset can be fetched twice concurrently by
	 * two callers neither of which can see the other.
	 */
	virtual bool IsAssetOperationInProgress(const FString& AssetId) const = 0;

	/**
	 * Records a caller-constructed workflow in the module-wide table under AssetId, the id that
	 * IsAssetOperationInProgress then answers for, and binds its completion and cancellation to
	 * untracking. Does not execute it; the caller does that.
	 *
	 * For callers that build their own workflows - the browser API's drag-and-drop and plugin
	 * install paths - so that they share one in-flight table with InstallAsset.
	 */
	virtual void TrackWorkflow(const TSharedPtr<IFabWorkflow>& Workflow, const FString& AssetId) = 0;

	/**
	 * Searches the whole Fab catalog, not just what the user owns.
	 *
	 * Does not require a signed-in account. Filtering happens server-side, so one page of results
	 * is an answer rather than a fragment of one; page further with FFabCatalogPage::NextCursor.
	 *
	 * Reports no ownership. A listing found here resolves through GetDownloadInfo only once the user
	 * owns it - SearchLibrary is what says whether they do.
	 *
	 * OnComplete is always invoked exactly once, on the game thread.
	 */
	virtual void SearchCatalog(const FFabCatalogSearchFilter& Filter, FFabCatalogSearchDelegate OnComplete) = 0;

	/**
	 * Fetches full detail for one listing: description, tags, licenses, ratings, localized price.
	 *
	 * The uid comes from a SearchCatalog or SearchLibrary result. Live listings only.
	 *
	 * Does not report engine versions - carry those forward from the search result instead.
	 *
	 * OnComplete is always invoked exactly once, on the game thread.
	 */
	virtual void GetListingDetail(const FString& ListingUid, FFabListingDetailDelegate OnComplete) = 0;

	/**
	 * Searches the signed-in user's library across every asset format, filtered server-side.
	 *
	 * Each result carries what an install needs: the listing uid for GetDownloadInfo, and the
	 * Unreal format's engine versions and distribution method.
	 *
	 * Signs in on demand if no session exists, so the first call may take a moment. Only the
	 * not-signed-in failure, whose error asks the user to sign in, is fixed by SignIn(). Sign-in
	 * being unavailable in this editor, or a token Fab refused, is not.
	 *
	 * OnComplete is invoked exactly once, on the game thread, while the module runs. A call still
	 * waiting on the sign-in when the module shuts down is dropped without one.
	 */
	virtual void SearchLibrary(const FFabOwnedListingFilter& Filter, FFabOwnedListingDelegate OnComplete) = 0;

	/**
	 * Resolves one format of a listing to what an install fetches.
	 *
	 * The listing must be one the user may download - usually a SearchLibrary result. For the
	 * Unreal format pass an engine version from the listing's own list; SelectInstallEngineVersion
	 * picks the one to use. What Fab resolves to decides where each download goes. A Manifest
	 * download goes to InstallAsset with AssetType "unreal-engine", or to InstallPlugin for a code
	 * plugin. A File download goes to InstallAsset with the matching type - glb, gltf, fbx or
	 * metahuman. Either way the listing uid is the asset id, as the Fab tab passes it.
	 *
	 * Signs in on demand. As for SearchLibrary, only the failure that asks the user to sign in is
	 * fixed by SignIn().
	 *
	 * OnComplete is invoked exactly once, on the game thread, while the module runs. A call still
	 * waiting on the sign-in when the module shuts down is dropped without one.
	 */
	virtual void GetDownloadInfo(const FFabDownloadInfoRequest& Request, FFabDownloadInfoDelegate OnComplete) = 0;

	/**
	 * Starts interactive sign-in, opening the Epic account portal in the user's system browser.
	 *
	 * Returns as soon as the browser has been asked to open. Completion is the user's to perform
	 * and cannot be waited on, so a caller should re-try whatever it was doing rather than assume
	 * success. Only needed once per machine - after that the persisted credential is restored
	 * silently.
	 *
	 * @return false if sign-in could not be started at all.
	 */
	virtual bool SignIn() = 0;
};
