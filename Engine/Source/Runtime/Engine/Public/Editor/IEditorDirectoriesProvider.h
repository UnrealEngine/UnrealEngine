// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Containers/UnrealString.h"

#if WITH_EDITOR

// Editor-side editor-directories operations callable from the runtime Engine module.
// InLastDir is ELastDirectory::Type erased to int32.
class IEditorDirectoriesProvider
{
public:
	virtual ~IEditorDirectoriesProvider() = default;

	virtual void SetLastDirectory(int32 InLastDir, const FString& InLastStr) = 0;
	virtual FString GetLastDirectory(int32 InLastDir) const = 0;
};

extern ENGINE_API IEditorDirectoriesProvider* GEditorDirectoriesProvider;

#endif // WITH_EDITOR
