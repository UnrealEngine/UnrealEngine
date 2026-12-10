// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "VerseVM/VVMNames.h"
#include "AutoRTFM/Defines.h"
#include "uLang/Common/Text/UTF8String.h"

#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SolFileSystemBroker.h"
#include "uLang/Toolchain/ModularFeatureManager.h"
#include "uLang/SourceProject/SourceProjectWriter.h"

#include "CProgramBuilder.h"
#include "CVerseScriptVstFilter.h"
#include "TInternalVProject.h"
#include "IVerseNativeModule.h"
#include "VerseInteropTypes.h"

#include "Modules/ModuleManager.h"

namespace CmdRunner
{

class AUTORTFM_DISABLE ProjectContext : public uLang::CSharedMix
{
public:
    ProjectContext(uLang::TModularFeatureRegHandle<CVerseScriptVstFilter>&& VstFilterHandler,
                   CProgramBuilder&& ProgramBuilder)
        : _VstFilterHandler(uLang::Move(VstFilterHandler)), _ProgramBuilder(uLang::Move(ProgramBuilder))
    {
        ensure(_ProgramBuilder.IsValid());
        ensure(_FileSystem.IsValid());
    }

    bool OpenInternalProject(const uLang::CUTF8String& VerseFilePath)
    {
        CmdRunner::TInternalVProject InternalVProject(VerseFilePath);
        if (InternalVProject.IsConfigured())
        {
            _ProjectSource = CreateProject(InternalVProject.GetVProjectPath());
            if (IsProjectValid())
            {
                InternalVProject.AddSnippetToProject(GetProject(), _FileSystem);
            }            
        }
        return IsProjectValid();
    }

    bool OpenProject(const uLang::CUTF8String& ProjectPath) 
    {
        _ProjectSource = CreateProject(ProjectPath);
        return IsProjectValid();
    }

    bool IsProjectValid() const { return _ProjectSource.IsValid(); }

    const uLang::CUTF8String& GetProjectPath() const { return _ProjectPath; }
    const uLang::TSRef<uLang::CSourceProject>& GetProject() const { return _ProjectSource.AsRef(); }
    const CVerseScriptVstFilter& GetVstFilterHandler() const { return *_VstFilterHandler; }
    CProgramBuilder& GetProgramBuilder() { return _ProgramBuilder; }

    bool BuildProject() 
    {
        _VstFilterHandler->ResetVerseFunctions();
        if (IsProjectValid())
        {
            return _ProgramBuilder.BuildSourceProject(GetProject()); 
        }
        return IsProjectValid();
    }

private:
    uLang::TSPtr<uLang::CSourceProject> CreateProject(const uLang::CUTF8String& ProjectPath)
    {
        _ProjectPath = ProjectPath;
        if (_FileSystem->DoesFileExist(_ProjectPath.AsCString()))
        {
            uLang::TSRef<uLang::CSourceProject> Project = uLang::TSRef<uLang::CSourceFileProject>::New(
                _ProjectPath, _FileSystem, _ProgramBuilder.GetBuildContext()._Diagnostics);

            InjectVNIPackagesIntoProject(Project);
            return Project;
        }
        else
        {
            return {};
        }
    }

    // The compiler needs absolute package directories. Where BaseDir() is empty (consoles) the path stays relative, so the
    // platform file manager maps it onto its mount (host:/ or rom:/) instead. -VerseBaseDir gives the base where that
    // mapping can't (some platforms lowercase it), as in SolarisModule.
    static FString VniVerseDirectory(const FString& VerseDirectoryPath)
    {
        FString Directory = FPaths::ConvertRelativePathToFull(VerseDirectoryPath);
        if (!FPaths::IsRelative(Directory))
        {
            return Directory;
        }
        FString VerseBaseDir;
        if (FParse::Value(FCommandLine::Get(), TEXT("VerseBaseDir="), VerseBaseDir))
        {
            return FPaths::ConvertRelativePathToFull(VerseBaseDir, VerseDirectoryPath);
        }
        return IFileManager::Get().ConvertToAbsolutePathForExternalAppForRead(*Directory);
    }

    void InjectVNIPackagesIntoProject(uLang::TSRef<uLang::CSourceProject> Project)
    {
        using namespace ::Verse::Names;

        // Query all VNI packages from VerseNativeModule and insert them into the source project
        IVerseNativeModule& VerseNativeModule = IVerseNativeModule::Get();
        const TArray<const FVniPackageDesc*> AllVNIPackages = VerseNativeModule.GetAllVniPackages();
        for (const FVniPackageDesc* VNIPackageDesc : AllVNIPackages)
        {
            // Convert VNI package descriptor to Verse toolchain package descriptor
            const uLang::SPackageDesc PackageDesc{
                ._Name = FULangConversionUtils::TCharToULangStr(*GetVersePackageNameForVni(
                    FStringView(VNIPackageDesc->Name.MountPointName), FStringView(VNIPackageDesc->Name.CppModuleName))),
                ._PublicName = "",
                ._DirPath = FULangConversionUtils::FStringToULangStr(VniVerseDirectory(VNIPackageDesc->VerseDirectoryPath)),
                ._FilePaths = {},
                ._Settings =
                    {
                        ._VersePath = FULangConversionUtils::TCharToULangStr(VNIPackageDesc->VersePath),
                        ._VerseScope = uLang::EVerseScope(VNIPackageDesc->VerseScope),
                        ._Role = uLang::EPackageRole::Source,
                        ._VerseVersion = {},
                        ._UploadedAtFNVersion = {},
                        ._bTreatModulesAsImplicit = false,
                        ._DependencyPackages = {},
                        ._VniDestDir = FULangConversionUtils::TCharToULangStr(VNIPackageDesc->Name.CppModuleName),
                        ._bAllowExperimental = true,
                        ._bEnableVNI = VNIPackageDesc->bEnableVNI,
                    },
            };

            // Insert package descriptor into project
            uLang::CSourceProject::SPackage& Package = Project->_Packages.AddDefaulted_GetRef();
            Package._Package = uLang::TSRef<uLang::CSourceFilePackage>::New(
                PackageDesc, _FileSystem, _ProgramBuilder.GetBuildContext()._Diagnostics);
            for (const FVniPackageName& DependencyName :
                 MakeArrayView(VNIPackageDesc->Dependencies, static_cast<size_t>(VNIPackageDesc->NumDependencies)))
            {
                Package._Package->AddDependencyPackage(
                    FULangConversionUtils::TCharToULangStr(*GetVersePackageNameForVni(
                        FStringView(DependencyName.MountPointName), FStringView(DependencyName.CppModuleName))));
            }
        }

        // The VerseSimulationMetadata module defines basic attributes like `editable`
        // These are required for subsequent compilation to succeed
        // We need to load it explicitly here because VerseCLR does not use
        // the SolarisLoadCompiler module mechanism which would load it automatically
#if WITH_VERSE_BPVM
        FModuleManager::LoadModuleChecked<IModuleInterface>(FName(TEXT("VerseSimulationMetadata")));
#endif
    }

private:
    uLang::TSRef<uLang::IFileSystem> _FileSystem = uLang::TSRef<FSolFileSystemBroker>::New();
    uLang::TModularFeatureRegHandle<CVerseScriptVstFilter> _VstFilterHandler;
    CProgramBuilder _ProgramBuilder;

    uLang::CUTF8String _ProjectPath;
    uLang::TSPtr<uLang::CSourceProject> _ProjectSource;
};

}
