// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EntityMetaDataViewerEntityInfo.generated.h"

/** The selected entity's store record that SEntityMetaDataViewer shows in a read-only details view above its metadata. */
USTRUCT()
struct FEntityMetaDataViewerEntityInfo
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Entity")
	FString Entity;

	UPROPERTY(VisibleAnywhere, Category = "Entity")
	FString Class;

	UPROPERTY(VisibleAnywhere, Category = "Entity")
	FString Package;

	/** The package file the entity was read from; empty for packages not on disk. */
	UPROPERTY(VisibleAnywhere, Category = "Entity")
	FString File;
};
