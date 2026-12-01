// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/Ast/UnknownType.h"
#include "Compiler/Legacy/Semantics/SemanticProgram.h"

namespace VerseInc
{

//=======================================================================================
// CExprError Methods
//=======================================================================================

CExprError::CExprError(bool bCanFail /* = false */)
    : _bCanFail(bCanFail)
{
}

const CTypeBase* CExprError::GetResultType(const CSemanticProgram& Program) const
{
    return Program.GetDefaultUnknownType();
}

//=======================================================================================
// CExprPlaceholder Methods
//=======================================================================================

const CTypeBase* CExprPlaceholder::GetResultType(const CSemanticProgram& Program) const
{
    return Program.GetDefaultUnknownType();
}


} // namespace VerseInc