// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GDKRuntimeModule.h"
#if WITH_GRDK
#include "GDKDLCSupportModule.h"
#include "GDKTaskQueueHelpers.h"
#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "Math/Color.h"

#include "Microsoft/AllowMicrosoftPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include <XPackage.h>
#include <XStore.h>
#include <atomic>
THIRD_PARTY_INCLUDES_END
#include "Microsoft/HideMicrosoftPlatformTypes.h"

DECLARE_LOG_CATEGORY_EXTERN(LogGDKDLC, Log, All);

class FGDKDLCHandler
{
public:
	FGDKDLCHandler();
	~FGDKDLCHandler();

	// main public API support
	bool IsDLCAvailable( FName DLCName );
	bool IsDLCMounted( FName DLCName );
	bool IsDLCLicenseValid( FName DLCName );
	bool MountDLC( FName DLCName, FGDKDLCMountedCallback OnMounted = nullptr );
	FString GetDLCRoot( FName DLCName );
	TArray<FName> GetAllDLCNames();
	void SetStoreUser( FPlatformUserId PlatformUserId );

	FGDKDLCLicenseLostDelegate OnDLCLicenseLost;


	// console command support
	void DebugDumpDLCState();
	void DebugUnmountDLC( FName DLCName );
	void DebugUninstallDLC( FName DLCName );
	void DebugDownloadDLC( FName DLCName );
	void DumpDLCFiles( FName DLCName );

	// support for debug rendering
	FString Debug_GetStateDescription() const;
	bool Debug_GetPackageDescription( int PackageIndex, FString& OutDescription, FColor& OutColor ) const;

private:
	enum class EMountState : uint8
	{
		NotMounted,
		Mounted,
		Unmounted,
		Ignored_AgeRestricted,
	};
	enum class ELicenseState : uint8
	{
		Unlicensed,
		Licensed,
		LicenseLost,
		Unlicensed_DevIgnore,
	};

	struct FPackageData
	{
		FPackageData(FGDKDLCHandler* InOwner, const XPackageDetails& InDetails);
		~FPackageData();

		char                        PackageIdentifier[XPACKAGE_IDENTIFIER_MAX_LENGTH];
		char                        StoreId[STORE_SKU_ID_SIZE];
		std::atomic<EMountState>    MountState;
		std::atomic<ELicenseState>  LicenseState;
		FString                     PackageName;
		FString                     MountPath;
		FGDKDLCHandler*             Owner;
		bool                        bIsAgeRestricted;
		FName                       DLCName;
		XPackageMountHandle         DLCHandle;
		XStoreLicenseHandle         DLCLicense;
		XTaskQueueRegistrationToken PackageLicenseLostToken;
		FPlatformUserId             StoreUserId;
		TSharedPtr<class IPlugin>   DLCPlugin;
		FGDKDLCMountedCallback      OnMounted;

		// context used for GDK callbacks that only accept void*
		struct FContext
		{
			TWeakPtr<FPackageData> Package;
		};
		FContext Context;
	};
	TArray<TSharedPtr<FPackageData>> AllPackages;
	mutable FCriticalSection         PackageDataLock;
	XTaskQueueRegistrationToken      PackageInstalledToken;

	void AsyncInitDLC(const XPackageDetails& Details, bool bMount);
	TSharedPtr<FPackageData> FindDLC( FName DLCName );

	// DLC processing
	enum class EProcessingState : uint8
	{
		Idle,
		QueryingLicense,
		AcquiringLicense,
		MountingPackage,
		CachingData,
		MountingPlugin,
		Completed,
		Destroying,
	};
	std::atomic<EProcessingState>    ProcessingState = EProcessingState::Idle;
	TArray<TSharedPtr<FPackageData>> PendingPackages;
	TArray<TSharedPtr<FPackageData>> LostLicensePackages;
	TSharedPtr<FPackageData>         CurrentProcessingPackage;
	FGDKAsyncTaskMonitor             CurrentProcessingAsyncTask;

	void AddToPendingPackages( TSharedPtr<FPackageData> Package );
	void InitializePackage_GameThread( TSharedPtr<FPackageData> Package );
	void AsyncQueryLicense_GameThread( TSharedPtr<FPackageData> Package );
	void AsyncAcquireLicense_GameThread( TSharedPtr<FPackageData> Package );
	void AsyncMountPackage_GameThread( TSharedPtr<FPackageData> Package );
	void CachePackageData_BackgroundThread( TSharedPtr<FPackageData> Package );
	void MountPlugin_GameThread( TSharedPtr<FPackageData> Package );
	void Complete_GameThread( TSharedPtr<FPackageData> Package );
	void LicenseLost_GameThread( TSharedPtr<FPackageData> Package );
	void UnmountDLCUnsafe( TSharedPtr<FPackageData> Package );

	// store
	XStoreContextHandle CurrentStoreContext;
	FGDKUserHandle      CurrentStoreUser;
	FPlatformUserId     CurrentStoreUserId;
	bool EnsureValidStoreContext();
	FString FindStoreId( FName DLCName );
	static void OnPackageLicenseLost(void* Context);

	// ticker
	FTSTicker::FDelegateHandle TickHandle;
	void AddToTicker();
	void RemoveFromTicker();
	bool Tick( float DeltaSeconds );

	// internal LexToString
	friend FString LexToString( EMountState MountState );
	friend FString LexToString( ELicenseState LicenseState );
	friend FString LexToString( EProcessingState ProcessingState );
};

#endif //WITH_GRDK
