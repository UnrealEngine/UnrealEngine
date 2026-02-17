// Copyright Epic Games, Inc. All Rights Reserved.

#include "GDKDLCHandler.h"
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

DEFINE_LOG_CATEGORY(LogGDKDLC);

static bool GGDKDLCMountAgeRestrictedDLC = false;
static FAutoConsoleVariableRef CVarDLCMountAgeRestrictedDLC(
	TEXT( "GDK.DLC.MountAgeRestricted" ),
	GGDKDLCMountAgeRestrictedDLC,
	TEXT( "Whether to attempt to mount age-restricted DLC. This will trigger a parental controls consent prompt." ));

static bool GGDKDLCAutoMountOnStartupDLC = true;
static FAutoConsoleVariableRef CVarDLCAutoMountOnStartupDLC(
	TEXT( "GDK.DLC.MountOnStartup" ),
	GGDKDLCAutoMountOnStartupDLC,
	TEXT( "Whether to automatically mount any downloaded DLC on system startup." ),
	ECVF_ReadOnly);

static bool GGDKDLCAutoMountRuntimeDLC = true;
static FAutoConsoleVariableRef CVarDLCAutoMountRuntimeDLC(
	TEXT( "GDK.DLC.MountAtRuntime" ),
	GGDKDLCAutoMountRuntimeDLC,
	TEXT( "Whether to automatically mount any new DLC that is downloaded once the application is up and running." ),
	ECVF_ReadOnly);

static bool GGDKDLCAutoAcquireLicenses = true;
static FAutoConsoleVariableRef CVarDLCAutoAcquireLicenses(
	TEXT( "GDK.DLC.AutoAcquireLicense" ),
	GGDKDLCAutoAcquireLicenses,
	TEXT( "Whether to attempt to acquire the license for any DLC before attempting to mount. If this is false, the title must manage licensing directly." ));

#if !UE_BUILD_SHIPPING
static bool GGDKDLCIgnoreDevelopmentLicenseIssues = true;
static FAutoConsoleVariableRef CVarDLCIgnoreDevelopmentLicenseIssues(
	TEXT( "GDK.DLC.IgnoreDevelopmentLicenseIssues" ),
	GGDKDLCIgnoreDevelopmentLicenseIssues,
	TEXT( "Whether to ignore certain failure states when license aquisition fails in a non-shipping build - typically during dev sideloading scenarios." ));
#endif

FGDKDLCHandler::FGDKDLCHandler()
	: CurrentStoreContext(nullptr)
{
	GDK_SCOPE_NOT_TIME_SENSITIVE(); // (startup only) XPackageEnumeratePackages is not safe to call on a time-sensitive thread

	// make sure the package manifest module is loaded
	IGDKPackageManifestModule::Get();

	// use the default user for acquiring DLC licenses from the store
	SetStoreUser( FPlatformUserId::CreateFromInternalId(0) );

	// create package data for any DLC
	auto EnumeratePackageCallback = [](void* Context, const XPackageDetails* Details)
	{
		FGDKDLCHandler* This = (FGDKDLCHandler*)Context;
		This->AsyncInitDLC(*Details, GGDKDLCAutoMountOnStartupDLC);
		return true;
	};
	XPackageEnumeratePackages( XPackageKind::Content, XPackageEnumerationScope::ThisOnly, this, EnumeratePackageCallback );

	// register a callback when new packages are downloaded
	auto PackageInstalledCallback = [](void* Context, const XPackageDetails* Details)
	{
		FGDKDLCHandler* This = (FGDKDLCHandler*)Context;
		This->AsyncInitDLC(*Details, GGDKDLCAutoMountRuntimeDLC);
	};
	XPackageRegisterPackageInstalled(FGDKAsyncTaskQueue::GetGenericQueue(), this, PackageInstalledCallback, &PackageInstalledToken);
}


FGDKDLCHandler::~FGDKDLCHandler()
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
}


