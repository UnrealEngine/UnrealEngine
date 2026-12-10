// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_ENGINE

void InitAsyncQueues();
void InitRendering();
void InitEngine();
void LoadEngineModules();
void CleanupEngine();
void CleanRendering();

#endif // WITH_ENGINE
