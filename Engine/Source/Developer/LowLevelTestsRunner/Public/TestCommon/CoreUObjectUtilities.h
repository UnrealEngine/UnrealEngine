// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_COREUOBJECT

void CleanupCoreUObject();

void InitializeNewAsyncIO();

void InitPackageLocalizationManager();

void LoadUObjectModule();

void InitializeUObjectSystem();

#endif // WITH_COREUOBJECT