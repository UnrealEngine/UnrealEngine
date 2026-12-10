// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"

/**
 * Lets the editor drive the localization service's per-frame tick without taking a hard
 * dependency on the LocalizationService module (which depends back on UnrealEd, forming a cycle).
 * The LocalizationService module registers its tick handler on startup.
 */
EDITORFRAMEWORK_API void SetLocalizationServiceTickHandler(const FSimpleDelegate& InHandler);

/** Invokes the registered localization service tick handler (no-op if the module is not loaded). */
EDITORFRAMEWORK_API void TickLocalizationService();
