// Copyright Epic Games, Inc. All Rights Reserved.

#include "GDKPlatformDLC.h"
#if WITH_GRDK
#include "GDKTaskQueueHelpers.h"
#include "GDKThreadCheck.h"
#include "GDKRuntimeModule.h"
#include "IGDKPackageManifestModule.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/CString.h"
#include "Async/Async.h"
#include "Interfaces/IPluginManager.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/AssetRegistryState.h"
#include "PlatformDLCModule.h"


FGDKPlatformDLC::FGDKPlatformDLC()
	: bIsInitialized(false)
	, CurrentStoreContext(nullptr)
{
}


FGDKPlatformDLC::~FGDKPlatformDLC()
{
	if (bIsInitialized)
	{
		Shutdown();
	}
}

void FGDKPlatformDLC::Initialize()
{
	GDK_SCOPE_NOT_TIME_SENSITIVE(); // (startup only) XPackageEnumeratePackages is not safe to call on a time-sensitive thread

	// read configuration
	GConfig->GetBool(ConfigSectionName, TEXT("AutoMountDLC"), bAutoMountDLC, GEngineIni);
	GConfig->GetBool(ConfigSectionName, TEXT("AutoMountExistingDLC"), bAutoMountExistingDLC, GEngineIni);
	GConfig->GetBool(ConfigSectionName, TEXT("AutoMountPakFiles"), bAutoMountPakFiles, GEngineIni);
	GConfig->GetBool(ConfigSectionName, TEXT("AutoMountPlugin"), bAutoMountPlugin, GEngineIni);
	GConfig->GetBool(ConfigSectionName, TEXT("AutoMountAgeRestricted"), bAutoMountAgeRestricted, GEngineIni);
	GConfig->GetBool(ConfigSectionName, TEXT("AutoAcquireLicense"), bAutoAcquireLicense, GEngineIni);
#if !UE_BUILD_SHIPPING
	GConfig->GetBool(ConfigSectionName, TEXT("AllowDevOnlySideLoading"), bAllowDevOnlySideLoading, GEngineIni);
#endif

	// make sure the package manifest module is loaded
	IGDKPackageManifestModule::Get();

	// use the default user for acquiring DLC licenses from the store
	// @todo: should track user signing in & out in case this is advanced user model
	SetStoreUser( FPlatformUserId::CreateFromInternalId(0) );

	// build the StoreId map
	TArray<FString> DLCPackages;
	if (GConfig->GetArray(IGDKRuntimeModule::Get().GetConfigSectionName(), TEXT("DLCPackages"), DLCPackages, GEngineIni))
	{
		FScopeLock Lock(&PackageDataLock);
		for (FString& DLCPackage : DLCPackages)
		{
			DLCPackage.TrimStartAndEndInline();
			DLCPackage.ReplaceInline(TEXT("("), TEXT(""));
			DLCPackage.ReplaceInline(TEXT(")"), TEXT(""));
		
			FString DLCName;
			FString StoreId;
			if (FParse::Value(*DLCPackage, TEXT("DLCName="), DLCName) && FParse::Value(*DLCPackage, TEXT("StoreId="), StoreId))
			{
				DLCNameToStoreIdMap.Add(FName(*DLCName), StoreId);

				TSharedPtr<FPackageData> Package = AllPackages.Add_GetRef(MakeShared<FPackageData>(this, FName(*DLCName), StoreId));
				Package->Context.Package = Package;
			}
		}
	}
	
	// build the plugin map
	TArray<FString> DLCPlugins;
	if (GConfig->GetArray(IGDKRuntimeModule::Get().GetConfigSectionName(), TEXT("DLCPlugins"), DLCPlugins, GEngineIni))
	{
		FScopeLock Lock(&PackageDataLock);
		for (FString& DLCPlugin : DLCPlugins)
		{
			DLCPlugin.TrimStartAndEndInline();
			DLCPlugin.ReplaceInline(TEXT("("), TEXT(""));
			DLCPlugin.ReplaceInline(TEXT(")"), TEXT(""));
		
			FString DLCName;
			FString Plugin;
			if (FParse::Value(*DLCPlugin, TEXT("DLCName="), DLCName) && FParse::Value(*DLCPlugin, TEXT("Plugin="), Plugin))
			{
				if (ensure(DLCNameToStoreIdMap.Contains(FName(*DLCName))))
				{			
					DLCNameToPluginNameMap.Add(FName(*DLCName), Plugin);
				}
				else
				{
					UE_LOG(LogPlatformDLC, Warning, TEXT("Ignoring DLCPlugin %s because DLC %s is not known"), *Plugin, *DLCName);
				}
			}
		}
	}

	// create package data for any DLC
	// @todo: make this async
	auto EnumeratePackageCallback = [](void* Context, const XPackageDetails* Details)
	{
		FGDKPlatformDLC* This = (FGDKPlatformDLC*)Context;
		This->AsyncInitDLC(*Details, This->bAutoMountExistingDLC);
		return true;
	};
	XPackageEnumeratePackages( XPackageKind::Content, XPackageEnumerationScope::ThisOnly, this, EnumeratePackageCallback );

	// register a callback when new packages are downloaded
	auto PackageInstalledCallback = [](void* Context, const XPackageDetails* Details)
	{
		FGDKPlatformDLC* This = (FGDKPlatformDLC*)Context;
		This->AsyncInitDLC(*Details, This->bAutoMountDLC);
	};
	XPackageRegisterPackageInstalled(FGDKAsyncTaskQueue::GetGenericQueue(), this, PackageInstalledCallback, &PackageInstalledToken);

	bIsInitialized = true;
}

void FGDKPlatformDLC::Shutdown()
{
	// try to stop any current processing task
	ProcessingState = EProcessingState::Destroying;
	CurrentProcessingAsyncTask.TryCancel(true);
	PendingPackages.Reset();
	LostLicensePackages.Reset();
	CurrentProcessingPackage.Reset();

	// release all packages (only the package captured by AsyncGDKTask blocks will be kept alive)
	AllPackages.Reset();


	XPackageUnregisterPackageInstalled(PackageInstalledToken, true);

	if (CurrentStoreContext != nullptr)
	{
		XStoreCloseContextHandle(CurrentStoreContext);
		CurrentStoreContext = nullptr;
	}

	RemoveFromTicker();

	bIsInitialized = false;
}



