// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AllCommands.h"
#include "AutoRTFM/Defines.h"

namespace CmdRunner
{
class AUTORTFM_DISABLE CommandsStorage
{
    struct CommandInfo
    {
        uLang::CUTF8String Name;
        uLang::TSRef<Command> Object;
    };

public:
    template <typename T, typename... TArgs>
    AUTORTFM_INFER void Insert(TArgs&&... Args)
    {
        _Commands.Add(CreateCommandInfo<T>(uLang::ForwardArg<TArgs>(Args)...));
    }

    template <typename T, typename... TArgs>
    AUTORTFM_INFER RunResult Invoke(TArgs&&... Args)
    {
        uLang::TSRef<Command::Context> Ctx = uLang::TSRef<typename T::Context>::New(uLang::ForwardArg<TArgs>(Args)...);
        uLang::TSRef<Command> Cmd = Find<T>();
        ensure(Cmd.IsValid());
        ensure(Cmd->IsContextValid(Ctx));
        return Cmd->Invoke(Ctx);
    }

    RunResult InvokeFromString(const uLang::CUTF8String& Name, const uLang::TSRef<ProjectContext>& ProjectContext,
                               const uLang::CUTF8String& String)
    {
        uLang::CUTF8String ContextArgument = String;
        uLang::TSPtr<Command> Cmd = FindOrNull(Name);
        if (!Cmd.IsValid())
        {
            ContextArgument = Name;
            Cmd = Find<UnknownCommand>();
        }
        uLang::TSRef<Command::Context> Ctx = Cmd->CreateContextFromString(ProjectContext, ContextArgument);
        ensure(Cmd->IsContextValid(Ctx));
        return Cmd->Invoke(Ctx);
    }

    template <typename T> uLang::TSRef<Command> Find() 
    { 
        return Find(T::NAME);
    }

    uLang::TSRef<Command> Find(const uLang::CUTF8String& Name)
    {
        uLang::TSPtr<Command> Cmd = FindOrNull(Name);
        ensure(Cmd.IsValid());
        return Cmd.AsRef();
    }

    uLang::TSPtr<Command> FindOrNull(const uLang::CUTF8String& Name)
    {
        for (const CommandInfo& CommandInfo : _Commands)
        {
            if (CommandInfo.Name == Name)
            {
                return CommandInfo.Object;
            }
        }
        return nullptr;
    }

    template <typename ForEachFunction>
    void ForEachCommand(ForEachFunction Function)
    {
        for (const CommandInfo& CommandInfo : _Commands)
        {
            if (!Function(CommandInfo.Object))
            {
                return;
            }
        }
    }

private:

    template <typename T, typename... TArgs>
    AUTORTFM_INFER CommandInfo CreateCommandInfo(TArgs&&... Args)
    {
        return CommandInfo{T::NAME, uLang::TSRef<T>::New(uLang::ForwardArg<TArgs>(Args)...)};
    }

private:
    TArray<CommandInfo> _Commands;
};

}
