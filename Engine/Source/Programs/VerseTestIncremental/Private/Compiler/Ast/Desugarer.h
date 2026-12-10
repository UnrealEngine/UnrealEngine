// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"

#include "uLang/Common/Containers/SharedPointer.h"
#include "Compiler/Legacy/Diagnostics/Diagnostics.h"
#include "Compiler/Ast/AstName.h"
#include "Compiler/Ast/Expression.h"
#include "Compiler/Legacy/Syntax/VstNode.h"
#include "Compiler/ParseQueries.h"

namespace VerseInc
{
    struct SDesugarResult
    {
        // One for each top-level node of the snippet that is not a comment or markup.
        // Of a script snippet, its leading definitions and then its function.
        ::TArray<uLang::TSRef<CExpressionBase>> Members;

        // The names of the members
        CAstNameList Names;
    };

    // The Ast of the snippet Vst, which has a root. The Ast's nodes refer to the Vst's through VstHandle
    // and to their names through NamesHandle, which the caller finalizes with the result's names.
    // The versions are those of the snippet's package.
    SDesugarResult DesugarSnippet(const SVstSnippet& Vst, TQueryHandle<FParsedMember> VstHandle, TQueryHandle<CAstNameList> NamesHandle, VerseLegacy::CDiagnostics& Diagnostics, uint32_t EffectiveVerseVersion, uint32_t UploadedAtFNVersion);
}
