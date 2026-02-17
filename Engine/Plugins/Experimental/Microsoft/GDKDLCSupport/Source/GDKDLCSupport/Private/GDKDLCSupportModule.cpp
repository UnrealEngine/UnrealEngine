// Copyright Epic Games, Inc. All Rights Reserved.

#include "GDKDLCSupportModule.h"
#include "GDKDLCHandler.h"
#include "GDKRuntimeModule.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#if WITH_GRDK
#include "Templates/UniquePtr.h"
#include "HAL/IConsoleManager.h"
#include "Engine/Engine.h"
#endif

class FGDKDLCSupportModule : public IGDKDLCSupportModule
{
public:

#if WITH_GRDK
	virtual void StartupModule() override
	{
	}

	virtual void ShutdownModule() override
	{
		SetOnScreenDebugRender(false);
		DLCHandler.Reset();
	}

	void SetOnScreenDebugRender( bool bEnable )
	{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
		bool bIsEnabled = (DebugDrawTickHandle.IsValid());
		if (bIsEnabled != bEnable)
		{
			if (bEnable)
			{
				EnsureInitialized();
				DebugDrawTickHandle = FTSTicker::GetCoreTicker().AddTicker( TEXT("DLCDebugDraw"), 0.0f, [this](float) { AddDebugMessages(); return true; });
			}
			else
			{
				FTSTicker::GetCoreTicker().RemoveTicker(DebugDrawTickHandle);
				DebugDrawTickHandle.Reset();
			}
		}
#endif
	}


	// IGDKDLCSupportModule implementation

	virtual bool IsDLCAvailable( FName DLCName ) const override
	{
		EnsureInitialized();
		return DLCHandler->IsDLCAvailable(DLCName);
	}

	virtual bool IsDLCLicenseValid( FName DLCName ) const override
	{
		EnsureInitialized();
		return DLCHandler->IsDLCLicenseValid( DLCName );
	}

	virtual bool IsDLCMounted( FName DLCName ) const override
	{
		EnsureInitialized();
		return DLCHandler->IsDLCMounted(DLCName);
	}

	virtual bool MountDLC( FName DLCName, FGDKDLCMountedCallback OnMounted ) const override
	{
		EnsureInitialized();
		return DLCHandler->MountDLC( DLCName, MoveTemp(OnMounted) );
	}

	virtual FString GetDLCRoot( FName DLCName ) const override
	{
		EnsureInitialized();
		return DLCHandler->GetDLCRoot(DLCName);
	}

	virtual TArray<FName> GetAllDLCNames() const override
	{
		EnsureInitialized();
		return DLCHandler->GetAllDLCNames();
	}

	virtual void SetStoreUserForDLC( FPlatformUserId PlatformUserId ) const override
	{
		EnsureInitialized();
		DLCHandler->SetStoreUser(PlatformUserId);
	}

	virtual FGDKDLCLicenseLostDelegate& OnDLCLicenseLost() const override
	{
		EnsureInitialized();
		return DLCHandler->OnDLCLicenseLost;
	}

	mutable TUniquePtr<FGDKDLCHandler> DLCHandler;

private:

	void EnsureInitialized() const
	{
		// only create GDK DLC handler if the GDK runtime is available
		if (!DLCHandler.IsValid() && IGDKRuntimeModule::Get().IsAvailable())
		{
			DLCHandler.Reset(new FGDKDLCHandler());
		}
	}


#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	FTSTicker::FDelegateHandle DebugDrawTickHandle;
	void AddDebugMessages()
	{
		GEngine->AddOnScreenDebugMessage(INDEX_NONE, 0.0f, FColor::White, DLCHandler->Debug_GetStateDescription(), false);

		int PackageIndex = 0;
		FString PackageDescription;
		FColor PackageColor;
		while (DLCHandler->Debug_GetPackageDescription(PackageIndex++, PackageDescription, PackageColor) )
		{
			GEngine->AddOnScreenDebugMessage(INDEX_NONE, 0.0f, PackageColor, PackageDescription, false);
		}
	}
#endif

#endif //WITH_GRDK
};





#if WITH_GRDK
static FAutoConsoleCommand CVarGDKMountDLC(
	TEXT("GDK.DLC.Mount"),
	TEXT("[DLCName] Mount the given DLC"),
	FConsoleCommandWithArgsDelegate::CreateLambda( [](const TArray<FString>& Args )
	{
		FGDKDLCSupportModule* Module = FModuleManager::GetModulePtr<FGDKDLCSupportModule>("GDKDLCSupport");
		if (Module != nullptr && Module->DLCHandler.IsValid() && Args.Num() > 0)
		{
			Module->DLCHandler->MountDLC( FName(Args[0]), [](FName Name, bool bSuccess) { UE_LOG(LogTemp,Log,TEXT("DLC Mount: %s : %s"), *Name.ToString(), bSuccess?TEXT("success"):TEXT("fail") ); } );
		}
	})
);


