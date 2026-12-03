// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Compiler Public API

#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Containers/SharedPointerArray.h"
#include "uLang/Common/Containers/UniquePointer.h"
#include "Compiler/Inc/Semantics/SemanticClass.h"
#include "Compiler/Ast/UnknownType.h"

#define UE_API 

namespace VerseInc
{

/**
 * An unknown type - can optionally contain a list of possibly valid types
 */
class CUnknownType : public CNormalType
{
public:
    static constexpr ETypeKind StaticTypeKind = ETypeKind::Unknown;

    /// Valid replacements for this type (if any)
    mutable TArray<const CTypeBase *> _SuggestedTypes;

    CUnknownType(const CSymbol& Name, CScope& EnclosingScope) : CNormalType(ETypeKind::Unknown, EnclosingScope.GetProgram()), _Name(Name) {}

    virtual CUTF8String AsCodeRecursive(ETypeSyntaxPrecedence /*OuterPrecedence*/, TArray<const CFlowType*>& /*VisitedFlowTypes*/, bool bLinkable, ETypeStringFlag Flag) const override { return "$unknown"; }

    virtual bool IsPersistable() const override { return true; }

    virtual bool CanBeCustomAccessorDataType() const override { return false; }

    /// The name of the unknown type.
    const CSymbol& _Name;
};
}

#undef UE_API
