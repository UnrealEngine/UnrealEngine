// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "UnrealEngine.h"

void InitEditorThreadPools(bool bMultiThreaded);
void InitDerivedDataCache();
void InitEditor();

void LoadEditorModules();

void CleanupEditor();

void InitSlate();
void InitSlateNullRenderer();
void CleanupSlate();
#endif
