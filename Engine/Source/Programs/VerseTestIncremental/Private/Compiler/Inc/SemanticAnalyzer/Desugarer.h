// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "uLang/Common/Containers/SharedPointer.h"
#include "Compiler/Inc/CompilerPasses/VerseDialect.h"
#include "Compiler/Inc/Diagnostics/Diagnostics.h"
#include "Compiler/Ast/Expression.h"

namespace VerseInc
{
    class IAstProjectSource
    {
    public:
        virtual ~IAstProjectSource() = default;

        /** The project's Ast, made by the host from its desugared snippets */
        virtual TSRef<CAstProject> MakeAstProject(CSymbolTable& Symbols, CDiagnostics& Diagnostics, EVerseDialect Dialect) const = 0;
    };
}
