// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/LowLevelMemTracker.h"

// Single source of truth for the LLM scope names this plugin tags allocations
// under. Centralised so a rename touches one location instead of N call sites.
//
// The plugin tags allocations at the OUTER call site only (the registry sink
// methods); the Core free-function wrappers in IoDispatcherPrioritizer.cpp
// deliberately do NOT push a scope, because inner scopes win and the outer
// push would just be pure cost on a hot path. Callers from Core can still
// reach our sink methods through the IIoChunkMetadataSink interface and will
// land under the correct bucket via the scope we push inside the registry.
#define LLM_SCOPE_IOSTORE_PRIORITIZATION()          LLM_SCOPE_BYNAME(TEXT("PrioritizationSystem"))
#define LLM_SCOPE_IOSTORE_PRIORITIZATION_METADATA() LLM_SCOPE_BYNAME(TEXT("PrioritizationSystem/Metadata"))
#define LLM_SCOPE_IOSTORE_PRIORITIZATION_RULES()    LLM_SCOPE_BYNAME(TEXT("PrioritizationSystem/Rules"))
