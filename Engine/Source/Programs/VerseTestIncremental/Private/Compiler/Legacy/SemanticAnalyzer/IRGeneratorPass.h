// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// uLang IR Analysis Public API

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "Compiler/Legacy/CompilerPasses/IIRGeneratorPass.h"
#include "Compiler/Legacy/SemanticAnalyzer/IRGenerator.h"

namespace VerseLegacy
{

/// Generates an IR from the Ast in the CSemanticProgram. The CSemanticProgram is updated with the generated IR.
class CIrGeneratorPass : public IIrGeneratorPass
{
public:

    ~CIrGeneratorPass()
    {
        ULANG_ASSERTF(!_Program, "Destructor called without clean up.");
    }

    virtual void Initialize(const SBuildContext& BuildContext, const SProgramContext& ProgramContext) override
    {
        ULANG_ASSERTF(!_Program, "Initialize called without a paired clean up.");
        _Program = ProgramContext._Program;
        _Diagnostics = BuildContext._Diagnostics;
        _TargetVM = BuildContext._Params._TargetVM;
        _Dialect = BuildContext._Params._Dialect;
    }

    virtual void CleanUp(void) override
    {
        _Program.Reset();
        _Diagnostics.Reset();
    }

    //~ Begin IIrGeneratorPass interface
    virtual void ProcessAst() const override
    {
        ULANG_ASSERTF(_Program, "ProcesAst called without initializing.");

        GenerateIr(_Program.AsRef(), _Diagnostics.AsRef(), _TargetVM, _Dialect);
    }
    //~ End IIrGeneratorPass interface
private:
    TSPtr<CSemanticProgram> _Program;
    TSPtr<CDiagnostics> _Diagnostics;
    SBuildParams::EWhichVM _TargetVM;
    EVerseDialect _Dialect = EVerseDialect::Standard;
};  // CIrGeneratorPass

}  // namespace uLang