bool FGDKDLCHandler::Tick( float DeltaSeconds )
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


void FGDKDLCHandler::AsyncInitDLC(const XPackageDetails& Details, bool bMount)
{
	UE_CLOG(Details.installing, LogGDKDLC, Error, TEXT("package %s is still installing - intelligent delivery is not supported for DLC at the moment"), UTF8_TO_TCHAR(Details.packageIdentifier) );

	// add package and prepare for enumeration callbacks
	TSharedPtr<FPackageData> Package;
	{
		FScopeLock Lock(&PackageDataLock);
		Package = AllPackages.Add_GetRef( MakeShared<FPackageData>(this, Details));
		Package->Context.Package = Package; // initialize the callback context. necessary to support those GDK callback functions that only take a raw context pointer
	}

	// mount the DLC package automatically, if requested (this is typically done for DLC that arrives after engine startup)
	if (bMount)
	{
		AddToPendingPackages( Package );
	}
}


void FGDKDLCHandler::AddToPendingPackages( TSharedPtr<FPackageData> Package )
{
	FScopeLock Lock(&PackageDataLock);
	PendingPackages.AddUnique(Package);
	AddToTicker();
}


void FGDKDLCHandler::InitializePackage_GameThread( TSharedPtr<FPackageData> Package )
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
	if (Package->bIsAgeRestricted && !GGDKDLCMountAgeRestrictedDLC)
	{
		Package->MountState = EMountState::Ignored_AgeRestricted;
		ProcessingState = EProcessingState::Completed;
		UE_LOG(LogGDKDLC, Log, TEXT("Ignoring DLC %s because it is age restricted for one or more of the currently logged in users"), *Package->PackageName );
		return;
	}

	// see if we should start acquiring a license
	bool bWantLicense = false;
	if (GGDKDLCAutoAcquireLicenses)
	{
		// make sure there is a store context
		if (!EnsureValidStoreContext())
		{
			ProcessingState = EProcessingState::Completed;
			UE_LOG(LogGDKDLC, Error, TEXT("cannot mount DLC"));
			return;
		}

		// see if we should acquire a license for this DLC
		bWantLicense = (CurrentStoreContext != nullptr && Package->DLCLicense == nullptr);
	}

	if (bWantLicense)
	{
		Package->StoreUserId = CurrentStoreUserId;
		ProcessingState = EProcessingState::QueryingLicense;
		AsyncQueryLicense_GameThread(Package);
	}
	else
	{
		ProcessingState = EProcessingState::MountingPackage;
		AsyncMountPackage_GameThread(Package);
	}
}


void FGDKDLCHandler::AsyncQueryLicense_GameThread( TSharedPtr<FPackageData> Package )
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
			UE_CLOG(FAILED(hResult), LogGDKDLC, Error, TEXT("failed to query license for package %s : 0x%X"), *Package->PackageName, hResult);

			if (SUCCEEDED(hResult) && Result.status != XStoreCanLicenseStatus::NotLicensableToUser)
			{
				ProcessingState = EProcessingState::AcquiringLicense;
				AsyncAcquireLicense_GameThread(Package);
			}
			else
			{
				Package->LicenseState = ELicenseState::Unlicensed;
				ProcessingState = EProcessingState::Completed;
				UE_CLOG(SUCCEEDED(hResult), LogGDKDLC, Error, TEXT("Package %s is not licensable for the current store user (result = %d)"), *Package->PackageName, Result.status);
			}
		}
	);

	if (FAILED(hResult))
	{
		ProcessingState = EProcessingState::Completed;
		UE_LOG(LogGDKDLC, Error, TEXT("Failed to start querying licensability for package %s : 0x%X"), *Package->PackageName, hResult);
	}
}


