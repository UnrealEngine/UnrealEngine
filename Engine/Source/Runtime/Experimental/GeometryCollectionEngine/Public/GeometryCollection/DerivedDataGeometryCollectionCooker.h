// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class UGeometryCollection;

#if WITH_EDITOR

/**
 * Builds the simulation data for a geometry collection.
 * The cache key is BuildLegacyCacheKey(GetPluginName(), GetVersionString(), GetPluginSpecificCacheKeySuffix()).
 */
class FDerivedDataGeometryCollectionCooker
{
public:
	FDerivedDataGeometryCollectionCooker(UGeometryCollection& InGeometryCollection);

	const TCHAR* GetPluginName() const
	{
		return TEXT("GeometryCollection");
	}

	const TCHAR* GetVersionString() const;
	

	FString GetPluginSpecificCacheKeySuffix() const;

	bool IsBuildThreadsafe() const
	{
		return false;
	}

	bool IsDeterministic() const
	{
		return true;
	}

	FString GetDebugContextString() const;

	bool Build(TArray<uint8>& OutData);

	/** Return true if we can build **/
	bool CanBuild() const
	{
		return true;
	}

private:
	UGeometryCollection& GeometryCollection;
};


/**
 * Builds the render data for a geometry collection.
 * The cache key is BuildLegacyCacheKey(GetPluginName(), GetVersionString(), GetPluginSpecificCacheKeySuffix()).
 */
class FDerivedDataGeometryCollectionRenderDataCooker
{
public:
	FDerivedDataGeometryCollectionRenderDataCooker(UGeometryCollection& InGeometryCollection) : GeometryCollection(InGeometryCollection) {}

	const TCHAR* GetPluginName() const { return TEXT("GeometryCollectionRenderData"); }
	const TCHAR* GetVersionString() const;
	FString GetPluginSpecificCacheKeySuffix() const;
	bool IsBuildThreadsafe() const { return false;	}
	bool IsDeterministic() const {	return true; }
	FString GetDebugContextString() const;
	bool Build(TArray<uint8>& OutData);

	bool CanBuild() const { return true; }

	static const TCHAR* VersionString;

private:
	UGeometryCollection& GeometryCollection;
};

#endif	// WITH_EDITOR
