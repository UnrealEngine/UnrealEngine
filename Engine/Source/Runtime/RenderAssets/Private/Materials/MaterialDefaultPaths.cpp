// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialDefaultPaths.h"

#include "Misc/ConfigCacheIni.h"
#include "Templates/Function.h"

namespace UE::Materials
{

namespace
{
	using FGetConfigString = TFunctionRef<bool(const TCHAR* Section, const TCHAR* Key, FString& OutValue)>;

	// The new section wins per key, even when empty; otherwise the legacy section.
	FString GetConfiguredPath(FGetConfigString GetString, const TCHAR* Key)
	{
		FString Path;
		GetString(DefaultMaterialsConfigSection, Key, Path) || GetString(TEXT("/Script/Engine.Engine"), Key, Path);
		return Path;
	}

	FString ResolveDefaultMaterialPath(FGetConfigString GetString, EMaterialDomain Domain)
	{
		FString SurfacePath = GetConfiguredPath(GetString, TEXT("DefaultMaterialName"));
		if (SurfacePath.IsEmpty())
		{
			return SurfacePath;
		}

		switch (Domain)
		{
		case MD_DeferredDecal:
			return GetConfiguredPath(GetString, TEXT("DefaultDeferredDecalMaterialName"));
		case MD_LightFunction:
			return GetConfiguredPath(GetString, TEXT("DefaultLightFunctionMaterialName"));
		case MD_PostProcess:
			return GetConfiguredPath(GetString, TEXT("DefaultPostProcessMaterialName"));
		default:
			return SurfacePath;
		}
	}
}

FString ResolveDefaultMaterialPath(const FConfigFile& EngineConfig, EMaterialDomain Domain)
{
	return ResolveDefaultMaterialPath([&EngineConfig](const TCHAR* Section, const TCHAR* Key, FString& OutValue)
		{ return EngineConfig.GetString(Section, Key, OutValue); }, Domain);
}

FString ResolveDefaultMaterialPath(EMaterialDomain Domain)
{
	return ResolveDefaultMaterialPath([](const TCHAR* Section, const TCHAR* Key, FString& OutValue)
		{ return GConfig->GetString(Section, Key, OutValue, GEngineIni); }, Domain);
}

}
