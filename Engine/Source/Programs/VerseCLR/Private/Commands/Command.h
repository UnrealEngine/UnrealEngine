// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFM/Defines.h"
#include "ProjectContext.h"
#include "LoggableObject.h"

namespace CmdRunner
{
enum class RunResult
{
    Ok = 0,
    InvalidArguments,
    ProjectDoesNotExist,
    FunctionDoesNotExist,
    InvalidProject,
    CompilationFailed,
    ErrorInExecute,
    Max,
};

struct AUTORTFM_DISABLE CommandContext : public uLang::CSharedMix
{
    virtual ~CommandContext() = default;
    virtual bool IsValid() { return true; }
};

struct AUTORTFM_DISABLE ProjectCommandContext : public CommandContext
{
    ProjectCommandContext(const uLang::TSRef<ProjectContext>& ProjectContext, const uLang::CUTF8String& /* String */)
        : ProjectCommandContext(ProjectContext)
    {
    }

    ProjectCommandContext(const uLang::TSRef<ProjectContext>& PrjCtx) : _ProjectContext(PrjCtx) {}

    bool IsValid() override { return _ProjectContext.IsValid(); }

    uLang::TSRef<ProjectContext> _ProjectContext;
};

struct AUTORTFM_DISABLE SetCommandContext : public ProjectCommandContext
{
    SetCommandContext(const uLang::TSRef<ProjectContext>& ProjectContext, bool bEnabled)
        : ProjectCommandContext(ProjectContext), _bEnable(bEnabled)
    {
    }

    SetCommandContext(const uLang::TSRef<ProjectContext>& ProjectContext,
        const uLang::CUTF8String& String)
        : ProjectCommandContext(ProjectContext), _bEnable(IsEnabled(String))
    {
    }

    static bool IsEnabled(const uLang::CUTF8String& String)
    {
        // Added \0 because String.ToStringView().IsEqualCaseIndependent calculates trailing zero as +1 into string
        // length.
        return String.IsEmpty() ||
               String.ToStringView().IsEqualCaseIndependent("1\0") ||
               String.ToStringView().IsEqualCaseIndependent("y\0") ||
               String.ToStringView().IsEqualCaseIndependent("true\0") ||
               String.ToStringView().IsEqualCaseIndependent("yes\0");
    }

    bool _bEnable = false;
};

class AUTORTFM_DISABLE Command : public uLang::CSharedMix
{
public:
    enum class Type
    {
        Action = 0,
        Configuration = 1,
    };

    enum class Access 
    {
        None = 0,
        Interactive = 1 << 0,
        CommandLine = 1 << 1,
        Any = Interactive | CommandLine,
    };

    using Context = CommandContext;
    virtual ~Command() = default;
    virtual RunResult Invoke(uLang::TSRef<CommandContext>& Context) = 0;
    virtual bool IsContextValid(uLang::TSRef<CommandContext>& Context)
    { 
        return Context.IsValid() && Context->IsValid();
    }
    virtual uLang::TSRef<CommandContext> CreateContextFromString(const uLang::TSRef<ProjectContext>& ProjectContext,
                                                         const uLang::CUTF8String& /*Arguments*/)
    {
        return uLang::TSRef<ProjectCommandContext>::New(ProjectContext);
    }
    virtual uLang::CUTF8String GetHelp() const
    { 
        return GetDescription();
    }

    virtual uLang::CUTF8String GetDescription() const = 0;
    virtual uLang::CUTF8String GetName() const = 0;
    virtual Access GetAccessLevel() const { return Access::Any; }
    virtual Type GetType() const { return Type::Action; }

    bool CheckAccess(Access y) const
    {
        return (static_cast<int>(GetAccessLevel()) & static_cast<int>(y)) != 0;
    }

    bool IsInteractiveAccess() const { return CheckAccess(Access::Interactive); }
    bool IsCommandLineAccess() const { return CheckAccess(Access::CommandLine); }
    bool IsAnyAccess() const {return CheckAccess(Access::Any); }
    bool IsActionCommand() { return GetType() == Type::Action; }
};

template <typename T>
class AUTORTFM_DISABLE TCommand : public Command
{
public:
    using Context = ProjectCommandContext;

    bool IsContextValid(uLang::TSRef<CommandContext>& RunContext) override final
    {
        return Command::IsContextValid(RunContext) && RunContext.As<typename T::Context>() != nullptr;
    }

    uLang::TSRef<CommandContext> CreateContextFromString(const uLang::TSRef<ProjectContext>& ProjectContext,
                                                         const uLang::CUTF8String& String) override final
    {
        return uLang::TSRef<typename T::Context>::New(ProjectContext, String);
    }

    uLang::CUTF8String GetName() const override final { return T::NAME; }
    uLang::CUTF8String GetDescription() const override { return T::DESCRIPTION; };
};

template <typename T>
class AUTORTFM_DISABLE TLoggableCommand : public TCommand<T>, public LoggableObject
{
public:
    using LoggableObject::LoggableObject;
};
}