bool FGDKPlatformDLC::Tick( float DeltaSeconds )
{
	switch (ProcessingState)
	{
		case EProcessingState::Idle:
		{
			FScopeLock Lock(&PackageDataLock);

			check(!CurrentProcessingPackage.IsValid());
			if (PendingPackages.Num() > 0)
			{
				// get the next package to mount
				CurrentProcessingPackage = PendingPackages.Pop();
				InitializePackage_GameThread(CurrentProcessingPackage);
			}
			else if (LostLicensePackages.Num() > 0)
			{
				// get the next lost license package
				CurrentProcessingPackage = LostLicensePackages.Pop();
				LicenseLost_GameThread(CurrentProcessingPackage);
				CurrentProcessingPackage.Reset();
			}
			else
			{
				// there's no more work to do
				RemoveFromTicker();
				return false;
			}
		}
		break;

		case EProcessingState::QueryingLicense:
		case EProcessingState::AcquiringLicense:
		case EProcessingState::MountingPackage:
		case EProcessingState::CachingData:
		{
			// nothing to do, but sanity check that the package is still valid
			check(CurrentProcessingPackage.IsValid());
		}
		break;

		case EProcessingState::MountingPlugin:
		{
			check(CurrentProcessingPackage.IsValid());
			MountPlugin_GameThread(CurrentProcessingPackage);
			check(ProcessingState == EProcessingState::Completed);
		}
		//... fall through to completion ...

		case EProcessingState::Completed:
		{
			check(CurrentProcessingPackage.IsValid());
			Complete_GameThread(CurrentProcessingPackage);
			check(!CurrentProcessingPackage.IsValid());
			check(ProcessingState == EProcessingState::Idle);
		}
		break;
	}

	// keep ticking
	return true;
}


void FGDKPlatformDLC::AsyncInitDLC(const XPackageDetails& Details, bool bMount)
{
	UE_CLOG(Details.installing, LogPlatformDLC, Error, TEXT("package %s is still installing - intelligent delivery is not supported for DLC at the moment"), UTF8_TO_TCHAR(Details.packageIdentifier) );

	TSharedPtr<FPackageData> Package;
	{
		FScopeLock Lock(&PackageDataLock);

		// find the package by store id
		for (const TSharedPtr<FPackageData>& ExistingPackage : AllPackages)
		{
			if (FCStringAnsi::Strcmp(ExistingPackage->StoreId, Details.storeId) == 0)
			{
				Package = ExistingPackage;
				break;
			}
		}

		if (!Package.IsValid())
		{
			UE_LOG(LogPlatformDLC, Warning, TEXT("Ignoring DLC with StoreId %s because it isn't referenced in DLCPackages config array"), UTF8_TO_TCHAR(Details.storeId));
			return;
		}

		Package->OnDownloaded(Details);
		PostNotification(Package->DLCName, ENotification::Downloaded, true);
	}

	if (bMount)
	{
		AddToPendingPackages( Package );
	}
}


bool FGDKPlatformDLC::AddToPendingPackages( TSharedPtr<FPackageData> Package )
{
	FScopeLock Lock(&PackageDataLock);
	PendingPackages.AddUnique(Package);
	AddToTicker();

	return true;
}


void FGDKPlatformDLC::InitializePackage_GameThread( TSharedPtr<FPackageData> Package )
{
	// if the package is already mounted and ready, just fire the callbacks again
	bool bHasLicense = (Package->LicenseState == ELicenseState::Licensed || Package->LicenseState == ELicenseState::Unlicensed_DevIgnore);
	if (Package->MountState == EMountState::Mounted && bHasLicense)
	{
		ProcessingState = EProcessingState::Completed;
		return;
	}

	// check for valid state
	if (bHasLicense && Package->MountState != EMountState::NotMounted && Package->MountState != EMountState::Unmounted)
	{
		checkNoEntry();
		return;
	}

	// early out if we are ignoring age-restricted DLC
	if (Package->bIsAgeRestricted && !bAutoMountAgeRestricted)
	{
		Package->MountState = EMountState::Ignored_AgeRestricted;
		ProcessingState = EProcessingState::Completed;
		UE_LOG(LogPlatformDLC, Log, TEXT("Ignoring DLC %s because it is age restricted for one or more of the currently logged in users"), *Package->PackageName );
		return;
	}

	// see if we should start acquiring a license
	bool bWantLicense = false;
	if (bAutoAcquireLicense)
	{
		// make sure there is a store context
		if (!EnsureValidStoreContext())
		{
			ProcessingState = EProcessingState::Completed;
			UE_LOG(LogPlatformDLC, Error, TEXT("cannot mount DLC"));
			return;
		}

		// see if we should acquire a license for this DLC
		bWantLicense = (CurrentStoreContext != nullptr && Package->DLCLicense == nullptr);
	}

	if (bWantLicense)
	{
		ProcessingState = EProcessingState::QueryingLicense;
		AsyncQueryLicense_GameThread(Package);
	}
	else
	{
		ProcessingState = EProcessingState::MountingPackage;
		AsyncMountPackage_GameThread(Package);
	}
}


