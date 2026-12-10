// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// uLang Compiler Public API

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "Compiler/Legacy/Semantics/CaptureScope.h"
#include "Compiler/Legacy/Semantics/ControlScope.h"

namespace VerseLegacy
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
