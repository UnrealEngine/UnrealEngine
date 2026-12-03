// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Compiler Public API

#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "Compiler/Inc/Semantics/CaptureScope.h"
#include "Compiler/Inc/Semantics/ControlScope.h"

namespace VerseInc
{
class CCaptureControlScope : public CControlScope, public CCaptureScope
{
public:
    CCaptureControlScope(CScope* Parent, CSemanticProgram& Program)
        : CControlScope{Parent, Program}
    {
    }

    virtual CScope* AsScope() override { return this; }

    virtual const CCaptureScope* AsCaptureScopeNullable() const override { return this; }

    virtual CCaptureScope* GetParentCaptureScope() const override
    {
        return _Parent->GetCaptureScope();
    }
};
}
