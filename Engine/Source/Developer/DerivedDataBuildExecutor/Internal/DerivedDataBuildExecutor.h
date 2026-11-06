// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace UE::DerivedData
{

/** Logs the statistics of the active build worker executor. Logs nothing after the first call. */
DERIVEDDATABUILDEXECUTOR_API void DumpBuildExecutorStats();

} // UE::DerivedData
