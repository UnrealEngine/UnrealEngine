// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Compiler Public API

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "Compiler/Legacy/Semantics/SemanticTypes.h"
#include "Compiler/Legacy/Semantics/SemanticClass.h"

#define UE_API 

namespace VerseLegacy
{
    class CScopedAccessLevelDefinition;
    class CExprScopedAccessLevelDefinition;

    /**
     * AccessLevelDefinition type
     **/
    class CScopedAccessLevelDefinition : public CClass
    {
    public:
        UE_API CScopedAccessLevelDefinition(TOptional<CSymbol> ClassName, CScope& EnclosingScope);

        TArray<const CScope*> _Scopes;
        TArray<CUTF8String> _UnresolvedScopePaths;
        bool _IsAnonymous;

        // CDefinition interface glue.
        UE_API void SetAstNode(CExprScopedAccessLevelDefinition* AstNode);
        UE_API CExprScopedAccessLevelDefinition* GetAstNode() const;

        UE_API void SetIrNode(CExprScopedAccessLevelDefinition* AstNode);
        UE_API CExprScopedAccessLevelDefinition* GetIrNode(bool bForce = false) const;

        UE_API virtual CUTF8String AsCodeRecursive(ETypeSyntaxPrecedence OuterPrecedence, TArray<const CFlowType*>& VisitedFlowTypes, bool bLinkable, ETypeStringFlag Flag) const override;
    };
}

#undef UE_API
