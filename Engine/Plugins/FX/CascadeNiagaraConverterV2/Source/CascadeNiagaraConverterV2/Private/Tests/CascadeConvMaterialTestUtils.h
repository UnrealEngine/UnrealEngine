// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ObjectTools.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace CascadeConvMaterialTests
{
	inline int32 CleanupAssets(const FString& Folder)
	{
		const FString TestRoot = TEXT("/Game/__CascadeConvMaterialTests/");
		FGuid TestId;
		if (!Folder.StartsWith(TestRoot) || !FGuid::ParseExact(Folder.Mid(TestRoot.Len()), EGuidFormats::Digits, TestId))
		{
			return 0;
		}
		const FString PackagePrefix = Folder + TEXT("/");
		TArray<UObject*> Assets;
		// Discover owned outputs even when a failed conversion never assigns them to a renderer.
		for (TObjectIterator<UObject> It; It; ++It)
		{
			if (It->IsAsset() && It->GetOutermost()->GetName().StartsWith(PackagePrefix))
			{
				Assets.Add(*It);
			}
		}
		const int32 DeletedCount = ObjectTools::DeleteObjectsUnchecked(Assets);
		// Reload failures can leave saved fixture packages without a loaded asset.
		const FString Directory = FPackageName::LongPackageNameToFilename(Folder);
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
		return DeletedCount;
	}
}