void FGDKPlatformDLC::AsyncQueryLicense_GameThread( TSharedPtr<FPackageData> Package )
{
	check(Package->DLCLicense == nullptr);
	check(ProcessingState == EProcessingState::QueryingLicense);

	HRESULT hResult = AsyncGDKTask(
		CurrentProcessingAsyncTask,
		[Package, this](XAsyncBlock* Block)
		{
			return XStoreCanAcquireLicenseForPackageAsync(CurrentStoreContext, Package->PackageIdentifier, Block);
		},
		[Package, this](XAsyncBlock* Block)
		{
			// early out if the DLC system is being destroyed
			bool bCancel = (ProcessingState == EProcessingState::Destroying);
			if (bCancel)
			{
				return;
			}

			XStoreCanAcquireLicenseResult Result;
			HRESULT hResult = XStoreCanAcquireLicenseForPackageResult(Block, &Result);
			UE_CLOG(FAILED(hResult), LogPlatformDLC, Error, TEXT("failed to query license for package %s : 0x%X"), *Package->PackageName, hResult);

			if (SUCCEEDED(hResult) && Result.status != XStoreCanLicenseStatus::NotLicensableToUser)
			{
				ProcessingState = EProcessingState::AcquiringLicense;
				AsyncAcquireLicense_GameThread(Package);
			}
			else
			{
				Package->LicenseState = ELicenseState::Unlicensed;
				ProcessingState = EProcessingState::Completed;
				UE_CLOG(SUCCEEDED(hResult), LogPlatformDLC, Error, TEXT("Package %s is not licensable for the current store user (result = %d)"), *Package->PackageName, Result.status);
			}
		}
	);

	if (FAILED(hResult))
	{
		ProcessingState = EProcessingState::Completed;
		UE_LOG(LogPlatformDLC, Error, TEXT("Failed to start querying licensability for package %s : 0x%X"), *Package->PackageName, hResult);
	}
}


void FGDKPlatformDLC::AsyncAcquireLicense_GameThread( TSharedPtr<FPackageData> Package )
{
	check(Package->DLCLicense == nullptr);
	check(ProcessingState == EProcessingState::AcquiringLicense);

	HRESULT hResult = AsyncGDKTask(
		CurrentProcessingAsyncTask,
		[Package, this](XAsyncBlock* Block)
		{
			return XStoreAcquireLicenseForPackageAsync(CurrentStoreContext, Package->PackageIdentifier, Block);
		},
		[Package, this](XAsyncBlock* Block)
		{
			HRESULT hResult = XStoreAcquireLicenseForPackageResult(Block, &Package->DLCLicense);

			// early out if the DLC system is being destroyed (must be done after caching the DLC license so we don't leak it)
			bool bCancel = (ProcessingState == EProcessingState::Destroying);
			if (bCancel)
			{
				return;
			}

			if (SUCCEEDED(hResult) && XStoreIsLicenseValid(Package->DLCLicense) )
			{
				Package->LicenseState = ELicenseState::Licensed;

				// register for a callback when the license is lost
				hResult = XStoreRegisterPackageLicenseLost(Package->DLCLicense, FGDKAsyncTaskQueue::GetGenericQueue(), &Package->Context, &FGDKPlatformDLC::OnPackageLicenseLost, &Package->PackageLicenseLostToken );
				UE_CLOG(FAILED(hResult), LogPlatformDLC, Warning, TEXT("Could not register for GDK license lost callback : 0x%X"), hResult);

				// start mounting the DLC package
				ProcessingState = EProcessingState::MountingPackage;
				AsyncMountPackage_GameThread(Package);
				return;
			}

			// if we received a license that was not valid, close it now as there's nothing we can do with it
			if (Package->DLCLicense != nullptr)
			{
				XStoreCloseLicenseHandle(Package->DLCLicense);
				Package->DLCLicense = nullptr;
			}

			// handle failures
#if !UE_BUILD_SHIPPING
			if (bAllowDevOnlySideLoading && (
				hResult == 0x87e10bc6 || // LM_E_CONTENT_NOT_IN_CATALOG
				hResult == 0x803f9006 || // LM_E_ENTITLED_USER_SIGNED_OUT
				hResult == 0x87dd0013))  // AM_E_USER_NOT_FOUND
			{
				// this is most likely from using the GDK development tools to sideload the DLC package instead of aquiring it from the Store. Allow the mount to happen regardless
				UE_LOG(LogPlatformDLC, Warning, TEXT("Ignoring DLC license aquisition failure (0x%X) in non-shipping build. This will fail in Shipping"), hResult );
				Package->LicenseState = ELicenseState::Unlicensed_DevIgnore;

				ProcessingState = EProcessingState::MountingPackage;
				AsyncMountPackage_GameThread(Package);
			}
			else
#endif
			{
				Package->LicenseState = ELicenseState::Unlicensed;
				ProcessingState = EProcessingState::Completed;
				UE_LOG(LogPlatformDLC, Error, TEXT("Failed to get license for package %s : 0x%X"), *Package->PackageName, hResult);
			}
		}
	);

	if (FAILED(hResult))
	{
		Package->LicenseState = ELicenseState::Unlicensed;
		ProcessingState = EProcessingState::Completed;
		UE_LOG(LogPlatformDLC, Error, TEXT("Failed to start getting license for package %s : 0x%X"), *Package->PackageName, hResult);
	}
}


void FGDKPlatformDLC::AsyncMountPackage_GameThread( TSharedPtr<FPackageData> Package )
{
	check(ProcessingState == EProcessingState::MountingPackage);

	// if the package is already mounted, it means we've only reaquired the license
	if (Package->DLCHandle != nullptr && ensure(Package->MountState == EMountState::Mounted) )
	{
		ProcessingState = EProcessingState::Completed;
		PostNotification(Package->DLCName, ENotification::Entitlement, true);
		return;
	}


	HRESULT hResult = AsyncGDKTask(
		CurrentProcessingAsyncTask,
		[Package](XAsyncBlock* Block)
		{
			return XPackageMountWithUiAsync(Package->PackageIdentifier, Block);
		},
		[Package, this](XAsyncBlock* Block)
		{
			HRESULT hResult = XPackageMountWithUiResult(Block, &Package->DLCHandle);

			// early out if the DLC system is being destroyed (must be done after caching the DLC handle so we don't leak it)
			bool bCancel = (ProcessingState == EProcessingState::Destroying);
			if (bCancel)
			{
				return;
			}

			if (SUCCEEDED(hResult))
			{
				// continue to initialize the DLC package on a background thread
				ProcessingState = EProcessingState::CachingData;
				AsyncTask( ENamedThreads::AnyBackgroundThreadNormalTask, [Package, this]()
				{
					CachePackageData_BackgroundThread(Package);
				});
				return;
			}

			Package->MountState = EMountState::NotMounted;
			ProcessingState = EProcessingState::Completed;
			UE_LOG(LogPlatformDLC, Error, TEXT("Failed to mount DLC '%s' : 0x%X"), *Package->PackageName, hResult);
		}
	);

	if (FAILED(hResult))
	{
		Package->MountState = EMountState::NotMounted;
		ProcessingState = EProcessingState::Completed;
		UE_LOG(LogPlatformDLC, Error, TEXT("Failed to start mounting mount DLC '%s' : 0x%X"), *Package->PackageName, hResult);
	}
}


