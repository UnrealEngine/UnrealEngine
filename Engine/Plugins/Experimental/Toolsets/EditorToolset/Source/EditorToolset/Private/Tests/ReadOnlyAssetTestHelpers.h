// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetRegistryModule.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorAssetLibrary.h"
#include "IAssetTools.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "UObject/Object.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::EditorToolset::Testing
{
	/**
	 * Makes a scratch folder under the project root read-only for its lifetime. Test sandboxes are always
	 * writable, so read-only cases create their assets here. Assets stay in memory and are discarded on destruction.
	 */
	class FScopedReadOnlyAssetFolder
	{
	public:
		FScopedReadOnlyAssetFolder()
			: Folder(FString::Printf(TEXT("/%s/EditorToolsetReadOnlyTest_%s"),
				*UEditorAssetLibrary::GetProjectRootAssetDirectory(),
				*FGuid::NewGuid().ToString(EGuidFormats::Digits)))
			, Owner(*Folder)
		{
			IAssetTools::Get().GetWritableFolderPermissionList()->AddDenyListItem(Owner, Folder);
		}

		~FScopedReadOnlyAssetFolder()
		{
			IAssetTools::Get().GetWritableFolderPermissionList()->UnregisterOwner(Owner);
			for (const TWeakObjectPtr<UObject>& WeakAsset : Assets)
			{
				if (UObject* Asset = WeakAsset.Get())
				{
					FAssetRegistryModule::AssetDeleted(Asset);
					Asset->ClearFlags(RF_Public | RF_Standalone);
					Asset->MarkAsGarbage();
					Asset->GetPackage()->MarkAsGarbage();
				}
			}
			FAssetRegistryModule::GetRegistry().RemovePath(Folder);
		}

		FScopedReadOnlyAssetFolder(const FScopedReadOnlyAssetFolder&) = delete;
		FScopedReadOnlyAssetFolder& operator=(const FScopedReadOnlyAssetFolder&) = delete;

		template <typename T>
		T* CreateAsset(const TCHAR* Name)
		{
			UPackage* Package = CreatePackage(*(Folder / Name));
			T* Asset = NewObject<T>(Package, Name, RF_Public | RF_Standalone | RF_Transactional);
			FAssetRegistryModule::AssetCreated(Asset);
			Assets.Add(Asset);
			return Asset;
		}

		/** Copies Source (e.g. an asset built in a writable sandbox) into the read-only folder. */
		template <typename T>
		T* Duplicate(const T* Source, const TCHAR* Name)
		{
			UPackage* Package = CreatePackage(*(Folder / Name));
			T* Asset = DuplicateObject<T>(Source, Package, Name);
			Asset->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
			FAssetRegistryModule::AssetCreated(Asset);
			Assets.Add(Asset);
			return Asset;
		}

	private:
		const FString Folder;
		const FName Owner;
		TArray<TWeakObjectPtr<UObject>> Assets;
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
