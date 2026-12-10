// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UniquePtr.h"

class FPakPlatformFile;

/**
 * Creates the IoStore implementation of the pak platform file.
 */
TUniquePtr<FPakPlatformFile> MakeIoStorePlatformFile();

/** Returns true if the project's Content/Paks directory contains one or more .utoc files but no .pak files. */
bool ShouldUseIoStorePlatformFile();
