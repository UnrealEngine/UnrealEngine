// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/ParseQueries.h"
#include "QueryEngine/QueryContext.h"
#include "QueryEngine/QueryHandle.h"
#include "TestScript/TestScriptResult.h"

#include "HAL/Platform.h"

#include "uLang/Common/Text/UTF8String.h"

// The text an assert_valid_syntax or assert_syntax_error parses: the string literals of a clause of Script, joined.
// ClauseIndex is the clause's node index. The output is empty if the node is not a clause of string literals.
void TestAssertTextQuery(IQueryContext& Context, FOutputHandleUntyped OutHandle, TQueryHandle<FParsedSnippet> Script, uint32 ClauseIndex);

// Runs the asserts of the .versetest file at Path that the parser alone decides:
// assert_valid_syntax, assert_syntax_error and assert_roundtrip.
// An assert is a top-level macro. Those inside toggle_compile_features are not run.
void TestScriptQuery(IQueryContext& Context, TOutputHandle<FTestScriptResult> OutHandle, uLang::CUTF8String Path);
