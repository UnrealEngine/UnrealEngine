// Copyright Epic Games, Inc. All Rights Reserved.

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