void FGDKDLCHandler::AsyncAcquireLicense_GameThread( TSharedPtr<FPackageData> Package )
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
				hResult = XStoreRegisterPackageLicenseLost(Package->DLCLicense, FGDKAsyncTaskQueue::GetGenericQueue(), &Package->Context, &FGDKDLCHandler::OnPackageLicenseLost, &Package->PackageLicenseLostToken );
				UE_CLOG(FAILED(hResult), LogGDKDLC, Warning, TEXT("Could not register for GDK license lost callback : 0x%X"), hResult);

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
			if (GGDKDLCIgnoreDevelopmentLicenseIssues && (
				hResult == 0x87e10bc6 || // LM_E_CONTENT_NOT_IN_CATALOG
				hResult == 0x803f9006 || // LM_E_ENTITLED_USER_SIGNED_OUT
				hResult == 0x87dd0013))  // AM_E_USER_NOT_FOUND
			{
				// this is most likely from using the GDK development tools to sideload the DLC package instead of aquiring it from the Store. Allow the mount to happen regardless
				UE_LOG(LogGDKDLC, Warning, TEXT("Ignoring DLC license aquisition failure (0x%X) in non-shipping build. This will fail in Shipping"), hResult );
				Package->LicenseState = ELicenseState::Unlicensed_DevIgnore;

				ProcessingState = EProcessingState::MountingPackage;
				AsyncMountPackage_GameThread(Package);
			}
			else
#endif
			{
				Package->LicenseState = ELicenseState::Unlicensed;
				ProcessingState = EProcessingState::Completed;
				UE_LOG(LogGDKDLC, Error, TEXT("Failed to get license for package %s : 0x%X"), *Package->PackageName, hResult);
			}
		}
	);

	if (FAILED(hResult))
	{
		Package->LicenseState = ELicenseState::Unlicensed;
		ProcessingState = EProcessingState::Completed;
		UE_LOG(LogGDKDLC, Error, TEXT("Failed to start getting license for package %s : 0x%X"), *Package->PackageName, hResult);
	}
}


void FGDKDLCHandler::AsyncMountPackage_GameThread( TSharedPtr<FPackageData> Package )
{
	check(ProcessingState == EProcessingState::MountingPackage);

	// if the package is already mounted, it means we've only reaquired the license
	if (Package->DLCHandle != nullptr && ensure(Package->MountState == EMountState::Mounted) )
	{
		ProcessingState = EProcessingState::Completed;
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
			UE_LOG(LogGDKDLC, Error, TEXT("Failed to mount DLC '%s' : 0x%X"), *Package->PackageName, hResult);
		}
	);

	if (FAILED(hResult))
	{
		Package->MountState = EMountState::NotMounted;
		ProcessingState = EProcessingState::Completed;
		UE_LOG(LogGDKDLC, Error, TEXT("Failed to start mounting mount DLC '%s' : 0x%X"), *Package->PackageName, hResult);
	}
}


void FGDKDLCHandler::CachePackageData_BackgroundThread( TSharedPtr<FPackageData> Package )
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
		UE_LOG(LogGDKDLC, Error, TEXT("Failed to get mount path for DLC '%s' : 0x%X"), *Package->PackageName, hResult);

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


void FGDKDLCHandler::MountPlugin_GameThread( TSharedPtr<FPackageData> Package )
{
	check(ProcessingState == EProcessingState::MountingPlugin);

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
				UE_LOG(LogGDKDLC, Log, TEXT("Successfully mounted %s"), *PakFileName);
			}
			else
			{
				UE_LOG(LogGDKDLC, Log, TEXT("Failed to mount %s"), *PakFileName);
			}
		}
	}

	// find & load the .uplugin (should only be one per DLC, as specified by "RunUAT ... -DLCName=<plugin>")
	TArray<FString> FoundPlugins;
	IPlatformFile::GetPlatformPhysical().FindFilesRecursively(FoundPlugins, *Package->MountPath, TEXT(".uplugin") );
	checkf(FoundPlugins.Num() != 0, TEXT("found %d plugins in %s - DLC should have 1!"), FoundPlugins.Num(), *Package->MountPath);
	const FString PluginFileName = FoundPlugins.Last();

	IPluginManager::Get().AddToPluginsList(PluginFileName);
	FString DLCName = FPaths::GetBaseFilename(PluginFileName);

	Package->DLCName = FName(DLCName);
	Package->DLCPlugin = IPluginManager::Get().FindPlugin(DLCName);
	checkf(Package->DLCPlugin.IsValid(), TEXT("failed to find DLC plugin %s"), *Package->DLCName.ToString());


	// ensure the plugin is mounted - will also load the shader code library if there is one
	IPluginManager::Get().MountNewlyCreatedPlugin(Package->DLCName.ToString());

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
			UE_LOG(LogGDKDLC, Error, TEXT("Failed to load plugin asset registry state %s"), *AssetRegistryFileName);
		}
	}

	// all done
	Package->MountState = EMountState::Mounted;
	ProcessingState = EProcessingState::Completed;
}


