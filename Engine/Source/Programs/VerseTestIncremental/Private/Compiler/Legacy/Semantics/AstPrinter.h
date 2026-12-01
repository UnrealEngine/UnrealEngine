// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Compiler Public API

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Text/UTF8String.h"

namespace VerseLegacy
{
    class CAstNode;
    class CSemanticProgram;
    CUTF8String PrintAst(const CSemanticProgram& Program, const CAstNode& RootNode);
}