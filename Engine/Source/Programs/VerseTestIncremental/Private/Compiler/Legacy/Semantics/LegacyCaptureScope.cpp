// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/Legacy/Semantics/CaptureScope.h"
#include "Compiler/Legacy/VerseLegacyPrelude.h"
#include "Compiler/Legacy/Semantics/Definition.h"
#include "Compiler/Legacy/Semantics/SemanticFunction.h"

namespace VerseLegacy
{
void CCaptureScope::MaybeAddCapture(const CDefinition& Definition)
{
    const CCaptureScope* DefinitionCaptureScope = Definition._EnclosingScope.GetCaptureScope();
    if (!DefinitionCaptureScope)
    {
        return;
    }
    if (this == DefinitionCaptureScope)
    {
        return;
    }
    AddAncestorCapture(Definition, *DefinitionCaptureScope);
}

void CCaptureScope::MaybeAddSuperCapture()
{
    CCaptureScope* CaptureScope = this;
    for (;;)
    {
        CScope* Scope = CaptureScope->AsScope();
        if (Scope->GetKind() == CScope::EKind::Function && static_cast<CFunction*>(Scope)->IsInstanceMember())
        {
            break;
        }

        // `super` is not kept as a capture in the semantic analyzer, but added to a VScope by the code generator.
        // Setting this flag lets the code generator know to preserve this scope chain.
        CaptureScope->_bEmptyTransitiveCaptures = false;
        CaptureScope = CaptureScope->GetParentCaptureScope();
    }
}

void CCaptureScope::AddAncestorCapture(const CDefinition& Definition, const CCaptureScope& DefinitionCaptureScope)
{
    auto J = this;
    CCaptureScope* I;
    for (;;)
    {
        I = J;
        J = J->GetParentCaptureScope();
        I->_bEmptyTransitiveCaptures = false;
        if (J == &DefinitionCaptureScope)
        {
            break;
        }
    }
    I->AddCapture(Definition);
}
}