void FGDKDLCHandler::Complete_GameThread( TSharedPtr<FPackageData> Package )
{
	check(IsInGameThread());

	// signal callback, if any
	if (Package->OnMounted != nullptr)
	{
		bool bSuccess = (Package->MountState == EMountState::Mounted);
		Package->OnMounted(Package->DLCName, bSuccess);
		Package->OnMounted = nullptr;
	}

	// remove the current work item & check for more work next tick
	CurrentProcessingPackage.Reset();
	ProcessingState = EProcessingState::Idle;
}


void FGDKDLCHandler::LicenseLost_GameThread( TSharedPtr<FPackageData> Package )
{
	FPlatformUserId OldStoreUserId = Package->StoreUserId;

	// close the existing license
	if (Package->DLCLicense != nullptr)
	{
		XStoreUnregisterPackageLicenseLost( Package->DLCLicense, Package->PackageLicenseLostToken, true);
		XStoreCloseLicenseHandle(Package->DLCLicense);
		Package->DLCLicense = nullptr;
	}
	Package->LicenseState = ELicenseState::LicenseLost;
	Package->StoreUserId = PLATFORMUSERID_NONE;

	// signal that the license has been lost. it's up to the title whether they want to retry/unmount/terminate etc.
	OnDLCLicenseLost.Broadcast(Package->DLCName, OldStoreUserId);
}




void FGDKDLCHandler::UnmountDLCUnsafe( TSharedPtr<FPackageData> Package )
{
	FScopeLock Lock(&PackageDataLock);

	if (Package->DLCHandle != nullptr)
	{
		// attempt to unregister the plugin as much as possible
		FText FailureReason;
		if (Package->DLCPlugin->GetDescriptor().bExplicitlyLoaded && IPluginManager::Get().UnmountExplicitlyLoadedPlugin(Package->DLCName.ToString(), &FailureReason))
		{
			const FString PluginFileName = FPaths::Combine( Package->DLCPlugin->GetBaseDir(), Package->DLCName.ToString() + TEXT(".uplugin") );
			IPluginManager::Get().RemoveFromPluginsList( PluginFileName );
		}
		else
		{
			// not possible to properly unmount, so just simulate the results
			IPluginManager::Get().OnPluginUnmounted().Broadcast(*Package->DLCPlugin);
			FPackageName::UnRegisterMountPoint( Package->DLCPlugin->GetMountedAssetPath(), Package->DLCPlugin->GetContentDir() );
		}

		// unmount all pak files
		TArray<FString> PakFileNames;
		IPlatformFile::GetPlatformPhysical().FindFilesRecursively(PakFileNames, *Package->MountPath, TEXT(".pak") );
		for (const FString& PakFileName : PakFileNames)
		{
			if (IGDKPackageManifestModule::Get().IsPakFileInstalled(Package->DLCHandle, PakFileName))
			{
				bool bUnmounted = FCoreDelegates::OnUnmountPak.IsBound() ? FCoreDelegates::OnUnmountPak.Execute(PakFileName) : false;
				if (bUnmounted)
				{
					UE_LOG(LogGDKDLC, Log, TEXT("Successfully unmounted %s"), *PakFileName);
				}
				else
				{
					UE_LOG(LogGDKDLC, Log, TEXT("Failed to unmount %s"), *PakFileName);
				}
			}
		}

		// unmount the package
		XPackageCloseMountHandle(Package->DLCHandle);
		Package->DLCHandle = nullptr;

		Package->MountState = EMountState::Unmounted;
	}
}


