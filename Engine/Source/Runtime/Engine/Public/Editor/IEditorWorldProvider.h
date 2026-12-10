// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR

class UWorld;
class FTimerManager;

// Editor-side world-context and timer-manager access callable from the runtime Engine module.
class IEditorWorldProvider
{
public:
	virtual ~IEditorWorldProvider() = default;

	/** Wraps GEditor->GetEditorWorldContext().World(). May be null. */
	virtual UWorld* GetEditorWorld() const = 0;

	/** Wraps GEditor->GetPIEWorldContext() != nullptr (does a PIE world context exist). */
	virtual bool HasPIEWorldContext() const = 0;

	/** Wraps GEditor->GetTimerManager(). Never null while provider is registered. */
	virtual FTimerManager* GetEditorTimerManager() const = 0;
};

ENGINE_API void SetEditorWorldProvider(IEditorWorldProvider* InProvider);
ENGINE_API IEditorWorldProvider* GetEditorWorldProvider();

#endif // WITH_EDITOR
