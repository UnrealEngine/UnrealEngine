// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

/**
 * Replaces the arguments that BuildWorkerMain uses.
 *
 * Define one static instance in the launch module of a worker target.
 *
 * @param ExtraArgs     Arguments appended to the command line, by default "-Unattended".
 * @param LoadModules   Module name wildcards separated by '+' to load before reporting versions, by default "*".
 */
struct FBuildWorkerMainArgsRegistrant
{
	DERIVEDDATABUILDWORKER_API FBuildWorkerMainArgsRegistrant(const TCHAR* ExtraArgs, const TCHAR* LoadModules);
};

/**
 * Runs the build worker with the arguments from FBuildWorkerMainArgsRegistrant.
 *
 * A monolithic target runs the main function in DerivedDataBuildWorker.
 * A modular target needs its own main function in the launch module that calls into this function..
 */
DERIVEDDATABUILDWORKER_API int32 BuildWorkerMain(int32 ArgC, TCHAR* ArgV[]);
