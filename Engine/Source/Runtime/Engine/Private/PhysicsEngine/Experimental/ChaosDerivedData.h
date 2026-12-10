// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/GCObject.h"
#include "Interface_CollisionDataProviderCore.h"
#include "Templates/UniquePtr.h"
#include "UObject/ObjectPtr.h"

struct FBodySetupUVInfo;
struct FCookBodySetupInfo;

class UBodySetup;

namespace Chaos
{
	class FChaosArchive;

	class FImplicitObject;

	class FTriangleMeshImplicitObject;
}

struct FChaosTriMeshCollisionBuildParameters
{
	bool bCollapseVerts;

	FTriMeshCollisionData MeshDesc;
	FBodySetupUVInfo* UVInfo;
};

struct FChaosConvexMeshCollisionBuildParameters
{
	bool bCollapseVerts;
	bool bMirror;
};

class FChaosDerivedDataCooker
{
public:

	using BuildPrecision = float;

	// Legacy cache key: PluginName_Version_Suffix
	const TCHAR* GetPluginName() const;
	const TCHAR* GetVersionString() const;
	FString GetPluginSpecificCacheKeySuffix() const;
	bool Build(TArray<uint8>& OutData);
	FString GetDebugContextString() const;

	FChaosDerivedDataCooker(UBodySetup* InSetup, FName InFormat, bool bUseRefHolder = true);
	void GatherKeyData() const;

	bool CanBuild()
	{
		return Setup != nullptr;
	}

private:
	friend class FChaosDerivedDataCookerRefHolder;
	TObjectPtr<UBodySetup> Setup;
	FName RequestedFormat;
	TUniquePtr<FGCObject> RefHolder;
	mutable FString PluginSpecificCacheKeySuffix;
};


