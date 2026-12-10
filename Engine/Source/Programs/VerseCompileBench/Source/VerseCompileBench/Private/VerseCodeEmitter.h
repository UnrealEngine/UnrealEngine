// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "GenProfile.h"

struct FRandomStream;
struct FBenchEdit;

// One generated source file: a bundle-relative path plus its Verse text.
struct FEmittedFile
{
	FString RelativePath;   // e.g. "Sub0_1/Sub1_2/File2.verse"
	FString Source;
};

// Inputs the emitter needs about the package it is generating, decoupled from FBenchPackage so the emitter
// has one clear responsibility: text in, files out.
struct FEmitPackageInfo
{
	TArray<FString> DependencyModules;  // M_<DepName> for each non-asset dependency, for cross-package calls
	int32 DefBudget = 1;                // total user-facing definitions to spread across files (NumFunctions)
	bool bIsEditTarget = false;         // if true, one file carries the scenario edit
};

// Emits the full set of .verse files for one user/vni package. Deterministic given Random. The edit (if the
// package is the edit target) is applied to exactly one designated file.
TArray<FEmittedFile> EmitPackageFiles(const FGenProfile& Profile, const FEmitPackageInfo& Info, const FBenchEdit& Edit, FRandomStream& Random);
