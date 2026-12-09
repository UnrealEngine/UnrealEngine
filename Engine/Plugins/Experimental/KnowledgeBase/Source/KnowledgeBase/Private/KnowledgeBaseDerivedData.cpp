// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "KnowledgeBaseDerivedData.h"

#include "Algo/Sort.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "CoreGlobals.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataValue.h"
#include "HAL/IConsoleManager.h"
#include "Hash/Blake3.h"
#include "IO/IoHash.h"
#include "KnowledgeBaseLog.h"
#include "Memory/SharedBuffer.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeRWLock.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"

namespace UE::KnowledgeBase
{
	namespace DerivedDataPrivate
	{
		// The Derived Data Cache cannot delete by bucket, so clearing replaces a salt every key carries; old values become
		// unreachable and age out. Kept in the user's settings so a clear survives a restart.
		const TCHAR* const SaltSection = TEXT("KnowledgeBase.DerivedData");
		const TCHAR* const SaltKey = TEXT("Salt");

		FRWLock SaltLock;
		TOptional<FGuid> Salt;

		FGuid GetSalt()
		{
			{
				FReadScopeLock ReadLock(SaltLock);
				if (Salt.IsSet())
				{
					return Salt.GetValue();
				}
			}
			FWriteScopeLock WriteLock(SaltLock);
			if (!Salt.IsSet())
			{
				FString SaltText;
				FGuid Loaded;
				if (GConfig && GConfig->GetString(SaltSection, SaltKey, SaltText, GEditorPerProjectIni))
				{
					FGuid::Parse(SaltText, Loaded);
				}
				Salt = Loaded;
			}
			return Salt.GetValue();
		}

		void ClearDerivedData()
		{
			const FGuid NewSalt = FGuid::NewGuid();
			{
				FWriteScopeLock WriteLock(SaltLock);
				Salt = NewSalt;
			}
			if (GConfig)
			{
				GConfig->SetString(SaltSection, SaltKey, *NewSalt.ToString(), GEditorPerProjectIni);
				GConfig->Flush(false, GEditorPerProjectIni);
			}
			UE_LOGF(LogKnowledgeBase, Display, "Knowledge base derived data cleared; every entry derives again on its next read.");
		}

		FAutoConsoleCommand ClearDerivedDataCommand(
			TEXT("KnowledgeBase.ClearDerivedData"),
			TEXT("Forgets every cached knowledge base entry derived from an asset, so each derives again on its next read."),
			FConsoleCommandDelegate::CreateStatic(&ClearDerivedData));

		/** False for a content package the registry has no saved hash for, which no key can stand for. */
		[[nodiscard]] bool HashPackage(FBlake3& InOutHasher, const IAssetRegistry& InAssetRegistry, FName InPackageName)
		{
			const FString Name = InPackageName.ToString();
			InOutHasher.Update(*Name, Name.Len() * sizeof(TCHAR));
			if (const TOptional<FAssetPackageData> PackageData = InAssetRegistry.GetAssetPackageDataCopy(InPackageName))
			{
				const FIoHash SavedHash = PackageData->GetPackageSavedHash();
				InOutHasher.Update(&SavedHash, sizeof(SavedHash));
				return !SavedHash.IsZero();
			}
			// Script packages have no package data; their name stands for them, and a code change is a version bump.
			return FPackageName::IsScriptPackage(Name);
		}

		/** Unset when the asset has no saved state a key could stand for. */
		TOptional<FIoHash> MakeKeyHash(const FSoftObjectPath& InAssetPath, const FGuid& InVersion)
		{
			// FindObjectFast below must not race garbage collection, so a read off the game thread derives uncached.
			const IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
			const FName PackageName = InAssetPath.GetLongPackageFName();
			if (!IsInGameThread() || !AssetRegistry || PackageName.IsNone())
			{
				return {};
			}
			if (const UPackage* Package = FindObjectFast<UPackage>(nullptr, PackageName); Package && Package->IsDirty())
			{
				return {};
			}
			const TOptional<FAssetPackageData> PackageData = AssetRegistry->GetAssetPackageDataCopy(PackageName);
			if (!PackageData || PackageData->GetPackageSavedHash().IsZero())
			{
				return {};
			}

			FBlake3 Hasher;
			const FGuid KeySalt = GetSalt();
			Hasher.Update(&KeySalt, sizeof(KeySalt));
			Hasher.Update(&InVersion, sizeof(InVersion));
			const FString Path = InAssetPath.ToString();
			Hasher.Update(*Path, Path.Len() * sizeof(TCHAR));
			if (!HashPackage(Hasher, *AssetRegistry, PackageName))
			{
				return {};
			}

			// False where the registry holds no dependency node, which says nothing about the package having none.
			TArray<FName> Dependencies;
			if (!AssetRegistry->GetDependencies(PackageName, Dependencies, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Hard))
			{
				return {};
			}
			Algo::Sort(Dependencies, FNameLexicalLess());
			for (const FName Dependency : Dependencies)
			{
				// A dependency's key part is its saved hash, which an unsaved edit does not move.
				if (const UPackage* DependencyPackage = FindObjectFast<UPackage>(nullptr, Dependency); DependencyPackage && DependencyPackage->IsDirty())
				{
					return {};
				}
				if (!HashPackage(Hasher, *AssetRegistry, Dependency))
				{
					return {};
				}
			}
			return FIoHash(Hasher.Finalize());
		}
	}

	TOptional<FString> GetOrDeriveAssetText(const FSoftObjectPath& InAssetPath, FStringView InBucket, const FGuid& InVersion,
		TFunctionRef<TOptional<FString>(bool& bOutStore)> InDerive)
	{
		using namespace UE::DerivedData;

		bool bStore = true;
		const TOptional<FIoHash> KeyHash = DerivedDataPrivate::MakeKeyHash(InAssetPath, InVersion);
		if (!KeyHash.IsSet())
		{
			return InDerive(bStore);
		}

		const FCacheKey Key{ FCacheBucket(InBucket), KeyHash.GetValue() };
		const FSharedString RequestName(InAssetPath.ToString());

		TOptional<FString> Cached;
		{
			FRequestOwner Owner(EPriority::Blocking);
			GetCache().GetValue({ FCacheGetValueRequest{ RequestName, Key } }, Owner, [&Cached](FCacheGetValueResponse&& Response)
			{
				if (Response.Status == EStatus::Ok)
				{
					// A payload that fails to decompress is a miss, so the text is derived again.
					const FSharedBuffer Data = Response.Value.GetData().Decompress();
					if (Data.GetSize() != Response.Value.GetRawSize())
					{
						return;
					}
					Cached.Emplace(FString::ConstructFromPtrSize(static_cast<const UTF8CHAR*>(Data.GetData()), static_cast<int32>(Data.GetSize())));
				}
			});
			Owner.Wait();
		}
		if (Cached.IsSet())
		{
			return Cached;
		}

		TOptional<FString> Derived = InDerive(bStore);
		if (Derived.IsSet() && bStore)
		{
			const FTCHARToUTF8 Utf8(*Derived.GetValue());
			FRequestOwner Owner(EPriority::Blocking);
			GetCache().PutValue({ FCachePutValueRequest{ RequestName, Key, FValue::Compress(FSharedBuffer::Clone(Utf8.Get(), Utf8.Length())) } }, Owner);
			Owner.Wait();
		}
		return Derived;
	}
}
