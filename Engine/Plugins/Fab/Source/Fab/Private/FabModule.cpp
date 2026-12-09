// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FabModule.h"

#include "Engine.h"

#include "FabAssetInstaller.h"
#include "FabAuthentication.h"
#include "FabCatalogClient.h"
#include "FabBrowser.h"
#include "FabDownloader.h"
#include "FabLog.h"
#include "FabSettingsCustomization.h"
#include "FabWorkflowTracker.h"
#include "InterchangeManager.h"

#include "PropertyEditorModule.h"
#include "Engine/RendererSettings.h"
#include "Interfaces/IPluginManager.h"
#include "Modules/ModuleManager.h"

#include "Pipelines/Factories/InterchangeInstancedFoliageTypeFactory.h"

#include "Misc/EngineVersionComparison.h"

#if (UE_VERSION_OLDER_THAN(5, 4, 0))

#include "Settings/EditorExperimentalSettings.h"

#endif

DEFINE_LOG_CATEGORY(LogFab)

class FFabModule : public IFabModule
{
public:
	virtual void StartupModule() override
	{
		if (GIsEditor)
		{
			URendererSettings* RendererSettings                = GetMutableDefault<URendererSettings>();
			RendererSettings->bEnableVirtualTextureOpacityMask = true;
			RendererSettings->PostEditChange();

#if (UE_VERSION_OLDER_THAN(5, 4, 0))
			{
				UEditorExperimentalSettings* EditorSettings    = GetMutableDefault<UEditorExperimentalSettings>();
				EditorSettings->bEnableAsyncTextureCompilation = false;
				EditorSettings->PostEditChange();
			}
#endif
		}
		
		if (GIsEditor && !IsRunningCommandlet())
		{
			// In UEFN, the Emporium plugin provides its own Fab UI and tab spawner. Skip registering
			// our entry points so Emporium's UI is the only one visible and all Fab invocations route
			// through Emporium's tab.
			const TSharedPtr<IPlugin> EmporiumPlugin = IPluginManager::Get().FindPlugin(TEXT("Emporium"));
			if (EmporiumPlugin.IsValid() && EmporiumPlugin->IsEnabled())
			{
				return;
			}

			FFabBrowser::Init();
			FabAuthentication::Init();

			FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
			PropertyModule.RegisterCustomClassLayout("FabSettings", FOnGetDetailCustomizationInstance::CreateStatic(&FFabSettingsCustomization::MakeInstance));

			auto RegisterItems = []()
			{
				UInterchangeManager::GetInterchangeManager().RegisterFactory(UInterchangeInstancedFoliageTypeFactory::StaticClass());
			};

			if (GEngine)
			{
				RegisterItems();
			}
			else
			{
				FCoreDelegates::GetOnPostEngineInit().AddLambda(RegisterItems);
			}

			const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Fab"));

			if (Plugin.IsValid())
			{
				const FPluginDescriptor& Descriptor = Plugin->GetDescriptor();

				UE_LOGF(LogFab, Log,
					"Plugin initialized. VersionName: %ls (Version: %d) - Engine Version %ls",
					*Descriptor.VersionName,
					Descriptor.Version,
					*FEngineVersion::Current().ToString()
				);
			}
		}
	}

	virtual void ShutdownModule() override
	{
		// First, and unconditional. A workflow can hold the last reference to a BuildPatchServices
		// installer, which must be released before ShutdownBpsModule below. Workflows may also be in
		// flight in configurations that skipped the editor-only startup, and their completion
		// delegates hold a weak reference to the tracker.
		WorkflowTracker.Reset();
		CatalogClient.Reset();

		// Unconditional for the same reason: IFabModule can start a BuildPatchServices download in
		// an Emporium editor too, and its ticker and module must go before Core's statics do. Does
		// nothing when no download ever loaded BuildPatchServices.
		FFabDownloadRequest::ShutdownBpsModule();

		// Unconditional as well: it drops sign-in waits that would otherwise keep a timeout on Core's
		// ticker past this module's end. Releases nothing where EOS was never set up.
		FabAuthentication::Shutdown();

		if (GIsEditor && !IsRunningCommandlet())
		{
			// Emporium (UEFN) skips the editor-only startup, so it has nothing registered to tear
			// down. This skips those registrations only: an Emporium editor can still have started
			// a native install through IFabModule, which is why the teardown above sits outside it.
			const TSharedPtr<IPlugin> EmporiumPlugin = IPluginManager::Get().FindPlugin(TEXT("Emporium"));
			const bool bEmporiumEnabled = EmporiumPlugin.IsValid() && EmporiumPlugin->IsEnabled();
			if (!bEmporiumEnabled)
			{
				if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
				{
					FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
					PropertyModule.UnregisterCustomClassLayout("FabSettings");
				}
				FFabBrowser::Shutdown();
			}
		}
	}

	virtual void InstallAsset(const FString& DownloadUrl, const FFabAssetMetadata& AssetMetadata) override
	{
		FabAssetInstaller::InstallAsset(GetWorkflowTracker(), DownloadUrl, AssetMetadata);
	}

	virtual void InstallPlugin(const FString& DownloadUrl, const FFabAssetMetadata& AssetMetadata, bool bInstallToEngine) override
	{
		FabAssetInstaller::InstallPlugin(GetWorkflowTracker(), DownloadUrl, AssetMetadata, bInstallToEngine);
	}

	virtual bool IsAssetOperationInProgress(const FString& AssetId) const override
	{
		return WorkflowTracker.IsValid() && WorkflowTracker->IsProcessing(AssetId);
	}

	virtual void TrackWorkflow(const TSharedPtr<IFabWorkflow>& Workflow, const FString& AssetId) override
	{
		GetWorkflowTracker().Track(Workflow, AssetId);
	}

	virtual void SearchCatalog(const FFabCatalogSearchFilter& Filter, FFabCatalogSearchDelegate OnComplete) override
	{
		GetCatalogClient().SearchCatalog(Filter, OnComplete);
	}

	virtual void GetListingDetail(const FString& ListingUid, FFabListingDetailDelegate OnComplete) override
	{
		GetCatalogClient().GetListingDetail(ListingUid, OnComplete);
	}

	virtual void SearchLibrary(const FFabOwnedListingFilter& Filter, FFabOwnedListingDelegate OnComplete) override
	{
		GetCatalogClient().SearchLibrary(Filter, OnComplete);
	}

	virtual void GetDownloadInfo(const FFabDownloadInfoRequest& Request, FFabDownloadInfoDelegate OnComplete) override
	{
		GetCatalogClient().GetDownloadInfo(Request, OnComplete);
	}

	virtual bool SignIn() override
	{
		return FabAuthentication::LoginUsingAccountPortal();
	}

private:
	/**
	 * Created on first use rather than in StartupModule: the tracker has no startup cost worth
	 * paying in configurations that never touch Fab, and this keeps it alive independently of the
	 * editor-only branch above.
	 */
	FFabWorkflowTracker& GetWorkflowTracker()
	{
		if (!WorkflowTracker.IsValid())
		{
			WorkflowTracker = MakeShared<FFabWorkflowTracker>();
		}

		return *WorkflowTracker;
	}

	/** Created on first use, for the same reason as the tracker. */
	FFabCatalogClient& GetCatalogClient()
	{
		if (!CatalogClient.IsValid())
		{
			CatalogClient = MakeShared<FFabCatalogClient>();
		}

		return *CatalogClient;
	}

	TSharedPtr<FFabWorkflowTracker> WorkflowTracker;
	TSharedPtr<FFabCatalogClient> CatalogClient;
};

IMPLEMENT_MODULE(FFabModule, Fab);
