// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compiler/DesugarQueries.h"
#include "Compiler/GlitchQueries.h"
#include "Compiler/ParseQueries.h"
#include "QueryEngine/QueryContext.h"
#include "QueryEngine/QueryHandle.h"
#include "TestScript/TestScriptResult.h"

#include "HAL/Platform.h"

#include "uLang/Common/Text/UTF8String.h"

// The text an assert_valid_syntax or assert_syntax_error parses: the string literals of a clause of the script, joined.
// The output is empty if the node is not a clause of string literals.
void TestAssertTextQuery(IQueryContext& Context, FOutputHandleUntyped OutHandle, SVstNodeRef ClauseRef);

// What analyzing the body of an assert_semantic_error reports. MacroRef is the assert's macro in the script.
// The body is the one snippet of a package of its own, as the Legacy runner makes it. The package is analyzed beside
// the built-in package of Environment and depends on it, or on every package of Environment if bDependsOnLibrary.
void TestSemanticAssertQuery(IQueryContext& Context, TOutputHandle<FSnippetGlitches> OutHandle, SVstNodeRef MacroRef, TQueryHandle<FDesugaredProject> Environment, bool bDependsOnLibrary);

// Runs the asserts of the .versetest file at Path that the parser alone decides:
// assert_valid_syntax, assert_syntax_error and assert_roundtrip.
// If Environment is not null, also each assert_semantic_error, against the packages of Environment. Its codes are compared
// in no order. One whose body has a vpackage, vmodule, snippet or script macro is not run.
// An assert is a top-level macro. Those inside toggle_compile_features are not run.
void TestScriptQuery(IQueryContext& Context, TOutputHandle<FTestScriptResult> OutHandle, uLang::CUTF8String Path, TLazyQueryHandle<FDesugaredProject> Environment);
