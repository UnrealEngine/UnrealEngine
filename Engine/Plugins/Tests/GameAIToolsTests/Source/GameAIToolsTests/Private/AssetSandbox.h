// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetToolsModule.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTreeFactory.h"
#include "IAssetTools.h"
#include "Modules/ModuleManager.h"
#include "ScopedFolderDeny.h"
#include "Templates/Casts.h"
#include "Tests/TestAssetSandbox.h"
#include "UObject/UObjectGlobals.h"

namespace UE::GameAIToolsTests
{
	/** A mounted, writable folder for trees that have to be real assets, so the editor's folder permissions apply to them. */
	class FAssetSandbox : public FTestAssetSandbox
	{
	public:
		explicit FAssetSandbox(const TCHAR* MountPointName)
			: FTestAssetSandbox(MountPointName)
		{
		}

		/** A tree as the content browser's New Asset makes it: no editor graph until something asks for one. */
		UBehaviorTree* CreateTree() const
		{
			IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
			return Cast<UBehaviorTree>(AssetTools.CreateAsset(UniqueName(TEXT("BT")), Folder(), UBehaviorTree::StaticClass()
				, NewObject<UBehaviorTreeFactory>()));
		}

		/** Makes the folder read-only to the editor until the returned object is destroyed. */
		[[nodiscard]] FScopedFolderDeny DenyWrites() const
		{
			return FScopedFolderDeny(IAssetTools::Get().GetWritableFolderPermissionList(), Folder());
		}

		/** Hides the folder from the content browser until the returned object is destroyed. */
		[[nodiscard]] FScopedFolderDeny Hide() const
		{
			return FScopedFolderDeny(IAssetTools::Get().GetFolderPermissionList(), Folder());
		}
	};
}