void FGDKDLCHandler::AddToTicker()
{
	if (!TickHandle.IsValid())
	{
		FTSTicker& Ticker = FTSTicker::GetCoreTicker();

		// Register delegate for ticker callback
		FTickerDelegate TickDelegate = FTickerDelegate::CreateRaw(this, &FGDKDLCHandler::Tick);
		TickHandle = Ticker.AddTicker(TickDelegate, 0.1f);
	}
}

void FGDKDLCHandler::RemoveFromTicker()
{
	FTSTicker& Ticker = FTSTicker::GetCoreTicker();

	// Unregister ticker delegate
	if (TickHandle.IsValid())
	{
		Ticker.RemoveTicker(TickHandle);
		TickHandle.Reset();
	}
}



void FGDKDLCHandler::OnPackageLicenseLost(void* Context)
{
	TSharedPtr<FPackageData> Package = ((FPackageData::FContext*)Context)->Package.Pin();
	{
		FScopeLock Lock(&Package->Owner->PackageDataLock);
		Package->Owner->LostLicensePackages.AddUnique(Package);
		Package->Owner->AddToTicker();

		XStoreUnregisterPackageLicenseLost( Package->DLCLicense, Package->PackageLicenseLostToken, false);
	}
}



void FGDKDLCHandler::SetStoreUser( FPlatformUserId PlatformUserId )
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

bool FGDKDLCHandler::EnsureValidStoreContext()
{
	if (CurrentStoreUser.IsValid() && CurrentStoreContext == nullptr)
	{
		GDK_SCOPE_NOT_TIME_SENSITIVE(); // XStoreCreateContext is not safe to call on a time-sensitive thread

		HRESULT hResult = XStoreCreateContext(CurrentStoreUser, &CurrentStoreContext);
		if (FAILED(hResult))
		{
			UE_LOG(LogGDKDLC, Error, TEXT("Failed to create store context for user %s : 0x%X"), *LexToString(CurrentStoreUser), hResult);
			return false;
		}
	}

	return true;
}



FString FGDKDLCHandler::FindStoreId( FName DLCName )
{
	FScopeLock Lock(&PackageDataLock);

	// see if the name is known
	for (TSharedPtr<FPackageData> PackageData : AllPackages)
	{
		if (PackageData->DLCName == DLCName)
		{
			return UTF8_TO_TCHAR(PackageData->StoreId);
		}
	}

	// name is not known - maybe the package isn't mounted yet. Find the store id for the given DLC
	FString StoreId;

	TArray<FString> DLCPlugins;
	if (GConfig->GetArray(IGDKRuntimeModule::Get().GetConfigSectionName(), TEXT("DLCPlugins"), DLCPlugins, GEngineIni))
	{
		for (FString& DLCPlugin : DLCPlugins)
		{
			DLCPlugin.TrimStartAndEndInline();
			DLCPlugin.ReplaceInline(TEXT("("), TEXT(""));
			DLCPlugin.ReplaceInline(TEXT(")"), TEXT(""));
		
			FString DLCPluginName;
			if (FParse::Value(*DLCPlugin, TEXT("DLCName="), DLCPluginName) && DLCPluginName == DLCName)
			{
				FParse::Value(*DLCPlugin, TEXT("StoreId="), StoreId);
				break;
			}
		}
	}

	return StoreId;
}



