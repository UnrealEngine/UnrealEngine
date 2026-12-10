// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR && WITH_ENGINE

#include "UnrealEngine.h"

void InitDerivedDataCache();
void InitEditor();

void LoadEditorModules();

void CleanupEditor();

void InitSlate();
void InitSlateNullRenderer();
void CleanupSlate();
#endif
