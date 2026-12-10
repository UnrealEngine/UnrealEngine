// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFM/Defines.h"
#include "Misc/AssertionMacros.h"
#include "CoreTypes.h"
#include "TestUtils/TickQueue.h"
 
#include "Command.h"
#include "TInputTarget.h"
#include "VerseVM/VVMCoroutine.h"

namespace CmdRunner {

enum class ExecuteFunctionReturnCode
{
    Ok,
    NotifyPosition,
    NotifyTriggeringFunction,
    WarningPosition,
    WarnWrongArguments,
    ErrorsPosition,
    ErrorVerseFunctionNotFound,
    ErrorInvalidTarget,
    ErrorInRuntime,
    ErrorUClassNotFound,
    ErrorFunctionNotFound,
    ErrorVerseFunctionListEmpty,
};

struct ExecuteFunctionResult
{
    using ReturnCode = ExecuteFunctionReturnCode;

    ReturnCode Code;
    uLang::CUTF8String ResultString;

    bool IsOk() const { return Code == ReturnCode::Ok; }
    bool IsNotification() const { return ReturnCode::NotifyPosition < Code && Code < ReturnCode::WarningPosition; }
    bool IsWarning() const { return ReturnCode::WarningPosition < Code && Code < ReturnCode::ErrorsPosition; }
    bool IsError() const { return Code > ReturnCode::ErrorsPosition; }
};

struct AUTORTFM_DISABLE ExecuteFunctionContext : public ProjectCommandContext
{
    ExecuteFunctionContext(const uLang::TSRef<ProjectContext>& PrjCtx, uLang::TArray<TInputTarget>&& UserTargets)
        : ProjectCommandContext(PrjCtx), _UserTargets(uLang::Move(UserTargets))
    {
    }

    ExecuteFunctionContext(const uLang::TSRef<ProjectContext>& PrjCtx, const uLang::CUTF8String& String)
        : ExecuteFunctionContext(PrjCtx, GenerateInputTargets(String, PrjCtx->GetProgramBuilder()))
    {
    }

    uLang::TArray<CmdRunner::TInputTarget> _UserTargets;
};

class AUTORTFM_DISABLE ExecuteFunctionCommand : public TCommand<ExecuteFunctionCommand>
{
public:
    using TPrintFunction = void (*)(const CmdRunner::ExecuteFunctionResult&);

    static constexpr const char* NAME = "do";
    static constexpr const char* DESCRIPTION =
        "Triggers a function from a verse vproject by name(arguments). /do can be omitted.";

    using Context = ExecuteFunctionContext;

    ExecuteFunctionCommand(TPrintFunction PrintFunction) : _PrintFunction(PrintFunction) {}

    RunResult Invoke(uLang::TSRef<CommandContext>& RunContext) override;

    uLang::CUTF8String GetHelp() const override
    {
        return {"%s Examples:\n"
                "\t/do Foo()\n"
                "\tBar()\n"
                "\tFoobar(1, 2.0, \\\"test\\\")",
                GetDescription().AsCString()};
    }

    static FTickQueue CallsToTick;

private:
    static ExecuteFunctionResult InvokeFunction(const CmdRunner::FunctionToCall& VerseFunction,
                                                const uLang::TArray<CmdRunner::VerseArgument>& Arguments);

    static ExecuteFunctionResult InvokeFunctionWithContentScope(TSharedRef<verse::FContentScope> ContentScope,
                                                                const CmdRunner::FunctionToCall& VerseFunction,
                                                                const uLang::TArray<CmdRunner::VerseArgument>& Arguments);

private:
    TPrintFunction _PrintFunction;
};
}
