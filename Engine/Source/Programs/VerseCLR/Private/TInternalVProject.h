// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Misc/Paths.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/SourceProject/IFileSystem.h"
#include "uLang/SourceProject/SourceDataProject.h"
#include "uLang/SourceProject/SourceFileProject.h"
#include "uLang/SourceProject/SourceProject.h"
#include "uLang/SourceProject/SourceProject.h"

#include "ULangUEUtils.h"

namespace CmdRunner
{

class AUTORTFM_DISABLE TInternalVProject
{
public:
    explicit TInternalVProject(const uLang::CUTF8String& VerseFilePath)
        : _VerseFilePath(VerseFilePath), _ProjectDirectory(BuildProjectDirectory()) 
    {        
    }

    bool IsConfigured() { return _VerseFilePath.IsFilled(); }

    uLang::CUTF8String GetVProjectPath()
    {
        return _ProjectDirectory + "/" + GetProjectName() + ".vproject";
    }

    void AddSnippetToProject(const uLang::TSRef<uLang::CSourceProject>& Project,
                             const uLang::TSRef<uLang::IFileSystem>& FileSystem)
    {
        if (_VerseFilePath.IsFilled())
        {
            uLang::CUTF8String VerseFilePath(_VerseFilePath);
            uLang::TSRef<uLang::ISourceSnippet> Snippet =
                uLang::TSRef<uLang::CSourceFileSnippet>::New(uLang::Move(VerseFilePath), FileSystem);
            Project->AddSnippet(Snippet, GetPackageName(), _ProjectRootVersePath);
        }
    }

private:

    uLang::CUTF8String BuildProjectDirectory()
    {
       return FULangConversionUtils::FStringToULangStr(FPaths::ConvertRelativePathToFull(
            _EnginePath.AsCString(),
            GetEngineInPath().AsCString()));
    }

        const uLang::CUTF8String& GetEngineInPath() const
    {
       return _EngineInPath;
    }

    const uLang::CUTF8String& GetProjectName() const
    {
       return _ProjectName;
    }

    const uLang::CUTF8String& GetPackageName() const
    {
       return GetProjectName();
    }

private:
    uLang::CUTF8String _EngineInPath = "Engine/Source/Programs/VerseCLR/TestPackage/EmptyProject";
    uLang::CUTF8String _ProjectName = "EmptyProject";
    uLang::CUTF8String _EnginePath = FULangConversionUtils::FStringToULangStr(FPaths::RootDir());
    uLang::CUTF8String _ProjectRootVersePath = "/localhost/EmptyProject";
    uLang::CUTF8String _VerseFilePath;
    uLang::CUTF8String _ProjectDirectory;    
};

}