void FGDKPlatformDLC::CachePackageData_BackgroundThread( TSharedPtr<FPackageData> Package )
{
	check(ProcessingState == EProcessingState::CachingData);

	HRESULT hResult;

	// get the mount path
	char MountPath[MAX_PATH+1];
	hResult = XPackageGetMountPath(Package->DLCHandle, UE_ARRAY_COUNT(MountPath)-1, MountPath);
	if (FAILED(hResult))
	{
		Package->MountState = EMountState::NotMounted;
		ProcessingState = EProcessingState::Completed;
		UE_LOG(LogPlatformDLC, Error, TEXT("Failed to get mount path for DLC '%s' : 0x%X"), *Package->PackageName, hResult);

		XPackageCloseMountHandle(Package->DLCHandle);
		Package->DLCHandle = nullptr;
		return;
	}
	Package->MountPath = UTF8_TO_TCHAR(MountPath);


	// load package manifest
	IGDKPackageManifestModule::Get().LoadManifestFromDLC(Package->DLCHandle, Package->PackageIdentifier, Package->MountPath);

	// finalize on the GameThread
	ProcessingState = EProcessingState::MountingPlugin;
}


void FGDKPlatformDLC::MountPlugin_GameThread( TSharedPtr<FPackageData> Package )
{
	check(ProcessingState == EProcessingState::MountingPlugin);

	if (bAutoMountPakFiles)
	{
		// mount all available pak files. NOTE: intelligent delivery is not supported for DLC at the moment - only what is currently installed will be mounted
		TArray<FString> PakFileNames;
		IPlatformFile::GetPlatformPhysical().FindFilesRecursively(PakFileNames, *Package->MountPath, TEXT(".pak") );
		for (const FString& PakFileName : PakFileNames)
		{
			if (IGDKPackageManifestModule::Get().IsPakFileInstalled(Package->DLCHandle, PakFileName))
			{
				IPakFile* PakFile = FCoreDelegates::MountPak.IsBound() ? FCoreDelegates::MountPak.Execute(PakFileName, INDEX_NONE) : nullptr;
				if (PakFile)
				{
					UE_LOG(LogPlatformDLC, Log, TEXT("Successfully mounted %s"), *PakFileName);
				}
				else
				{
					UE_LOG(LogPlatformDLC, Log, TEXT("Failed to mount %s"), *PakFileName);
				}
			}
		}
	}

	if (bAutoMountPlugin && bAutoMountPakFiles && DLCNameToPluginNameMap.Contains(Package->DLCName))
	{
		const FString& PluginName = DLCNameToPluginNameMap.FindChecked(Package->DLCName);
	
		// find & load the .uplugin (should only be one per DLC, as specified by "RunUAT ... -DLCName=<plugin>")
		TArray<FString> FoundPlugins;
		IPlatformFile::GetPlatformPhysical().FindFilesRecursively(FoundPlugins, *Package->MountPath, *FString::Printf(TEXT("%s.uplugin"), *PluginName) );
		checkf(FoundPlugins.Num() != 0, TEXT("found %d plugins in %s - DLC should have 1!"), FoundPlugins.Num(), *Package->MountPath);

		Package->DLCPluginFilePath = FoundPlugins.Last();
		IPluginManager::Get().AddToPluginsList(Package->DLCPluginFilePath);

		Package->DLCPlugin = IPluginManager::Get().FindPlugin(PluginName);
		checkf(Package->DLCPlugin.IsValid(), TEXT("failed to find DLC plugin %s"), *PluginName);

		// ensure the plugin is mounted - will also load the shader code library if there is one
		if (Package->DLCPlugin->GetDescriptor().bExplicitlyLoaded)
		{
			IPluginManager::Get().MountExplicitlyLoadedPlugin_FromFileName(Package->DLCPluginFilePath);
		}
		else
		{
			UE_LOG(LogPlatformDLC, Warning, TEXT("Plugin %s is not marked for explicit loading - unmounting DLC %s may fail"), *PluginName, *Package->DLCName.ToString());
			IPluginManager::Get().MountNewlyCreatedPlugin(PluginName);
		}

		// load the asset registry for the new plugin
		if (Package->DLCPlugin->CanContainContent())
		{
			FString AssetRegistryFileName = Package->DLCPlugin->GetBaseDir() / TEXT("AssetRegistry.bin");
			AssetRegistryFileName.ReplaceInline(*Package->MountPath, TEXT("../../..") );

			FAssetRegistryState PluginAssetRegistry;
			if (FAssetRegistryState::LoadFromDisk(*AssetRegistryFileName, FAssetRegistryLoadOptions(), PluginAssetRegistry))
			{
				IAssetRegistry::GetChecked().AppendState(PluginAssetRegistry);
			}
			else
			{
				UE_LOG(LogPlatformDLC, Error, TEXT("Failed to load plugin asset registry state %s"), *AssetRegistryFileName);
			}
		}
	}

	// all done
	Package->MountState = EMountState::Mounted;
	Package->bWasPreviouslyMounted = true;
	ProcessingState = EProcessingState::Completed;
}


void FGDKPlatformDLC::Complete_GameThread( TSharedPtr<FPackageData> Package )
{
	check(IsInGameThread());

	// signal callback
	bool bSuccess = (Package->MountState == EMountState::Mounted);
	PostNotification(Package->DLCName, ENotification::Mounted, bSuccess);

	// remove the current work item & check for more work next tick
	CurrentProcessingPackage.Reset();
	ProcessingState = EProcessingState::Idle;
}


void FGDKPlatformDLC::LicenseLost_GameThread( TSharedPtr<FPackageData> Package )
{
	// close the existing license
	if (Package->DLCLicense != nullptr)
	{
		XStoreUnregisterPackageLicenseLost( Package->DLCLicense, Package->PackageLicenseLostToken, true);
		XStoreCloseLicenseHandle(Package->DLCLicense);
		Package->DLCLicense = nullptr;
	}
	Package->LicenseState = ELicenseState::LicenseLost;

	// signal that the license has been lost. it's up to the title whether they want to retry/unmount/terminate etc.
	PostNotification(Package->DLCName, ENotification::Entitlement, false);
}



