// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compiler/GlitchRecord.h"
#include "NessCtti.h"
#include "QueryEngine/NessCoreBindings.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"

#include "uLang/Common/Text/UTF8String.h"

// What one assert of a test script did. The Legacy runner and the query runner both record it.
struct FTestAssertResult
{
	uLang::CUTF8String Macro;

	// Where the macro starts
	uint32 Row = 0;
	uint32 Column = 0;

	bool bPassed = false;

	// What the code under test reported
	TArray<FGlitchRecord> Glitches;

	// assert_roundtrip: the clause as printed
	uLang::CUTF8String Printed;
};
NESS_REFLECT_STRUCT(, FTestAssertResult, void, Macro, Row, Column, bPassed, Glitches, Printed);

struct FTestScriptResult
{
	uLang::CUTF8String Path;

	// What the script itself reported, outside its asserts
	TArray<FGlitchRecord> Glitches;

	// In the order they ran
	TArray<FTestAssertResult> Asserts;
};
NESS_REFLECT_STRUCT(, FTestScriptResult, void, Path, Glitches, Asserts);
