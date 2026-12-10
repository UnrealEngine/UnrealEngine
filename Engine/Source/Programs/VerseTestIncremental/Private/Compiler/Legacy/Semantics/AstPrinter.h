// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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