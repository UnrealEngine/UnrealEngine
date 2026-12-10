// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
// FPackageId by value needs the complete type, and IoDispatcher.h / IoChunkId.h only
// forward-declare it. Without this the header compiles in a unity build -- some other
// translation unit in the blob has already pulled the definition in -- and fails on its own
// with C2079 on the member below.
#include "IO/PackageId.h"
#include "IO/IoDispatcher.h"

/**
 * One edge of the dependency graph: the package depended on, its name once resolved, and whether
 * the reference is hard or soft.
 *
 * Split out of IoStoreLoader.h so the graph headers can hold TArray<FAssetDependency> members.
 * A forward declaration is not enough for that -- TArray needs the complete type -- and
 * IoStoreLoader.h cannot be included from them, because it includes AssetCollection.h and the
 * include would cycle.
 */
struct FAssetDependency
{
	FPackageId PackageId;
	FString PackageName;
	bool bIsSoftReference = false; // false = hard, true = soft

	FAssetDependency() = default;
	FAssetDependency(FPackageId InId, bool bSoft) : PackageId(InId), bIsSoftReference(bSoft) {}
};
