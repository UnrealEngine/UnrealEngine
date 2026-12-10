// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetRegistryTagFixupCache.h"

#if WITH_EDITOR

#include "Misc/PackageName.h"
#include "Misc/ScopeRWLock.h"
#include "UObject/Class.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::AssetRegistry::Private
{

FTagFixupClassCache& FTagFixupClassCache::Get()
{
	static FTagFixupClassCache Instance;
	return Instance;
}

TSharedPtr<const FTagFixupClassData> FTagFixupClassCache::FindOrResolve(const FTopLevelAssetPath& AssetClassPath)
{
	// Only native classes can be resolved here
	TStringBuilder<256> PackageName;
	AssetClassPath.GetPackageName().AppendString(PackageName);
	if (!FPackageName::IsScriptPackage(PackageName.ToView()))
	{
		return nullptr;
	}

	// Cached entries include the upgraders registered for the class's ancestry, so they become stale once more upgraders are registered.
	// If more are registered while we resolve, resolve again rather than return data from an older generation.
	FTagUpgraderRegistry& UpgraderRegistry = FTagUpgraderRegistry::Get();
	for (;;)
	{
		const uint32 CurrentGeneration = UpgraderRegistry.GetRegistrationGeneration();
		{
			FReadScopeLock ReadLock(Lock);
			if (UpgraderRegistrationGeneration == CurrentGeneration)
			{
				if (const TSharedPtr<const FTagFixupClassData>* Existing = DataByClassPath.Find(AssetClassPath))
				{
					return *Existing;
				}
			}
		}

		TSharedPtr<FTagFixupClassData> NewData = MakeShared<FTagFixupClassData>();
		{
			FGCScopeGuard GCScope; // Necessary for FindObject
			UClass* Class = FindObject<UClass>(AssetClassPath, EFindObjectFlags::ExactClass);
			// A native class has its default object created after it has been constructed and linked, after which its
			// reflection data does not change. Until then (e.g. its module is still being loaded), so don't read it.
			if (!Class || !Class->HasAnyClassFlags(CLASS_Native) || !Class->GetDefaultObject(false /* bCreateIfNeeded */))
			{
				return nullptr;
			}

			// Sparse class data can only be created on the game thread. A class whose sparse class data does
			// not exist yet is left unresolved so its assets can take the game thread upgrade path.
			if (!TryGetSearchablePropertyTagFixups(Class, IsInGameThread(), NewData->PropertyFixups))
			{
				return nullptr;
			}

			// Gather the upgraders across the native ancestry, matching FAssetRegistryImpl::ResolveTagFixupClass
			for (UClass* AncestorClass = Class; AncestorClass && AncestorClass != UObject::StaticClass();
				AncestorClass = AncestorClass->GetSuperClass())
			{
				UpgraderRegistry.FindForClass(AncestorClass->GetClassPathName(), NewData->ClassUpgraders);
			}
		}

		FWriteScopeLock WriteLock(Lock);
		if (UpgraderRegistry.GetRegistrationGeneration() != CurrentGeneration)
		{
			// Upgraders were registered since we took CurrentGeneration and may be missing from NewData. Try again
			continue;
		}
		if (UpgraderRegistrationGeneration != CurrentGeneration)
		{
			// The cached entries were resolved against an older generation (generations only increase)
			DataByClassPath.Reset();
			UpgraderRegistrationGeneration = CurrentGeneration;
		}
		TSharedPtr<const FTagFixupClassData>& Existing = DataByClassPath.FindOrAdd(AssetClassPath);
		if (!Existing)
		{
			Existing = MoveTemp(NewData);
		}
		return Existing;
	}
}

} // namespace UE::AssetRegistry::Private

#endif // WITH_EDITOR
