// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/Ast/UnknownType.h"
#include "Compiler/Inc/Semantics/SemanticProgram.h"
#include "Compiler/Inc/Semantics/UnknownType.h"

namespace VerseInc
{

//=======================================================================================
// CExprError Methods
//=======================================================================================

CExprError::CExprError(TUPtr<CUnknownType>&& ExprType, bool bCanFail /* = false */)
    : _ExprType(Move(ExprType))
    , _bCanFail(bCanFail)
{
}

CExprError::~CExprError() = default;

const CTypeBase* CExprError::GetResultType(const CSemanticProgram& Program) const
{
    return _ExprType ? _ExprType.Get() : Program.GetDefaultUnknownType();
}

//=======================================================================================
// CExprPlaceholder Methods
//=======================================================================================

const CTypeBase* CExprPlaceholder::GetResultType(const CSemanticProgram& Program) const
{
    return Program.GetDefaultUnknownType();
}


} // namespace VerseInc