bool FGDKPlatformDLC::Unmount( FName DLCName )
{
	TSharedPtr<FGDKPlatformDLC::FPackageData> Package = FindDLC(DLCName);
	if (!Package.IsValid())
	{
		UE_LOG(LogPlatformDLC, Error, TEXT("DLC %s not known"), *DLCName.ToString());
		return false;	
	}
	
	bool bSuccess = false;
	// @todo: make this async

	FScopeLock Lock(&PackageDataLock);

	if (Package->DLCHandle != nullptr)
	{
		// we must release the license before unmounting. if we hold this and the DLC is uninstalled & reinstalled, we may get device I/O errors
		if (Package->DLCLicense != nullptr)
		{
			XStoreUnregisterPackageLicenseLost( Package->DLCLicense, Package->PackageLicenseLostToken, true);
			XStoreCloseLicenseHandle(Package->DLCLicense);
			Package->DLCLicense = nullptr;
			Package->LicenseState = ELicenseState::Unlicensed;
		}

		// attempt to unregister the plugin as much as possible
		if (bAutoMountPlugin && bAutoMountPakFiles && Package->DLCPlugin.IsValid())
		{
			const FString& PluginName = DLCNameToPluginNameMap.FindChecked(Package->DLCName);

			FText FailureReason;
			if (Package->DLCPlugin->GetDescriptor().bExplicitlyLoaded)
			{
				bool bResult = IPluginManager::Get().UnmountExplicitlyLoadedPlugin(PluginName, &FailureReason);
				UE_CLOG(!bResult, LogPlatformDLC, Warning, TEXT("Failed to unmount plugin %s : %s"), *PluginName, *FailureReason.ToString());

				IPluginManager::Get().RemoveFromPluginsList( Package->DLCPluginFilePath );
			}
			else
			{
				// not possible to properly unmount, so just simulate the results
				IPluginManager::Get().OnPluginUnmounted().Broadcast(*Package->DLCPlugin);
				FPackageName::UnRegisterMountPoint( Package->DLCPlugin->GetMountedAssetPath(), Package->DLCPlugin->GetContentDir() );
			}
			Package->DLCPlugin.Reset();
			Package->DLCPluginFilePath.Reset();
		}

		// unmount all pak files
		if (bAutoMountPakFiles)
		{
			TArray<FString> PakFileNames;
			IPlatformFile::GetPlatformPhysical().FindFilesRecursively(PakFileNames, *Package->MountPath, TEXT(".pak") );
			for (const FString& PakFileName : PakFileNames)
			{
				if (IGDKPackageManifestModule::Get().IsPakFileInstalled(Package->DLCHandle, PakFileName))
				{
					bool bUnmounted = FCoreDelegates::OnUnmountPak.IsBound() ? FCoreDelegates::OnUnmountPak.Execute(PakFileName) : false;
					if (bUnmounted)
					{
						UE_LOG(LogPlatformDLC, Log, TEXT("Successfully unmounted %s"), *PakFileName);
					}
					else
					{
						UE_LOG(LogPlatformDLC, Log, TEXT("Failed to unmount %s"), *PakFileName);
					}
				}
			}
		}

		IGDKPackageManifestModule::Get().UnloadDLC(Package->DLCHandle);

		// unmount the package
		XPackageCloseMountHandle(Package->DLCHandle);
		Package->DLCHandle = nullptr;

		Package->MountState = EMountState::Unmounted;

		bSuccess = true;
	}

	PostNotification(DLCName, ENotification::Unmounted, bSuccess);
	return true;
}


void FGDKPlatformDLC::AddToTicker()
{
	if (!TickHandle.IsValid())
	{
		FTSTicker& Ticker = FTSTicker::GetCoreTicker();

		// Register delegate for ticker callback
		FTickerDelegate TickDelegate = FTickerDelegate::CreateRaw(this, &FGDKPlatformDLC::Tick);
		TickHandle = Ticker.AddTicker(TickDelegate, 0.1f);
	}
}

void FGDKPlatformDLC::RemoveFromTicker()
{
	FTSTicker& Ticker = FTSTicker::GetCoreTicker();

	// Unregister ticker delegate
	if (TickHandle.IsValid())
	{
		Ticker.RemoveTicker(TickHandle);
		TickHandle.Reset();
	}
}



void FGDKPlatformDLC::OnInstallationProgressChanged(void* Context, XPackageInstallationMonitorHandle Monitor)
{
	TSharedPtr<FPackageData> Package = ((FPackageData::FContext*)Context)->Package.Pin();
	if (Package.IsValid())
	{
		XPackageInstallationProgress Progress;
		XPackageGetInstallationProgress(Monitor, &Progress);
		Package->CachedInstalledBytes = Progress.installedBytes;
		Package->CachedTotalBytes = Progress.totalBytes;

		const float Percent = (Progress.totalBytes > 0) ? 100.0f * (float)Progress.installedBytes / (float)Progress.totalBytes : 0.0f;
		UE_LOG(LogPlatformDLC, Verbose, TEXT("DLC %s download progress changed: %20llu / %20llu bytes  (%6.2f%%)  %s"), *Package->DLCName.ToString(), Progress.installedBytes, Progress.totalBytes, Percent, Progress.completed ? TEXT("Completed") : TEXT(""));
	}
}


void FGDKPlatformDLC::OnPackageLicenseLost(void* Context)
{
	TSharedPtr<FPackageData> Package = ((FPackageData::FContext*)Context)->Package.Pin();
	{
		FScopeLock Lock(&Package->Owner->PackageDataLock);
		Package->Owner->LostLicensePackages.AddUnique(Package);
		Package->Owner->AddToTicker();

		XStoreUnregisterPackageLicenseLost( Package->DLCLicense, Package->PackageLicenseLostToken, false);
	}
}



