// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

class UCurveBase;

#define UE_API ENGINE_API

/** Replaces the curve's properties with the JSON's, restoring them if the import fails; adds what it could not parse to OutProblems */
UE_API void ImportCurveFromJSONString(UCurveBase& Curve, const FString& InString, TArray<FString>& OutProblems);

/** Pretty-printed JSON of the curve's properties, without deprecated and transient ones */
UE_API FString ExportCurveAsJSONString(const UCurveBase& Curve);

#undef UE_API
