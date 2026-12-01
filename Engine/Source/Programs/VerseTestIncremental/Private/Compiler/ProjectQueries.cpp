// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/ProjectQueries.h"

#include "QueryEngine/FileQueries.h"
#include "QueryEngine/QueryRegistry.h"

#include "Memory/MemoryView.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Common/Text/UTF8StringView.h"
#include "uLang/Diagnostics/Diagnostics.h"
#include "uLang/SourceProject/SourceFileProject.h"

// 1 - initial version
static const FQueryRegistration GProjectLayoutQueryRegistration(&ProjectLayoutQuery, "ProjectLayoutQuery", 1);
// 1 - initial version
static const FQueryRegistration GPackageLayoutQueryRegistration(&PackageLayoutQuery, "PackageLayoutQuery", 1);

// As the uLang::CSourceFileProject constructor that takes a project file path
void ProjectLayoutQuery(IQueryContext& Context, TOutputHandle<FProjectLayout> OutHandle, uLang::CUTF8String ProjectPath)
{
	FProjectLayout Layout;
	const uLang::TSRef<uLang::CDiagnostics> Diagnostics = uLang::TSRef<uLang::CDiagnostics>::New();

	const TQueryHandleUntyped Contents = Context.ReadFile(ProjectPath);
	if (Contents.IsEmpty())
	{
		Diagnostics->AppendGlitch({uLang::EDiagnostic::ErrSystem_CannotReadText,
			uLang::CUTF8String("Unable to read project file `%s`.", *ProjectPath)});
	}
	else
	{
		const FMemoryView Bytes = Contents.GetBytes();
		const uLang::CUTF8StringView Text(static_cast<const char*>(Bytes.GetData()), static_cast<size_t>(Bytes.GetSize()));

		uLang::SProjectDesc ProjectDesc;
		if (!uLang::CSourceFileProject::ParseProjectDesc(Text, ProjectDesc))
		{
			Diagnostics->AppendGlitch({uLang::EDiagnostic::ErrSyntax_MalformedProjectFile,
				uLang::CUTF8String("Cannot parse contents of project file `%s`.", *ProjectPath)});
		}
		else
		{
			const uLang::CUTF8String ProjectDirectory = uLang::FilePathUtils::GetDirectory(ProjectPath);
			for (const uLang::SPackageRef& PackageRef : ProjectDesc._Packages)
			{
				if (!PackageRef._Build)
				{
					continue;
				}

				if (!PackageRef._Desc)
				{
					// Not supported yet: the package's settings would come from its package file.
					Diagnostics->AppendGlitch({uLang::EDiagnostic::ErrSyntax_MalformedProjectFile,
						uLang::CUTF8String("Project file `%s` names a package by its package file, which is not supported.", *ProjectPath)});
					continue;
				}

				uLang::SPackageDesc Desc = *PackageRef._Desc;
				Desc._DirPath = uLang::FilePathUtils::NormalizePath(uLang::FilePathUtils::ConvertRelativePathToFull(Desc._DirPath, ProjectDirectory));
				if (Desc._Settings._VniDestDir)
				{
					Desc._Settings._VniDestDir = uLang::FilePathUtils::NormalizePath(uLang::FilePathUtils::ConvertRelativePathToFull(*Desc._Settings._VniDestDir, ProjectDirectory));
				}

				Layout.Packages.Add(Context.Execute(PackageLayoutQuery, MoveTemp(Desc), PackageRef._ReadOnly));
			}
		}
	}

	for (const uLang::TSRef<uLang::SGlitch>& Glitch : Diagnostics->GetGlitches())
	{
		Layout.Glitches.Add(MakeGlitchRecord(*Glitch));
	}

	OutHandle.Finalize(MoveTemp(Layout));
}

void PackageLayoutQuery(IQueryContext& Context, TOutputHandle<FPackageLayout> OutHandle, uLang::SPackageDesc Desc, bool bReadOnly)
{
	if (!Desc._FilePaths.IsSet())
	{
		const FDirectoryListing* Listing = Context.ListDirectory(Desc._DirPath, /*bRecurse =*/true).Get();
		if (Listing == nullptr)
		{
			OutHandle.FinalizeEmpty();
			return;
		}

		// Only the files a package looks at, so that other files do not change the layout.
		uLang::TArray<uLang::CUTF8String> FilePaths;
		for (const FDirectoryEntry& Entry : Listing->Entries)
		{
			if (!Entry.bIsDirectory
				&& (uLang::CSourceFileProject::IsSnippetFile(Entry.Name)
					|| uLang::CSourceFileProject::IsModuleFile(Entry.Name)
					|| uLang::CSourceFileProject::IsPackageFile(Entry.Name)))
			{
				FilePaths.Add(uLang::FilePathUtils::CombinePaths(Entry.DirPath, Entry.Name));
			}
		}
		Desc._FilePaths = MoveTemp(FilePaths);
	}

	OutHandle.Finalize(FPackageLayout{MoveTemp(Desc), bReadOnly});
}