TSharedPtr<FGDKDLCHandler::FPackageData> FGDKDLCHandler::FindDLC( FName DLCName )
{
	FScopeLock Lock(&PackageDataLock);

	// see if the name is known
	for (TSharedPtr<FPackageData> PackageData : AllPackages)
	{
		if (PackageData->DLCName == DLCName)
		{
			return PackageData;
		}
	}

	// find the package with the store id
	FString StoreId = FindStoreId(DLCName);
	if (!StoreId.IsEmpty())
	{
		for (TSharedPtr<FPackageData> PackageData : AllPackages)
		{
			if (PackageData->DLCName == StoreId)
			{
				PackageData->DLCName = DLCName; // store the real DLC name for next time
				return PackageData;
			}
		}
	}

	return nullptr;
}

bool FGDKDLCHandler::IsDLCAvailable( FName DLCName )
{
	TSharedPtr<FPackageData> Package = FindDLC(DLCName);
	return Package.IsValid();
}

bool FGDKDLCHandler::IsDLCLicenseValid( FName DLCName )
{
	TSharedPtr<FPackageData> Package = FindDLC(DLCName);
	return Package.IsValid() && (Package->LicenseState == ELicenseState::Licensed || Package->LicenseState == ELicenseState::Unlicensed_DevIgnore);
}

bool FGDKDLCHandler::IsDLCMounted( FName DLCName )
{
	TSharedPtr<FPackageData> Package = FindDLC(DLCName);
	return Package.IsValid() && (Package->MountState == EMountState::Mounted);

}
bool FGDKDLCHandler::MountDLC( FName DLCName, FGDKDLCMountedCallback OnMounted )
{
	TSharedPtr<FPackageData> Package = FindDLC(DLCName);
	if (!Package.IsValid())
	{
		return false;
	}

	Package->OnMounted = MoveTemp(OnMounted);
	AddToPendingPackages(Package);

	return true;
}


FString FGDKDLCHandler::GetDLCRoot( FName DLCName )
{
	TSharedPtr<FPackageData> Package = FindDLC(DLCName);
	if (ensure(Package.IsValid() && Package->MountState == EMountState::Mounted))
	{
		return Package->MountPath;
	}

	return FString();
}

TArray<FName> FGDKDLCHandler::GetAllDLCNames()
{
	FScopeLock Lock(&PackageDataLock);

	TArray<FName> DLCNames;
	for (TSharedPtr<FPackageData> Package : AllPackages)
	{
		DLCNames.Add(Package->DLCName);
	}

	return MoveTemp(DLCNames);
}



FGDKDLCHandler::FPackageData::FPackageData(FGDKDLCHandler* InOwner, const XPackageDetails& InDetails)
	: MountState(EMountState::NotMounted)
	, LicenseState(ELicenseState::Unlicensed)
	, Owner(InOwner)
	, bIsAgeRestricted(InDetails.ageRestricted)
	, DLCHandle(nullptr)
	, DLCLicense(nullptr)
	, StoreUserId(PLATFORMUSERID_NONE)
{
	FCStringAnsi::Strncpy(PackageIdentifier, InDetails.packageIdentifier, XPACKAGE_IDENTIFIER_MAX_LENGTH);
	FCStringAnsi::Strncpy(StoreId, InDetails.storeId, STORE_SKU_ID_SIZE);

	// set the name
	PackageName = UTF8_TO_TCHAR(InDetails.displayName);
	if (PackageName.IsEmpty())
	{
		PackageName = UTF8_TO_TCHAR(PackageIdentifier);
	}

	// set the default DLCName to the store id so it can be found even when the DLC isn't mounted
	DLCName = UTF8_TO_TCHAR(InDetails.storeId);
}



