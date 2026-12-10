// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "llvm/IR/DiagnosticInfo.h"
#include "llvm/IR/DiagnosticPrinter.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/Instruction.h"

namespace llvm::AutoRTFM {

// Helper for writing a DiagnosticLocation to the templated stream.
template<typename STREAM>
STREAM& operator << (STREAM& Stream, DiagnosticLocation Location)
{
    Stream << Location.getAbsolutePath();
    if (unsigned Line = Location.getLine())
    {
        Stream << ":" << Line;
        if (unsigned Column = Location.getColumn())
        {
            Stream << ":" << Column;
        }
    }
    return Stream;
}

template<DiagnosticSeverity SEVERITY>
struct Diagnostic final : public DiagnosticInfo
{
private:
    static DiagnosticKind Kind()
    {
        static DiagnosticKind K = static_cast<DiagnosticKind>(getNextAvailablePluginDiagnosticKind());
        return K;
    }

    Diagnostic(const DiagnosticLocation& Location, const StringRef Message) :
        DiagnosticInfo(Kind(), SEVERITY), Location{Location}, Message{Message.str()} {}

    DiagnosticLocation Location;
    std::string Message;

public:
    static Diagnostic Create(const Function& F, StringRef Message)
    {
        DiagnosticLocation Loc(F.getSubprogram());
        return Diagnostic{Loc, Message};
    }

    static Diagnostic Create(const Instruction& I, StringRef Message)
    {
        DiagnosticLocation Loc(I.getDebugLoc());
        return Diagnostic{Loc, Message};
    }

    static Diagnostic Create(const DiagnosticLocation& Loc, StringRef Message)
    {
        return Diagnostic{Loc, Message};
    }

    static Diagnostic Create(StringRef Message)
    {
        DiagnosticLocation Loc{};
        return Diagnostic{Loc, Message};
    }

    void print(DiagnosticPrinter& Printer) const override
    {
        if (Location.isValid())
        {
            Printer << Location << ": ";
        }
        Printer << Message;
    }
};

using DiagnosticNote = Diagnostic<DiagnosticSeverity::DS_Note>;
using DiagnosticWarning = Diagnostic<DiagnosticSeverity::DS_Warning>;
using DiagnosticError = Diagnostic<DiagnosticSeverity::DS_Error>;

// A RAII helper for emitting a buffered diagnostic using ostream-style formatting.
// The diagnostic is emitted once the writer is destructed.
template <DiagnosticSeverity Severity>
class DiagnosticWriter
{
public:
    DiagnosticWriter(const Function& F)
        : Context{F.getContext()}
        , Location{F.getSubprogram()}
    {
        Message.reserve(1024);
    }

    DiagnosticWriter(const Instruction& I)
        : Context{I.getContext()}
        , Location{I.getDebugLoc()}
    {
        Message.reserve(1024);
    }

    DiagnosticWriter(LLVMContext& Context, const DiagnosticLocation& Loc)
        : Context{Context}
        , Location{Loc}
    {
        Message.reserve(1024);
    }

    DiagnosticWriter(LLVMContext& Context)
        : Context{Context}
    {
        Message.reserve(1024);
    }

    ~DiagnosticWriter()
    {
        Context.diagnose(Diagnostic<Severity>::Create(Location, Message));
    }

    template<typename T>
    DiagnosticWriter& operator << (T&& Value)
    {
        SS << std::forward<T>(Value);
        return *this;
    }

private:
    DiagnosticWriter(const DiagnosticWriter&) = delete;
    DiagnosticWriter(DiagnosticWriter&&) = delete;
    DiagnosticWriter& operator = (const DiagnosticWriter&) = delete;
    DiagnosticWriter& operator = (DiagnosticWriter&&) = delete;

    LLVMContext& Context;
    DiagnosticLocation Location{};
    std::string Message;
    raw_string_ostream SS{Message};
};

using Note = DiagnosticWriter<DiagnosticSeverity::DS_Note>;
using Warning = DiagnosticWriter<DiagnosticSeverity::DS_Warning>;
using Error = DiagnosticWriter<DiagnosticSeverity::DS_Error>;

} // llvm::AutoRTFM