void FGDKPlatformDLC::SetStoreUser( FPlatformUserId PlatformUserId )
{
	FGDKUserHandle NewStoreUser = IGDKRuntimeModule::Get().GetUserHandleByPlatformId(PlatformUserId);
	if (NewStoreUser != CurrentStoreUser)
	{
		CurrentStoreUser = NewStoreUser;
		CurrentStoreUserId = PlatformUserId;

		if (CurrentStoreContext != nullptr)
		{
			XStoreCloseContextHandle(CurrentStoreContext);
			CurrentStoreContext = nullptr;
		}
	}
}

bool FGDKPlatformDLC::EnsureValidStoreContext()
{
	if (CurrentStoreUser.IsValid() && CurrentStoreContext == nullptr)
	{
		GDK_SCOPE_NOT_TIME_SENSITIVE(); // XStoreCreateContext is not safe to call on a time-sensitive thread

		HRESULT hResult = XStoreCreateContext(CurrentStoreUser, &CurrentStoreContext);
		if (FAILED(hResult))
		{
			UE_LOG(LogPlatformDLC, Error, TEXT("Failed to create store context for user %s : 0x%X"), *LexToString(CurrentStoreUser), hResult);
			return false;
		}
	}

	return true;
}



TSharedPtr<FGDKPlatformDLC::FPackageData> FGDKPlatformDLC::FindDLC( FName DLCName )
{
	FScopeLock Lock(&PackageDataLock);

	for (TSharedPtr<FPackageData> PackageData : AllPackages)
	{
		if (PackageData->DLCName == DLCName)
		{
			return PackageData;
		}
	}

	return nullptr;
}

TSharedPtr<const FGDKPlatformDLC::FPackageData> FGDKPlatformDLC::FindDLC( FName DLCName ) const
{
	TSharedPtr<FPackageData> Result = const_cast<FGDKPlatformDLC*>(this)->FindDLC(DLCName);
	return Result;
}

bool FGDKPlatformDLC::IsInitialized() const
{
	return bIsInitialized;
}

bool FGDKPlatformDLC::HasEntitlement( FName DLCName ) const
{
	TSharedPtr<const FPackageData> Package = FindDLC(DLCName);
	return Package.IsValid() && (Package->LicenseState == ELicenseState::Licensed || Package->LicenseState == ELicenseState::Unlicensed_DevIgnore);
}

bool FGDKPlatformDLC::IsMounted( FName DLCName ) const
{
	TSharedPtr<const FPackageData> Package = FindDLC(DLCName);
	return Package.IsValid() && (Package->MountState == EMountState::Mounted);
}

bool FGDKPlatformDLC::IsDownloaded( FName DLCName ) const
{
	TSharedPtr<const FPackageData> Package = FindDLC(DLCName);
	return Package.IsValid() && Package->DownloadState == EDownloadState::Downloaded;
}


bool FGDKPlatformDLC::Mount( FName DLCName )
{
	TSharedPtr<FPackageData> Package = FindDLC(DLCName);
	if (!Package.IsValid())
	{
		return false;
	}

	return AddToPendingPackages(Package);
}


bool FGDKPlatformDLC::GetDownloadSize( FName DLCName, uint64& OutCurrentInstallSize, uint64& OutFullInstallSize ) const
{
	OutCurrentInstallSize = 0;
	OutFullInstallSize = 0;

	TSharedPtr<const FPackageData> Package = FindDLC(DLCName);
	if (!Package.IsValid())
	{
		return false;
	}

	// CachedTotalBytes is 0 before a download has started, and UINT64_MAX until the GDK resolves the package size
	if (Package->CachedTotalBytes == 0 || Package->CachedTotalBytes == UINT64_MAX)
	{
		return false;
	}

	OutCurrentInstallSize = Package->CachedInstalledBytes;
	OutFullInstallSize = Package->CachedTotalBytes;
	return true;
}

FString FGDKPlatformDLC::GetRootDirectory( FName DLCName ) const
{
	TSharedPtr<const FPackageData> Package = FindDLC(DLCName);
	if (ensure(Package.IsValid() && Package->MountState == EMountState::Mounted))
	{
		return Package->MountPath;
	}

	return FString();
}

TArray<FName> FGDKPlatformDLC::GetAllDLCNames() const
{
	FScopeLock Lock(&PackageDataLock);

	TArray<FName> DLCNames;
	DLCNameToStoreIdMap.GetKeys(DLCNames);

	return MoveTemp(DLCNames);
}

TArray<FName> FGDKPlatformDLC::GetMountedDLCNames() const
{
	TArray<FName> DLCNames;
	for (const FName& DLCName : GetAllDLCNames())
	{
		if (IsMounted(DLCName) && HasEntitlement(DLCName))
		{
			DLCNames.Add(DLCName);
		}
	}

	return MoveTemp(DLCNames);
}

FString FGDKPlatformDLC::GetStoreId( FName DLCName ) const
{
	const FString* StoreIdPtr = DLCNameToStoreIdMap.Find(DLCName);
	if (StoreIdPtr != nullptr)
	{
		return *StoreIdPtr;
	}

	return FString();
}

FGDKPlatformDLC::FOnDLCNotification& FGDKPlatformDLC::OnNotification()
{
	return OnNotificationDelegate;
}

void FGDKPlatformDLC::PostNotification(FName DLCName, ENotification Notification, bool bSuccess)
{
	ExecuteOnGameThread( UE_SOURCE_LOCATION, [this, DLCName, Notification, bSuccess]
	{
		OnNotificationDelegate.Broadcast(DLCName, Notification, bSuccess);
	});
}




FGDKPlatformDLC::FPackageData::FPackageData(FGDKPlatformDLC* InOwner, const FName& InDLCName, const FString& InStoreId)
	: Owner(InOwner)
	, DLCName(InDLCName)
{
	FCStringAnsi::Strncpy(StoreId, TCHAR_TO_UTF8(*InStoreId), STORE_SKU_ID_SIZE);
	PackageName = InDLCName.ToString(); // placeholder until the display name is known
}




FGDKPlatformDLC::FPackageData::~FPackageData()
{
	DestroyInstallationMonitor();

	if (DLCHandle != nullptr)
	{
		XPackageCloseMountHandle(DLCHandle);
		DLCHandle = nullptr;
	}

	if (DLCLicense != nullptr)
	{
		XStoreUnregisterPackageLicenseLost( DLCLicense, PackageLicenseLostToken, true);
		XStoreCloseLicenseHandle(DLCLicense);
		DLCLicense = nullptr;
	}
}