FGDKDLCHandler::FPackageData::~FPackageData()
{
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




void FGDKDLCHandler::DebugUninstallDLC( FName DLCName )
{
	GDK_SCOPE_NOT_TIME_SENSITIVE(); // (debug only) XPackageUninstallPackage is not safe to call on a time-sensitive thread

	for (int32 Idx = 0; Idx < AllPackages.Num(); Idx++)
	{
		TSharedPtr<FPackageData> Package = AllPackages[Idx];
		if (Package->DLCName == DLCName)
		{
			UnmountDLCUnsafe(Package);
			XPackageUninstallPackage(TCHAR_TO_UTF8(Package->PackageIdentifier));

			AllPackages.RemoveAt(Idx);
			break;
		}
	}
}

void FGDKDLCHandler::DebugUnmountDLC( FName DLCName )
{
	TSharedPtr<FGDKDLCHandler::FPackageData> Package = FindDLC(DLCName);
	if (Package.IsValid())
	{
		UnmountDLCUnsafe(Package);
	}
}

void FGDKDLCHandler::DebugDownloadDLC( FName DLCName )
{
	TSharedPtr<FGDKDLCHandler::FPackageData> Package = FindDLC(DLCName);
	if (Package.IsValid())
	{
		// if we know about the package, it's already downloaded
	}
	else
	{
		// find the package with the store id
		FString StoreId = FindStoreId(DLCName);
		if (!StoreId.IsEmpty())
		{
			// make sure there is a store context
			if (!EnsureValidStoreContext())
			{
				return;
			}

			// kick off the async 
			HRESULT hResult = AsyncGDKTask( 
				[this,StoreId]( XAsyncBlock* AsyncBlock )
				{
					char StoreIdAnsi[64];
					FCStringAnsi::Strncpy(StoreIdAnsi, TCHAR_TO_ANSI(*StoreId), UE_ARRAY_COUNT(StoreIdAnsi));

					const char* StoreIds[] =
					{
						StoreIdAnsi
					};

					return XStoreDownloadAndInstallPackagesAsync( CurrentStoreContext, StoreIds, 1, AsyncBlock );
				},
				[this,DLCName]( XAsyncBlock* AsyncBlock )
				{
					HRESULT hResult;

					uint32 NumPackages = 0;
					hResult = XStoreDownloadAndInstallPackagesResultCount( AsyncBlock, &NumPackages );
					if (FAILED(hResult))
					{
						UE_LOG(LogGDKDLC, Error, TEXT("failed to get installing packages count for %s : 0x%X"), *DLCName.ToString(), hResult );
						return;
					}

					auto PackageIdentifiers = new char[NumPackages][XPACKAGE_IDENTIFIER_MAX_LENGTH];
					hResult = XStoreDownloadAndInstallPackagesResult( AsyncBlock, NumPackages, &PackageIdentifiers[0] );
					if (FAILED(hResult))
					{
						delete[] PackageIdentifiers;
						UE_LOG(LogGDKDLC, Error, TEXT("failed to get installing packages identifiers for %s : 0x%X"), *DLCName.ToString(), hResult );
						return;
					}

					// the download was successfully started. we must have a valid license for this before we can mount it
					for (uint32 Index = 0; Index < NumPackages; Index++)
					{
						UE_LOG(LogGDKDLC, Log, TEXT("Downloading package %s for DLC %s"), UTF8_TO_TCHAR(PackageIdentifiers[Index]), *DLCName.ToString() );
					}
	
					delete[] PackageIdentifiers;
				}
			);
		}
	}
}

void FGDKDLCHandler::DebugDumpDLCState()
{
	UE_LOG( LogGDKDLC, Log, TEXT("DLC:") );
	UE_LOG( LogGDKDLC, Log, TEXT("Processing State: %s"), *LexToString(ProcessingState) );
	for (TSharedPtr<FPackageData> Package : AllPackages)
	{
		UE_LOG( LogGDKDLC, Log, TEXT("\t%-16s %-22s %-22s %s"), *Package->DLCName.ToString(), *LexToString(Package->MountState), *LexToString(Package->LicenseState), *Package->PackageName );
	}
}


void FGDKDLCHandler::DumpDLCFiles( FName DLCName )
{
	for (TSharedPtr<FPackageData> Package : AllPackages)
	{
		if (Package->DLCName == DLCName && Package->MountState == EMountState::Mounted)
		{
			UE_LOG(LogGDKDLC, Log, TEXT("All Files For DLC '%s' in Mount Point '%s'"), *DLCName.ToString(), *Package->MountPath);

			class FDumpFileVistor : public IPlatformFile::FDirectoryVisitor
			{
			public:
				virtual bool Visit(const TCHAR* FilenameOrDirectory, bool bIsDirectory)
				{
					UE_CLOG(!bIsDirectory, LogGDKDLC, Log, TEXT("%s"), FilenameOrDirectory);
					return true;
				}
			};
			FDumpFileVistor Visitor;
			IPlatformFile::GetPlatformPhysical().IterateDirectoryRecursively(*Package->MountPath, Visitor);
			break;
		}
	}
}


FString FGDKDLCHandler::Debug_GetStateDescription() const
{
	return FString::Printf( TEXT("GDK DLC.  Store User: %-3d %-16s   Processing State: %s"), CurrentStoreUserId.GetInternalId(), *IGDKRuntimeModule::Get().GetGamertag(CurrentStoreUser), *LexToString(ProcessingState) );

}

bool FGDKDLCHandler::Debug_GetPackageDescription( int PackageIndex, FString& OutDescription, FColor& OutColor ) const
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

	if (Package->MountState == EMountState::NotMounted || Package->MountState == EMountState::Unmounted)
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

	OutDescription = FString::Printf(TEXT(".......%-30s %-30s %-30s (%s)"), *Package->DLCName.ToString(), *LexToString(Package->MountState), *LexToString(Package->LicenseState), *Package->PackageName );
	return true;
}



