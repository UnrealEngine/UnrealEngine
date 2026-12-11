// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Commandlets/Commandlet.h"

#include "CharacterTattooBuilderSurfaceDataCommandlet.generated.h"

/**
 * Updates the surface data of a tattoo builder config from its source meshes (UCharacterTattooBuilderConfig::UpdateSurfaceData) and
 * saves the config.
 *
 *   UnrealEditor-Cmd <project> -run=CharacterTattooBuilderSurfaceData -Config=/MetaHumanFortClass/TattooBuilderToolPack/DA_FortTattooBuilderConfig
 *     [-Force]                      rebuild every entry, not only the stale ones (a pure render-order change still keeps the geometry)
 *
 * Returns 0 on success, 1 on a load, build or save failure (the reason is logged).
 */
UCLASS()
class UCharacterTattooBuilderSurfaceDataCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UCharacterTattooBuilderSurfaceDataCommandlet();

	//~Begin UCommandlet interface
	virtual int32 Main(const FString& Params) override;
	//~End UCommandlet interface
};
