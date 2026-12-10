// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#if WITH_EDITOR

class UWorld;
struct FFolder;

// Editor-side actor-folders operations callable from the runtime Engine module.
class IEditorActorFoldersProvider
{
public:
	virtual ~IEditorActorFoldersProvider() = default;

	virtual void DeleteFolder(UWorld& InWorld, const FFolder& InFolderToDelete) = 0;
	virtual bool IsInitializedForWorld(UWorld& InWorld) const = 0;
	virtual bool RenameFolderInWorld(UWorld& InWorld, const FFolder& OldPath, const FFolder& NewPath) = 0;
};

extern ENGINE_API IEditorActorFoldersProvider* GEditorActorFoldersProvider;

#endif // WITH_EDITOR
