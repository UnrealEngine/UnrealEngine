// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/Operations.h"
#include "MuT/AST.h"

namespace mu { struct FProgram; }

namespace mu
{
	class CompilerOptions;

    /** Convert constant data to different formats, based on their usage. */
    extern void DataOptimise( const CompilerOptions*, ASTOpList& roots );

    //---------------------------------------------------------------------------------------------
    //! Find the given constant in a subtree
    //---------------------------------------------------------------------------------------------
    class SubtreeSearchConstantVisitor
    {
    public:

        SubtreeSearchConstantVisitor( FProgram&, OP::ADDRESS Constant, EOpType );

        bool Run( OP::ADDRESS root );


    private:

        FProgram& Program;
        OP::ADDRESS Constant;
        EOpType OpType;

        //! 0: not visited
        //! 1: visited and not found
        //! 2: visited and found
        TArray<uint8> Visited;
    };

}
