// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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