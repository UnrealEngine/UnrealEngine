// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Materials/MaterialUpdateOptions.h"
#include "Misc/CoreMiscDefines.h"
#include "RHIShaderPlatform.h"

#if WITH_EDITOR

#define UE_API MATERIALBUILD_API

class FMaterialUpdateContext;
class IMaterialBuildEngineHost;
class UMaterial;
class UMaterialInstance;

/** A material update for the lifetime of the scope. Modify materials only inside one. */
class FMaterialUpdateScope
{
public:
	UE_API explicit FMaterialUpdateScope(uint32 Options = EMaterialUpdateOptions::Default);
	UE_API FMaterialUpdateScope(uint32 Options, EShaderPlatform ShaderPlatform);
	UE_API ~FMaterialUpdateScope();
	UE_NONCOPYABLE(FMaterialUpdateScope);

	UE_API void AddMaterial(UMaterial* Material);
	UE_API void AddMaterialInstance(UMaterialInstance* Instance);

	/** The context to hand to calls that add materials to this update; null when nothing renders materials. */
	FMaterialUpdateContext* GetContext() const
	{
		return Context;
	}

private:
	// The host that started the update ends it, even if another one is installed meanwhile.
	IMaterialBuildEngineHost& Host;
	FMaterialUpdateContext* Context;
};

#undef UE_API

#endif // WITH_EDITOR
