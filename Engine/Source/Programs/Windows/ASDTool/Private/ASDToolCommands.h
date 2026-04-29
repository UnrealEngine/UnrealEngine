// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

// ASDTool - Advanced Shader Delivery Tool. See ASDTool.cpp for the user-facing usage.

DECLARE_LOG_CATEGORY_EXTERN(LogASDTool, Log, All);

namespace ASDTool
{

// Subcommand entry points. See each .cpp for argument parsing and behavior.
int32 GenerateSODBs();
int32 SetupCompileJobs();
int32 CompilePSDBs();
int32 RegisterPSDBs();

};