void FGDKPlatformDLC::FPackageData::OnDownloading(const char* InPackageIdentifier)
{
	// store package details
	FCStringAnsi::Strncpy(PackageIdentifier, InPackageIdentifier, XPACKAGE_IDENTIFIER_MAX_LENGTH);
	
	DownloadState = EDownloadState::Downloading;
	CreateInstallationMonitor(PackageIdentifier);
}


void FGDKPlatformDLC::FPackageData::OnDownloaded(const XPackageDetails& InDetails)
{
	// store package details
	FCStringAnsi::Strncpy(PackageIdentifier, InDetails.packageIdentifier, XPACKAGE_IDENTIFIER_MAX_LENGTH);
	bIsAgeRestricted = InDetails.ageRestricted;
	if (InDetails.displayName[0] != '\0')
	{
		PackageName = UTF8_TO_TCHAR(InDetails.displayName);
	}

	DownloadState = EDownloadState::Downloaded;
	DestroyInstallationMonitor();
}


void FGDKPlatformDLC::FPackageData::OnUninstalled()
{
	// clear package details 
	PackageIdentifier[0] = '\0';
	MountPath.Reset();
	DLCPlugin.Reset();
	DLCPluginFilePath.Reset();
	CachedInstalledBytes = 0; // not clearing CachedTotalBytes too because that will not change on a subsequent re-download
	MountState = EMountState::NotMounted;
	
	DownloadState = EDownloadState::NotDownloaded;
	DestroyInstallationMonitor();	
}


void FGDKPlatformDLC::FPackageData::CreateInstallationMonitor(const char* Identifier)
{
	if (InstallationMonitorHandle == nullptr)
	{
		HRESULT hResult = XPackageCreateInstallationMonitor(Identifier, 0, nullptr, 500, FGDKAsyncTaskQueue::GetGenericQueue(), &InstallationMonitorHandle);
		if (SUCCEEDED(hResult))
		{
			XPackageInstallationProgress Progress;
			XPackageGetInstallationProgress(InstallationMonitorHandle, &Progress);
			CachedInstalledBytes = Progress.installedBytes;
			CachedTotalBytes = Progress.totalBytes;

			hResult = XPackageRegisterInstallationProgressChanged(InstallationMonitorHandle, &Context, &FGDKPlatformDLC::OnInstallationProgressChanged, &InstallationProgressToken);
			UE_CLOG(FAILED(hResult), LogPlatformDLC, Warning, TEXT("Failed to register installation progress callback for %s : 0x%X"), *PackageName, hResult);
		}
		else
		{
			UE_LOG(LogPlatformDLC, Warning, TEXT("Failed to create installation monitor for %s : 0x%X"), *PackageName, hResult);
		}
	}
}


void FGDKPlatformDLC::FPackageData::DestroyInstallationMonitor()
{
	if (InstallationMonitorHandle != nullptr)
	{
		XPackageUnregisterInstallationProgressChanged(InstallationMonitorHandle, InstallationProgressToken, true);
		InstallationProgressToken = {};
		
		XPackageCloseInstallationMonitorHandle(InstallationMonitorHandle);
		InstallationMonitorHandle = nullptr;
	}
}





bool FGDKPlatformDLC::Uninstall( FName DLCName )
{
	GDK_SCOPE_NOT_TIME_SENSITIVE(); // (debug only) XPackageUninstallPackage is not safe to call on a time-sensitive thread

	TSharedPtr<FGDKPlatformDLC::FPackageData> Package = FindDLC(DLCName);
	if (Package.IsValid())
	{
		if (Package->DLCHandle == nullptr)
		{
			bool bSuccess = XPackageUninstallPackage(Package->PackageIdentifier);
			if (bSuccess)
			{
				FScopeLock Lock(&PackageDataLock);
				Package->OnUninstalled();
			}
			PostNotification(Package->DLCName, ENotification::Uninstalled, bSuccess);
			return true;
		}
		else
		{
			UE_LOG(LogPlatformDLC, Error, TEXT("DLC %s must be unmounted before it can be uninstalled"), *DLCName.ToString());
			return false;
		}

	}

	return false;
}

bool FGDKPlatformDLC::Download( FName DLCName )
{
	TSharedPtr<FGDKPlatformDLC::FPackageData> Package = FindDLC(DLCName);
	if (!Package.IsValid())
	{
		return false;
	}

	if (Package->DownloadState == EDownloadState::Downloaded)
	{
		PostNotification(DLCName, ENotification::Downloaded, true);
		return true;
	}

	if (Package->DownloadState == EDownloadState::Downloading)
	{
		return true;
	}

	// make sure there is a store context
	if (!EnsureValidStoreContext())
	{
		return false;
	}

	// kick off the async download
	HRESULT hResult = AsyncGDKTask(
		[this, Package]( XAsyncBlock* AsyncBlock )
		{
			const char* StoreIds[] = 
			{
				Package->StoreId
			};

			return XStoreDownloadAndInstallPackagesAsync( CurrentStoreContext, StoreIds, 1, AsyncBlock );
		},
		[this, DLCName, Package]( XAsyncBlock* AsyncBlock )
		{
			HRESULT hResult;

			uint32 NumPackages = 0;
			hResult = XStoreDownloadAndInstallPackagesResultCount( AsyncBlock, &NumPackages );
			if (FAILED(hResult) || NumPackages == 0)
			{
				UE_LOG(LogPlatformDLC, Error, TEXT("failed to get installing packages count for %s : 0x%X"), *DLCName.ToString(), hResult );
				PostNotification(DLCName, ENotification::Downloaded, false);
				return;
			}
			if (NumPackages > 1) // download will still trigger XPackageRegisterPackageInstalled
			{
				UE_LOG(LogPlatformDLC, Error, TEXT("expected to get 1 package being downloaded for %s, but got %d. Installation progress will not be tracked"), *DLCName.ToString(), NumPackages );
				return;
			}

			char PackageIdentifier[XPACKAGE_IDENTIFIER_MAX_LENGTH];
			hResult = XStoreDownloadAndInstallPackagesResult( AsyncBlock, 1, &PackageIdentifier );
			if (FAILED(hResult))
			{
				UE_LOG(LogPlatformDLC, Error, TEXT("failed to get installing package identifier for %s : 0x%X"), *DLCName.ToString(), hResult );
				PostNotification(DLCName, ENotification::Downloaded, false);
				return;
			}

			// the download was successfully started. we must have a valid license for this before we can mount it
			UE_LOG(LogPlatformDLC, Log, TEXT("Downloading package %s for DLC %s"), UTF8_TO_TCHAR(PackageIdentifier), *DLCName.ToString() );
			{
				FScopeLock Lock(&PackageDataLock);
				Package->OnDownloading(PackageIdentifier);
			}
		},
		FGDKAsyncTaskQueue::GetBackgroundTaskQueue() // completion callback happens on a background thread
	);

	return SUCCEEDED(hResult);
}

