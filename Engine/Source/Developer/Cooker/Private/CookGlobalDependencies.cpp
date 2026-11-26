// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cooker/CookGlobalDependencies.h"

#include "Cooker/CookTypes.h"
#include "CookOnTheSide/CookLog.h"
#include "CookOnTheSide/CookOnTheFlyServer.h"
#include "CoreGlobals.h"
#include "Hash/Blake3.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Guid.h"
#include "Serialization/UnversionedPropertySerializationInternal.h"
#include "UObject/CoreRedirects.h"

namespace UE::Cook
{
	// This hash is calculated per platform from different settings and guids
	static TMap<const ITargetPlatform*, FBlake3Hash> GlobalHash;

	void CalculateGlobalDependenciesHash(const ITargetPlatform* Platform, ERequiredReachability RequiredReachability,
		bool bUnversioned, bool bEnableLogging)
	{
		UE::ConfigAccessTracking::FIgnoreScope Ignore;

		FBlake3 Hasher;

		UE_CLOGF(bEnableLogging, LogCook, Display, "CalculateGlobalDependenciesHash(%ls):", *Platform->PlatformName());

		{
			Hasher.Update(&CookIncrementalVersion, sizeof(CookIncrementalVersion));
			UE_CLOGF(bEnableLogging, LogCook, Display, "\tFGuid CookIncrementalVersion = %ls", *WriteToString<64>(CookIncrementalVersion));
		}

		{
			Hasher.Update(&ProjectCookIncrementalVersion, sizeof(ProjectCookIncrementalVersion));
			UE_CLOGF(bEnableLogging, LogCook, Display, "\t[Editor]:CookSettings.ProjectCookIncrementalVersion = %ls", *WriteToString<64>(ProjectCookIncrementalVersion));
		}

		{
			bool bValue = false;
			GConfig->GetBool(TEXT("Core.System"), TEXT("CanStripEditorOnlyExportsAndImports"), bValue, GEngineIni);
			Hasher.Update(&bValue, sizeof(bValue));
			UE_CLOGF(bEnableLogging, LogCook, Display, "\t[Engine]:Core.System.CanStripEditorOnlyExportsAndImports = %ls", bValue ? TEXT("True") : TEXT("False"));
		}

		// Defaults and platform conditions must match UE::SavePackageUtilities::CanStripUncookableSoftObjectPaths
		if (!Platform->AllowsEditorObjects() && !Platform->IsClientOnly())
		{
			bool bValue = true;
			GConfig->GetBool(TEXT("CookSettings"), TEXT("bStripUncookableSoftObjectPathsOnServer"), bValue, GEditorIni);
			Hasher.Update(&bValue, sizeof(bValue));
			UE_CLOGF(bEnableLogging, LogCook, Display, "\t[Editor]:CookSettings.bStripUncookableSoftObjectPathsOnServer = %ls", bValue ? TEXT("True") : TEXT("False"));
		}

		if (!Platform->AllowsEditorObjects() && !Platform->IsServerOnly())
		{
			bool bValue = true;
			GConfig->GetBool(TEXT("CookSettings"), TEXT("bStripUncookableSoftObjectPathsOnClient"), bValue, GEditorIni);
			Hasher.Update(&bValue, sizeof(bValue));
			UE_CLOGF(bEnableLogging, LogCook, Display, "\t[Editor]:CookSettings.bStripUncookableSoftObjectPathsOnClient = %ls", bValue ? TEXT("True") : TEXT("False"));
		}

		{
			bool bCanUseUnversionedPropertySerialization = CanUseUnversionedPropertySerialization(Platform);
			Hasher.Update(&bCanUseUnversionedPropertySerialization, sizeof(bCanUseUnversionedPropertySerialization));
			UE_CLOGF(bEnableLogging, LogCook, Display, "\tCanUseUnversionedPropertySerialization = %ls", bCanUseUnversionedPropertySerialization ? TEXT("True") : TEXT("False"));
		}

		{
			TArray<FString> AssetList;
			GConfig->GetArray(TEXT("CookSettings"), TEXT("AutomaticOptionalInclusionAssetType"), AssetList, GEditorIni);
			for (const FString& AssetType : AssetList)
			{
				Hasher.Update(*AssetType, AssetType.NumBytesWithoutNull());
			}
			UE_CLOGF(bEnableLogging, LogCook, Display, "\t[Editor]:CookSettings.AutomaticOptionalInclusionAssetType = %ls", *FString::Join(AssetList, TEXT(", ")));
		}

		{
			// FEditorBulkData reads this only on load-order-dependent BulkData ID collisions, so it is a global input.
			// Hashed only when non-default, so the default keeps existing incremental cooks valid.
			bool bSuppressWarning = true;
			GConfig->GetBool(TEXT("CookSettings"), TEXT("BulkDataRegistrySuppressDuplicateWarning"), bSuppressWarning, GEditorIni);
			if (!bSuppressWarning)
			{
				Hasher.Update(&bSuppressWarning, sizeof(bSuppressWarning));
			}
			UE_CLOGF(bEnableLogging, LogCook, Display, "\t[Editor]:CookSettings.BulkDataRegistrySuppressDuplicateWarning = %ls", bSuppressWarning ? TEXT("True") : TEXT("False"));
		}

		{
			// The metadata a package commits in FPackageArtifacts::GetRuntimeDependencies depends on this setting
			Hasher.Update(&RequiredReachability, sizeof(RequiredReachability));
			UE_CLOGF(bEnableLogging, LogCook, Display, "\tRequiredReachability = %ls", LexToString(RequiredReachability));
		}

		{
			Hasher.Update(&bUnversioned, sizeof(bUnversioned));
			UE_CLOGF(bEnableLogging, LogCook, Display, "\tIsCookFlagSet(ECookInitializationFlags::Unversioned) = %ls", bUnversioned ? TEXT("True") : TEXT("False"));
		}

		{
			FBlake3 GlobalRedirectHasher;
			FCoreRedirects::AppendHashOfGlobalRedirects(GlobalRedirectHasher);

			FBlake3Hash GlobalRedirectHash = GlobalRedirectHasher.Finalize();
			Hasher.Update(&GlobalRedirectHash, sizeof(GlobalRedirectHash));

			FString GlobalRedirectHashString = LexToString(GlobalRedirectHash);
			UE_CLOGF(bEnableLogging, LogCook, Display, "\tFCoreRedirects::AppendHashOfGlobalRedirects = %ls", *GlobalRedirectHashString);
		}

		FBlake3Hash Hash = Hasher.Finalize();
		UE_CLOGF(bEnableLogging, LogCook, Display, "\tGlobalDependenciesHash(%ls) = %ls", *Platform->PlatformName(), *LexToString(Hash));
		GlobalHash.Add(Platform, Hash);
	}

	FBlake3Hash GetGlobalDependenciesHash(const ITargetPlatform* Platform)
	{
		FBlake3Hash* Hash = GlobalHash.Find(Platform);
		if (!Hash)
		{
			UE_LOGF(LogCook, Error, "CalculateGlobalDependenciesHash was not called for platform %ls", *Platform->PlatformName());
			return FBlake3Hash();
		}

		return *Hash;
	}
}