FString LexToString( FGDKDLCHandler::EMountState MountState )
{
	switch (MountState)
	{
		case FGDKDLCHandler::EMountState::NotMounted:              return TEXT("NotMounted");
		case FGDKDLCHandler::EMountState::Mounted:                 return TEXT("Mounted");
		case FGDKDLCHandler::EMountState::Unmounted:               return TEXT("Unmounted");
		case FGDKDLCHandler::EMountState::Ignored_AgeRestricted:   return TEXT("Ignored(AgeRestricted)");
		default:                                                   return TEXT("Invalid");
	}
}

FString LexToString( FGDKDLCHandler::ELicenseState LicenseState )
{
	switch(LicenseState)
	{
		case FGDKDLCHandler::ELicenseState::Unlicensed:            return TEXT("Unlicensed");
		case FGDKDLCHandler::ELicenseState::Licensed:              return TEXT("Licensed");
		case FGDKDLCHandler::ELicenseState::LicenseLost:           return TEXT("LicenseLost");
		case FGDKDLCHandler::ELicenseState::Unlicensed_DevIgnore:  return TEXT("Unlicensed(Sideload)");
        default:                                                   return TEXT("Invalid");
	}
}

FString LexToString( FGDKDLCHandler::EProcessingState ProcessingState )
{
	switch(ProcessingState)
	{
        case FGDKDLCHandler::EProcessingState::Idle:               return TEXT("Idle");
		case FGDKDLCHandler::EProcessingState::QueryingLicense:    return TEXT("QueryingLicense");
		case FGDKDLCHandler::EProcessingState::AcquiringLicense:   return TEXT("AcquiringLicense");
		case FGDKDLCHandler::EProcessingState::MountingPackage:    return TEXT("MountingPackage");
		case FGDKDLCHandler::EProcessingState::CachingData:        return TEXT("CachingData");
		case FGDKDLCHandler::EProcessingState::MountingPlugin:     return TEXT("MountingPlugin");
        case FGDKDLCHandler::EProcessingState::Completed:          return TEXT("Completed");
		case FGDKDLCHandler::EProcessingState::Destroying:         return TEXT("Destroying");
        default:                                                   return TEXT("Invalid");
	}
}

#endif //WITH_GRDK
