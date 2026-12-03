// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Semantic Analyzer Public API

#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Containers/UniquePointer.h"
#include "uLang/Common/Text/Symbol.h"
#include "Compiler/Inc/CompilerPasses/SemanticAnalyzerPassUtils.h"

namespace VerseInc::Verse { namespace Vst { struct Project; } }

namespace VerseInc
{
class CSemanticProgram;
class CSemanticAnalyzerImpl;
struct SBuildContext;

constexpr int32_t MaxNumPersistentVarsDefault = 4;

constexpr int32_t MaxNumConcreteEntitlementSubclassesDefault = 100;

/// Stand-alone semantic analyzer, converts from a syntax program to a semantic program
class CSemanticAnalyzer
{
public:
    CSemanticAnalyzer(const TSRef<CSemanticProgram>&, const SBuildContext&);
    ~CSemanticAnalyzer();

    bool ProcessVst(const VerseInc::Verse::Vst::Project& Vst, const ESemanticPass Stage) const;

    const TSRef<CSemanticProgram>& GetSemanticProgram() const;

private:
    TURef<CSemanticAnalyzerImpl> _SemaImpl;
};

} // namespace uLang
