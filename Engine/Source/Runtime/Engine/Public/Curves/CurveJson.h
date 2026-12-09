// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

class UCurveBase;

#define UE_API ENGINE_API

/**
 * Imports the curve data from a JSON string, rolling back on failure.
 *
 * @param Curve The curve to import into.
 * @param InString The input string to parse.
 * @param OutProblems Set of problems encountered while processing input
 */
UE_API void ImportCurveFromJSONString(UCurveBase& Curve, const FString& InString, TArray<FString>& OutProblems);

/**
 * Exports the curve as a JSON string
 *
 * @return The curve data as a JSON string
 */
UE_API FString ExportCurveAsJSONString(const UCurveBase& Curve);

#undef UE_API
