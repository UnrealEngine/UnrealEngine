// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/UniquePtr.h"

class FPakPlatformFile;

/**
 * Creates the IoStore implementation of the pak platform file.
 */
TUniquePtr<FPakPlatformFile> MakeIoStorePlatformFile();

/** Returns true if the project's Content/Paks directory contains one or more .utoc files but no .pak files. */
bool ShouldUseIoStorePlatformFile();