static FAutoConsoleCommand CVarGDKDownloadDLC(
	TEXT("GDK.DLC.DebugDownload"),
	TEXT("[DLCName] Download the given DLC (debug only - unsafe)"),
	FConsoleCommandWithArgsDelegate::CreateLambda( [](const TArray<FString>& Args )
	{
		FGDKDLCSupportModule* Module = FModuleManager::GetModulePtr<FGDKDLCSupportModule>("GDKDLCSupport");
		if (Module != nullptr && Module->DLCHandler.IsValid() && Args.Num() > 0)
		{
			Module->DLCHandler->DebugDownloadDLC( FName(Args[0]) );
		}
	})
);


static FAutoConsoleCommand CVarGDKUninstallDLC(
	TEXT("GDK.DLC.DebugUninstall"),
	TEXT("[DLCName] Uninstall the given DLC (debug only - unsafe)"),
	FConsoleCommandWithArgsDelegate::CreateLambda( [](const TArray<FString>& Args )
	{
		FGDKDLCSupportModule* Module = FModuleManager::GetModulePtr<FGDKDLCSupportModule>("GDKDLCSupport");
		if (Module != nullptr && Module->DLCHandler.IsValid() && Args.Num() > 0)
		{
			Module->DLCHandler->DebugUninstallDLC( FName(Args[0]) );
		}
	})
);

static FAutoConsoleCommand CVarGDKUnmountDLC(
	TEXT("GDK.DLC.DebugUnmount"),
	TEXT("[DLCName] Unmount the given DLC (debug only - unsafe)"),
	FConsoleCommandWithArgsDelegate::CreateLambda( [](const TArray<FString>& Args )
	{
		FGDKDLCSupportModule* Module = FModuleManager::GetModulePtr<FGDKDLCSupportModule>("GDKDLCSupport");
		if (Module != nullptr && Module->DLCHandler.IsValid() && Args.Num() > 0)
		{
			Module->DLCHandler->DebugUnmountDLC( FName(Args[0]) );
		}
	})
);


static FAutoConsoleCommand CVarGDKDumpDLCFiles(
	TEXT("GDK.DLC.Dir"),
	TEXT("[DLCName] Enumerates all files in the given DLC"),
	FConsoleCommandWithArgsDelegate::CreateLambda( [](const TArray<FString>& Args )
	{
		FGDKDLCSupportModule* Module = FModuleManager::GetModulePtr<FGDKDLCSupportModule>("GDKDLCSupport");
		if (Module != nullptr && Module->DLCHandler.IsValid() && Args.Num() > 0)
		{
			Module->DLCHandler->DumpDLCFiles( FName(Args[0]) );
		}
	})
);


static FAutoConsoleCommand CVarGDKDumpDLC(
	TEXT("GDK.DLC.DumpState"),
	TEXT("Dumps the state of the DLC"),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		FGDKDLCSupportModule* Module = FModuleManager::GetModulePtr<FGDKDLCSupportModule>("GDKDLCSupport");
		if (Module != nullptr && Module->DLCHandler.IsValid())
		{
			Module->DLCHandler->DebugDumpDLCState();
		}
	})
);


#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
static FAutoConsoleCommand CVarGDKDLCShow(
	TEXT("GDK.DLC.DebugShow"),
	TEXT("Show or hide the on-screen debugging"),
	FConsoleCommandWithArgsDelegate::CreateLambda( [](const TArray<FString>& Args )
	{
		FGDKDLCSupportModule* Module = FModuleManager::GetModulePtr<FGDKDLCSupportModule>("GDKDLCSupport");
		if (Module != nullptr && Module->DLCHandler.IsValid())
		{
			bool bShow = (Args.Num() == 0) || (FCString::Atoi(*Args[0]) != 0);
			Module->SetOnScreenDebugRender(bShow);
		}
	})
);
#endif


static FAutoConsoleCommand CVarGDKDLCSetStoreUser(
	TEXT("GDK.DLC.SetStoreUser"),
	TEXT("[PlatformUserId] Change the store user for DLC licensing"),
	FConsoleCommandWithArgsDelegate::CreateLambda( [](const TArray<FString>& Args )
	{
		FGDKDLCSupportModule* Module = FModuleManager::GetModulePtr<FGDKDLCSupportModule>("GDKDLCSupport");
		if (Module != nullptr && Module->DLCHandler.IsValid())
		{
			Module->DLCHandler->SetStoreUser( FPlatformUserId::CreateFromInternalId( FCString::Atoi(*Args[0]) ));
		}
	})
);


#endif //WITH_GRDK



IMPLEMENT_MODULE(FGDKDLCSupportModule, GDKDLCSupport);
