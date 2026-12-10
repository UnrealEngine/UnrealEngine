// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/StrongObjectPtr.h"
#include "Materials/MaterialInterface.h"

class FMaterialShaderMap;
class UMaterialInterface;

namespace UE::Cook
{

class FODSCClientData
{
public:
	void OnClientConnected(const void* ConnectionPtr);
	void OnClientDisconnected(const void* ConnectionPtr); 
	void KeepClientPersistentData(const void* ConnectionPtr, const TArray<TStrongObjectPtr<UMaterialInterface>>& LoadedMaterialsToRecompile);
	/** bInResetLoaders is false for a server hosted in an editor, where closing the material files would disturb open assets. */
	void FlushClientPersistentData(const void* ConnectionPtr, const bool bInResetLoaders = true);

	static UMaterialInterface* FindMaterial(const FString& MaterialKey);

	/**
	 * Reloads every loaded material, instance, function and parameter collection package whose file changed since this
	 * server last looked at it. Call it before serving a request. Packages loaded during engine startup are rooted and
	 * referenced by native class defaults, so a cache reset never releases them and FindMaterial would keep returning the
	 * graph loaded at startup. Scanning all of them rather than the requested material alone also catches edited parents
	 * and functions. Costs one file stat per loaded material package.
	 */
	static void ReloadChangedPackages();

private:
	
	friend class FODSCClientDataAccess;
	static UMaterialInterface* TryFindWorldPartitionMaterial(const FSoftObjectPath& MaterialSoftPath, const FSoftObjectPath& ActorSoftPath);

	static void ScanWorldPartitionAssets(const FString& AssetPath);
	static void SetupClassExclusionList();

	static void CleanupWorldPartitionAssets();
	struct FWorldPartitionAssets
	{
		FString PackageName;
		TStrongObjectPtr<UPackage> PackagePtr;
	};

	static TMap<FString, FWorldPartitionAssets> WorldPartitionAssets;
	static TSet<FString> ScannedWorldPartitionPaths;
	static TSet<FName> ExcludedPackageNames;

	struct FODSCClientPersistentData
	{
		typedef TMap<TRefCountPtr<FMaterialShaderMap>, int32> Value;
		Value MaterialShaderMapsKeptAlive;
	};

	static void PurgeMaterialShaderMaps(int32 Lifetime, int32 NumMapsToDelete, FODSCClientPersistentData::Value& MaterialShaderMapsKeptAlive);

	FODSCClientPersistentData ODSCClientPersistentData;
	FCriticalSection ODSCClientPersistentDataLock;
};

}