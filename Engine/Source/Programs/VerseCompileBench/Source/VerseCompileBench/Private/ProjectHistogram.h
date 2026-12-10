// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"

struct FVerseProjectContainer;

// Aggregate construct counts across a generated project, for calibrating a profile against a real module.
struct FProjectHistogram
{
	int32 Packages = 0;
	int32 Files = 0;
	int32 Lines = 0;
	int32 Classes = 0;
	int32 Structs = 0;
	int32 Interfaces = 0;
	int32 Enums = 0;
	int32 Editables = 0;
	int32 Localizes = 0;
	int32 FuncDefs = 0;

	FString ToString() const;
};

// Counts constructs by scanning the UTF-8 source text of every source file in the container. Text scanning
// (not compiling) keeps this independent of the compiler and matches how the real modules were measured.
FProjectHistogram ComputeProjectHistogram(const FVerseProjectContainer& Container);
