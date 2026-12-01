// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Compiler Public API

#pragma once

#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Containers/SharedPointerArray.h"
#include "uLang/Common/Containers/UniquePointer.h"
#include "uLang/Semantics/SemanticClass.h"
#include "Compiler/Ast/Expression.h"
#include "uLang/Semantics/UnknownType.h"

#define UE_API

// The host's copy of the two Ast nodes of uLang/Semantics/UnknownType.h. CUnknownType is the compiler's.
namespace VerseInc
{

/**
 * Error expression - "~er~" produced when an expression couldn't be analyzed due to an error.
 **/
class AUTORTFM_DISABLE CExprError : public CExpressionBase
{
public:
    UE_API CExprError(TUPtr<CUnknownType>&& ExprType = nullptr, bool bCanFail = false);

    virtual EAstNodeType GetNodeType() const override    { return EAstNodeType::Error_; }
    virtual CUTF8String GetErrorDesc() const override    { return "error"; }
    UE_API virtual const CTypeBase* GetResultType(const CSemanticProgram& Program) const override;
    virtual bool CanFail(const CAstPackage* Package) const override { return _bCanFail; }

    // We hold onto child expressions in service of semantic analysis -- we may want info
    // for nested expressions, which may be well-formed, even if this parent was not fully formed.
    void AppendChild(TSPtr<CAstNode>&& Child) { _UnknownChildren.Add(Move(Child)); }

    virtual void VisitChildren(SAstVisitor& Visitor) const override { Visitor.VisitArray("UnknownChildren", _UnknownChildren); }

private:
    TUPtr<CUnknownType> _ExprType;
    TSPtrArray<CAstNode> _UnknownChildren;
    bool _bCanFail;
};

/**
 * Placeholder expression - produced by placeholder `stub{}` macros in the VST.
 **/
class AUTORTFM_DISABLE CExprPlaceholder : public CExpressionBase
{
public:
    UE_API CExprPlaceholder(TUPtr<CUnknownType>&& ExprType = nullptr);

    virtual EAstNodeType GetNodeType() const override    { return EAstNodeType::Placeholder_; }
    virtual CUTF8String GetErrorDesc() const override    { return "placeholder"; }
    UE_API virtual const CTypeBase* GetResultType(const CSemanticProgram& Program) const override;

private:
    TUPtr<CUnknownType> _ExprType;
};

}  // namespace VerseInc

#undef UE_API
