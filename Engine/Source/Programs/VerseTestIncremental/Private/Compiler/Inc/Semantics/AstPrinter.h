// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Compiler Public API

#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "uLang/Common/Text/UTF8String.h"

namespace VerseInc
{
    class CAstNode;
    class CSemanticProgram;
    CUTF8String PrintAst(const CSemanticProgram& Program, const CAstNode& RootNode);
}