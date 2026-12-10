// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFM/Defines.h"
#include "TPrintCommand.h"
#include <ProfilingDebugging/ScopedTimers.h>
#include <VerseCLRLog.h>

namespace CmdRunner {

struct AUTORTFM_DISABLE OpenCommandContext : public ProjectCommandContext
{
    OpenCommandContext(const uLang::TSRef<ProjectContext>& PrjCtx, const uLang::CUTF8String& Path)
        : ProjectCommandContext(PrjCtx), _Path(MakePathRelativeToCwd(Path))
    {
    }

    static uLang::CUTF8String MakePathRelativeToCwd(const uLang::CUTF8String& Path)
    {
        static FString EnginePath = FPaths::LaunchDir();
        if (Path.IsEmpty() || IsMountPath(Path))
        {
            return Path;
        }
        // Relative paths are resolved against the launch directory; absolute ones are normalized, as before.
        return FULangConversionUtils::FStringToULangStr(
            FPaths::ConvertRelativePathToFull(EnginePath, FULangConversionUtils::ULangStrToFString(Path)));
    }

    // host:/... or rom:/... on a platform mount: already absolute there, and FPaths would treat it as relative and
    // prefix it. A drive letter (D:/...) is not a mount.
    static bool IsMountPath(const uLang::CUTF8String& Path)
    {
        const FString PathString = FULangConversionUtils::ULangStrToFString(Path);
        int32 Colon;
        return PathString.FindChar(TEXT(':'), Colon) && Colon > 1 && PathString.Mid(Colon + 1).StartsWith(TEXT("/"));
    }

    uLang::CUTF8String _Path;
};

class AUTORTFM_DISABLE OpenCommand : public TLoggableCommand<OpenCommand>
{
public:
    using Context = OpenCommandContext;
    static constexpr const char* NAME = "open";
    static constexpr const char* DESCRIPTION = "Open a vproject by a path to a .vproject file or to a .verse file.";

    using TLoggableCommand::TLoggableCommand;

    RunResult Invoke(uLang::TSRef<CommandContext>& RunContext) override
    {
        if (uLang::TSPtr<Context> ThisContext = RunContext.As<Context>())
        {
            auto& PrjCtx = ThisContext->_ProjectContext;
            bool bOpened = false;
            if (ThisContext->_Path.ToStringView().EndsWith(".verse"))
            {
                bOpened = PrjCtx->OpenInternalProject(ThisContext->_Path);
            }
            else if (ThisContext->_Path.ToStringView().EndsWith(".vproject"))
            {
                bOpened = PrjCtx->OpenProject(ThisContext->_Path);
            }
            else
            {
                Log(uLang::ELogVerbosity::Error, 
                    {"ERROR: Project path has to ends with .verse or .vproject.\n",
                     PrjCtx->GetProjectPath().AsCString()});
                return RunResult::InvalidArguments;
            }

            if (bOpened)
            {
                Log(uLang::ELogVerbosity::Log,
                    {"A vproject has opened from: %s", PrjCtx->GetProjectPath().AsCString()});

                FAutoScopedDurationTimer Timer;

                if (!PrjCtx->BuildProject())
                {
                    Log(uLang::ELogVerbosity::Error,
                        {"ERROR: Failed to build opened project: %s\n", PrjCtx->GetProjectPath().AsCString()});
                    return RunResult::CompilationFailed;
                }

                VerseCLRLog::AlwaysLog("Compiled in %f seconds", Timer.GetTime());

                return RunResult::Ok;
            }
            else
            {
                Log(uLang::ELogVerbosity::Error,
                    {"ERROR: Failed to find project at: %s\n", PrjCtx->GetProjectPath().AsCString()});
                return RunResult::ProjectDoesNotExist;
            }
        }
        return RunResult::InvalidArguments;
    }

    uLang::CUTF8String GetHelp() const override 
    { 
        return {
            "%s Opens VerseCLR\\TestPackage\\EmptyProject\\EmptyProject.vproject if a single verse file is provided.\n"
            "Examples\n "
            "\t/open myprj.vproject\n"
            "\t/open file.verse\n"
            "\t/open \"C:\\Folder\\file.verse\"",
            GetDescription().AsCString()}
            ;
    }

    Command::Type GetType() const override { return Command::Type::Configuration; }

private:
    uLang::CUTF8String _LastList;
};
}