#if !UE_BUILD_SHIPPING
FString FGDKPlatformDLC::Debug_GetStateDescription() const
{
	return FString::Printf( TEXT("GDK DLC.  Store User: %-3d %-16s   Processing State: %s"), CurrentStoreUserId.GetInternalId(), *IGDKRuntimeModule::Get().GetGamertag(CurrentStoreUser), *LexToString(ProcessingState) );

}

bool FGDKPlatformDLC::Debug_GetPackageDescription( int PackageIndex, FString& OutDescription, FColor& OutColor ) const
{
	TSharedPtr<FPackageData> Package;
	{
		FScopeLock Lock(&PackageDataLock);
		if (!AllPackages.IsValidIndex(PackageIndex))
		{
			return false;
		}
		Package = AllPackages[PackageIndex];
	}

	if (Package->DownloadState == EDownloadState::NotDownloaded)
	{
		OutColor = FColor::Silver;
	}
	else if (Package->DownloadState == EDownloadState::Downloading)
	{
		OutColor = FColor::Cyan;
	}
	else if (Package->MountState == EMountState::NotMounted || Package->MountState == EMountState::Unmounted)
	{
		OutColor = FColor::Silver;
	}
	else if (Package->MountState == EMountState::Mounted)
	{
		bool bIsLicensed = (Package->LicenseState == ELicenseState::Licensed) || (Package->LicenseState == ELicenseState::Unlicensed_DevIgnore);
		OutColor = bIsLicensed ? FColor::Green : FColor::Yellow;
	}
	else if (Package->MountState < EMountState::Mounted)
	{
		OutColor = FColor::Yellow;
	}
	else
	{
		OutColor = FColor::Red;
	}

	FString DownloadState;
	if (Package->DownloadState == EDownloadState::Downloading && Package->CachedTotalBytes > 0 && Package->CachedTotalBytes != UINT64_MAX)
	{
		const float Percent = 100.0f * (float)Package->CachedInstalledBytes / (float)Package->CachedTotalBytes;
		DownloadState = FString::Printf(TEXT("Downloading(%.0f%%)"), Percent);
	}
	else
	{
		DownloadState = LexToString(Package->DownloadState);
	}

	OutDescription = FString::Printf(TEXT(".......%-30s %-20s %-15s %-15s (%s)"), *Package->DLCName.ToString(), *DownloadState, *LexToString(Package->MountState), *LexToString(Package->LicenseState), *Package->PackageName );
	return true;
}
#endif //UE_BUILD_SHIPPING


FString LexToString( FGDKPlatformDLC::EMountState MountState )
{
	switch (MountState)
	{
		case FGDKPlatformDLC::EMountState::NotMounted:              return TEXT("NotMounted");
		case FGDKPlatformDLC::EMountState::Mounted:                 return TEXT("Mounted");
		case FGDKPlatformDLC::EMountState::Unmounted:               return TEXT("Unmounted");
		case FGDKPlatformDLC::EMountState::Ignored_AgeRestricted:   return TEXT("Ignored(AgeRestricted)");
		default:                                                    return TEXT("Invalid");
	}
}

FString LexToString( FGDKPlatformDLC::ELicenseState LicenseState )
{
	switch(LicenseState)
	{
		case FGDKPlatformDLC::ELicenseState::Unlicensed:            return TEXT("Unlicensed");
		case FGDKPlatformDLC::ELicenseState::Licensed:              return TEXT("Licensed");
		case FGDKPlatformDLC::ELicenseState::LicenseLost:           return TEXT("LicenseLost");
		case FGDKPlatformDLC::ELicenseState::Unlicensed_DevIgnore:  return TEXT("Unlicensed(Sideload)");
        default:                                                    return TEXT("Invalid");
	}
}

FString LexToString( FGDKPlatformDLC::EProcessingState ProcessingState )
{
	switch(ProcessingState)
	{
        case FGDKPlatformDLC::EProcessingState::Idle:               return TEXT("Idle");
		case FGDKPlatformDLC::EProcessingState::QueryingLicense:    return TEXT("QueryingLicense");
		case FGDKPlatformDLC::EProcessingState::AcquiringLicense:   return TEXT("AcquiringLicense");
		case FGDKPlatformDLC::EProcessingState::MountingPackage:    return TEXT("MountingPackage");
		case FGDKPlatformDLC::EProcessingState::CachingData:        return TEXT("CachingData");
		case FGDKPlatformDLC::EProcessingState::MountingPlugin:     return TEXT("MountingPlugin");
        case FGDKPlatformDLC::EProcessingState::Completed:          return TEXT("Completed");
		case FGDKPlatformDLC::EProcessingState::Destroying:         return TEXT("Destroying");
        default:                                                    return TEXT("Invalid");
	}
}

FString LexToString( FGDKPlatformDLC::EDownloadState DownloadState )
{
	switch(DownloadState)
	{
		case FGDKPlatformDLC::EDownloadState::NotDownloaded:  return TEXT("NotDownloaded");
		case FGDKPlatformDLC::EDownloadState::Downloading:    return TEXT("Downloading");
		case FGDKPlatformDLC::EDownloadState::Downloaded:     return TEXT("Downloaded");
		default:                                              return TEXT("Invalid");
	}
}

#endif //WITH_GRDK
