// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"

#if WITH_EDITOR

class UObject;

// Editor-side object-tools operations callable from the runtime Engine module.
class IEditorObjectToolsProvider
{
public:
	virtual ~IEditorObjectToolsProvider() = default;

	virtual int32 DeleteObjectsUnchecked(const TArray<UObject*>& ObjectsToDelete) = 0;
	virtual bool IsObjectBrowsable(UObject* Obj) = 0;
	virtual FString SanitizeObjectName(const FString& InObjectName) = 0;
};

extern ENGINE_API IEditorObjectToolsProvider* GEditorObjectToolsProvider;

#endif // WITH_EDITOR
