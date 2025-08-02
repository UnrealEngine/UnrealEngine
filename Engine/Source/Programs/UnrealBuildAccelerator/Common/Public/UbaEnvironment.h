// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaLogger.h"

namespace uba
{
	bool GetMemoryInfo(Logger& logger, u64& outAvailable, u64& outTotal, u64* outMaxPageFileSize = nullptr);
}