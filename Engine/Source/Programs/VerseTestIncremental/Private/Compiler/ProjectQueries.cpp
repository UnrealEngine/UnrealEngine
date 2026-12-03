// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/ProjectQueries.h"

#include "QueryEngine/FileQueries.h"
#include "QueryEngine/QueryRegistry.h"

#include "Memory/MemoryView.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Containers/Map.h"
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Common/Text/Unicode.h"
#include "uLang/Common/Text/UTF8StringView.h"
#include "Compiler/Inc/Diagnostics/Diagnostics.h"
#include "Compiler/Inc/HostServices/FileSystem.h"
#include "Compiler/Inc/SourceProject/SourceFileProject.h"
#include "Compiler/Inc/SourceProject/SourceProject.h"
#include "Compiler/Inc/SourceProject/UploadedAtFNVersion.h"

// 1 - initial version
// 2 - a package's settings, files and dialect are each behind their own handle
static const FQueryRegistration GProjectLayoutQueryRegistration(&ProjectLayoutQuery, "ProjectLayoutQuery", 2);
// 1 - initial version
// 2 - a directory that cannot be enumerated has no files, instead of an empty output
static const FQueryRegistration GPackageFilesQueryRegistration(&PackageFilesQuery, "PackageFilesQuery", 2);
// 1 - initial version
// 2 - each module is behind its own handle
// 3 - takes the package's settings and files handles
static const FQueryRegistration GPackageModulesQueryRegistration(&PackageModulesQuery, "PackageModulesQuery", 3);

// As CSourceProject::ComputePackageDialects of a build that is not BPVerse
static TArray<VerseInc::EVerseDialect> ComputePackageDialects(const TArray<FPackageSettings>& Packages)
{
	uLang::TMap<uLang::CUTF8String, int32_t> IndexByName;
	for (int32 Index = 0; Index < Packages.Num(); ++Index)
	{
		IndexByName.Insert(Packages[Index].Name, Index);
	}

	// A package is BPVerse if its settings say so or any package it depends on is.
	// A package reached again while its own dependencies are being resolved adds nothing to that resolution.
	enum class EState : uint8 { Unresolved, Resolving, Standard, BPVerse };
	TArray<EState> States;
	States.SetNumZeroed(Packages.Num());
	auto Resolve = [&Packages, &IndexByName, &States](int32 Index, auto& ResolveFn) -> bool
	{
		if (States[Index] != EState::Unresolved)
		{
			return States[Index] == EState::BPVerse;
		}
		States[Index] = EState::Resolving;
		const VerseInc::CSourcePackage::SSettings& Settings = Packages[Index].Settings;
		bool bBPVerse = Settings._Dialect == VerseInc::EVerseDialect::BPVerse;
		for (int32_t DependencyIndex = 0; !bBPVerse && DependencyIndex < Settings._DependencyPackages.Num(); ++DependencyIndex)
		{
			if (const int32_t* Dependency = IndexByName.Find(Settings._DependencyPackages[DependencyIndex]))
			{
				bBPVerse = ResolveFn(*Dependency, ResolveFn);
			}
		}
		States[Index] = bBPVerse ? EState::BPVerse : EState::Standard;
		return bBPVerse;
	};

	TArray<VerseInc::EVerseDialect> Dialects;
	for (int32 Index = 0; Index < Packages.Num(); ++Index)
	{
		Dialects.Add(Resolve(Index, Resolve) ? VerseInc::EVerseDialect::BPVerse : VerseInc::EVerseDialect::Standard);
	}
	return Dialects;
}

// As the VerseInc::CSourceFileProject constructor that takes a project file path
void ProjectLayoutQuery(IQueryContext& Context, TOutputHandle<FProjectLayout> OutHandle, uLang::CUTF8String ProjectPath)
{
	FProjectLayout Layout;
	TArray<FPackageSettings> PackageSettings;
	const uLang::TSRef<VerseInc::CDiagnostics> Diagnostics = uLang::TSRef<VerseInc::CDiagnostics>::New();

	const TQueryHandleUntyped Contents = Context.ReadFile(ProjectPath);
	if (Contents.IsEmpty())
	{
		Diagnostics->AppendGlitch({VerseInc::EDiagnostic::ErrSystem_CannotReadText,
			uLang::CUTF8String("Unable to read project file `%s`.", *ProjectPath)});
	}
	else
	{
		const FMemoryView Bytes = Contents.GetBytes();
		const uLang::CUTF8StringView Text(static_cast<const char*>(Bytes.GetData()), static_cast<size_t>(Bytes.GetSize()));

		VerseInc::SProjectDesc ProjectDesc;
		if (!VerseInc::CSourceFileProject::ParseProjectDesc(Text, ProjectDesc))
		{
			Diagnostics->AppendGlitch({VerseInc::EDiagnostic::ErrSyntax_MalformedProjectFile,
				uLang::CUTF8String("Cannot parse contents of project file `%s`.", *ProjectPath)});
		}
		else
		{
			const uLang::CUTF8String ProjectDirectory = uLang::FilePathUtils::GetDirectory(ProjectPath);
			for (const VerseInc::SPackageRef& PackageRef : ProjectDesc._Packages)
			{
				if (!PackageRef._Build)
				{
					continue;
				}

				if (!PackageRef._Desc)
				{
					// Not supported yet: the package's settings would come from its package file.
					Diagnostics->AppendGlitch({VerseInc::EDiagnostic::ErrSyntax_MalformedProjectFile,
						uLang::CUTF8String("Project file `%s` names a package by its package file, which is not supported.", *ProjectPath)});
					continue;
				}

				const VerseInc::SPackageDesc& Desc = *PackageRef._Desc;

				FPackageSettings Package;
				Package.Name = Desc._Name;
				Package.PublicName = Desc._PublicName;
				Package.DirPath = uLang::FilePathUtils::NormalizePath(uLang::FilePathUtils::ConvertRelativePathToFull(Desc._DirPath, ProjectDirectory));
				Package.Settings = Desc._Settings;
				if (Package.Settings._VniDestDir)
				{
					Package.Settings._VniDestDir = uLang::FilePathUtils::NormalizePath(uLang::FilePathUtils::ConvertRelativePathToFull(*Package.Settings._VniDestDir, ProjectDirectory));
				}
				Package.bReadOnly = PackageRef._ReadOnly;

				FProjectPackage& LayoutPackage = Layout.Packages.AddDefaulted_GetRef();
				if (Desc._FilePaths.IsSet())
				{
					// The project file names the files
					FPackageFiles Files;
					for (const uLang::CUTF8String& FilePath : *Desc._FilePaths)
					{
						Files.FilePaths.Add(FilePath);
					}
					const TOutputHandle<FPackageFiles> FilesHandle = Context.CreateHandle<FPackageFiles>();
					FilesHandle.Finalize(MoveTemp(Files));
					LayoutPackage.Files = FilesHandle;
				}
				else
				{
					LayoutPackage.Files = Context.Execute(PackageFilesQuery, Package.DirPath);
				}
				PackageSettings.Add(MoveTemp(Package));
			}
		}
	}

	const TArray<VerseInc::EVerseDialect> Dialects = ComputePackageDialects(PackageSettings);
	for (int32 Index = 0; Index < PackageSettings.Num(); ++Index)
	{
		const TOutputHandle<FPackageSettings> SettingsHandle = Context.CreateHandle<FPackageSettings>();
		SettingsHandle.Finalize(MoveTemp(PackageSettings[Index]));
		Layout.Packages[Index].Settings = SettingsHandle;

		const TOutputHandle<FPackageDialect> DialectHandle = Context.CreateHandle<FPackageDialect>();
		DialectHandle.Finalize(FPackageDialect{Dialects[Index]});
		Layout.Packages[Index].Dialect = DialectHandle;
	}

	for (const uLang::TSRef<VerseInc::SGlitch>& Glitch : Diagnostics->GetGlitches())
	{
		Layout.Glitches.Add(MakeGlitchRecord(*Glitch));
	}

	OutHandle.Finalize(MoveTemp(Layout));
}

void PackageFilesQuery(IQueryContext& Context, TOutputHandle<FPackageFiles> OutHandle, uLang::CUTF8String DirPath)
{
	// As CSourceFilePackage::GatherPackageSourceFiles, a directory that cannot be enumerated is a package with no files.
	FPackageFiles Files;
	const FDirectoryListing* Listing = Context.ListDirectory(DirPath, /*bRecurse =*/true).Get();
	if (Listing == nullptr)
	{
		OutHandle.Finalize(MoveTemp(Files));
		return;
	}

	// Only the files a package looks at, so that other files do not change the output.
	for (const FDirectoryEntry& Entry : Listing->Entries)
	{
		if (!Entry.bIsDirectory
			&& (VerseInc::CSourceFileProject::IsSnippetFile(Entry.Name)
				|| VerseInc::CSourceFileProject::IsModuleFile(Entry.Name)
				|| VerseInc::CSourceFileProject::IsPackageFile(Entry.Name)))
		{
			Files.FilePaths.Add(uLang::FilePathUtils::CombinePaths(Entry.DirPath, Entry.Name));
		}
	}

	OutHandle.Finalize(MoveTemp(Files));
}

VerseInc::SPackageDesc MakePackageDesc(const FPackageSettings& Settings, const FPackageFiles& Files)
{
	VerseInc::SPackageDesc Desc;
	Desc._Name = Settings.Name;
	Desc._PublicName = Settings.PublicName;
	Desc._DirPath = Settings.DirPath;
	Desc._Settings = Settings.Settings;

	uLang::TArray<uLang::CUTF8String> FilePaths;
	for (const uLang::CUTF8String& FilePath : Files.FilePaths)
	{
		FilePaths.Add(FilePath);
	}
	Desc._FilePaths = MoveTemp(FilePaths);
	return Desc;
}

// As Private::CaselessLessThan of the toolchain
static bool CaselessLessThan(const uLang::CUTF8String& Lhs, const uLang::CUTF8String& Rhs)
{
	for (int32_t Index = 0; Index < Lhs.ByteLen() && Index < Rhs.ByteLen(); ++Index)
	{
		const uLang::UTF8Char UnitA = uLang::CUnicode::ToLower_ASCII(Lhs[Index]);
		const uLang::UTF8Char UnitB = uLang::CUnicode::ToLower_ASCII(Rhs[Index]);
		if (UnitA != UnitB)
		{
			return UnitA < UnitB;
		}
	}
	return Lhs.ByteLen() < Rhs.ByteLen();
}

// The layout of Module and the modules in it, ordered as CToolchain::FillInVst orders them
static TQueryHandle<FModuleLayout> MakeModuleLayout(IQueryContext& Context, const VerseInc::CSourceModule& Module, bool bSortFiles, bool bSortSubmodules)
{
	uLang::TSRefArray<VerseInc::ISourceSnippet> Snippets = Module._SourceSnippets;
	if (bSortFiles)
	{
		Snippets.Sort([](VerseInc::ISourceSnippet* A, VerseInc::ISourceSnippet* B) { return CaselessLessThan(A->GetPath(), B->GetPath()); });
	}

	uLang::TSRefArray<VerseInc::CSourceModule> Submodules = Module._Submodules;
	if (bSortSubmodules)
	{
		Submodules.Sort([](VerseInc::CSourceModule* A, VerseInc::CSourceModule* B) { return CaselessLessThan(A->GetFilePath(), B->GetFilePath()); });
	}

	FModuleLayout Layout;
	Layout.Name = Module.GetName();
	Layout.FilePath = Module.GetFilePath();
	for (const uLang::TSRef<VerseInc::ISourceSnippet>& Snippet : Snippets)
	{
		Layout.SnippetPaths.Add(Snippet->GetPath());
	}
	for (const uLang::TSRef<VerseInc::CSourceModule>& Submodule : Submodules)
	{
		Layout.Submodules.Add(MakeModuleLayout(Context, *Submodule, bSortFiles, bSortSubmodules));
	}

	const TOutputHandle<FModuleLayout> Handle = Context.CreateHandle<FModuleLayout>();
	Handle.Finalize(MoveTemp(Layout));
	return Handle;
}

void PackageModulesQuery(IQueryContext& Context, TOutputHandle<FPackageModules> OutHandle, TQueryHandle<FPackageSettings> Settings, TQueryHandle<FPackageFiles> Files, uint32 UploadedAtFNVersion)
{
	// The legacy package works the tree out from the file paths. Nothing is read through the file system.
	const uLang::TSRef<VerseInc::CDiagnostics> Diagnostics = uLang::TSRef<VerseInc::CDiagnostics>::New();
	const uLang::TSRef<VerseInc::CSourceFilePackage> SourcePackage = uLang::TSRef<VerseInc::CSourceFilePackage>::New(
		MakePackageDesc(*Settings.Get(), *Files.Get()), uLang::TSRef<VerseInc::CFileSystem>::New(), Diagnostics);

	const uint32 EffectiveVersion = SourcePackage->GetSettings().GetUploadedAtFNVersion(UploadedAtFNVersion);

	FPackageModules Modules;
	Modules.RootModule = MakeModuleLayout(Context, *SourcePackage->_RootModule,
		VerseInc::VerseFN::UploadedAtFNVersion::SortSourceFilesLexicographically(EffectiveVersion),
		VerseInc::VerseFN::UploadedAtFNVersion::SortSourceSubmodulesLexicographically(EffectiveVersion));

	if (SourcePackage->_Digest.IsSet())
	{
		Modules.DigestPath = SourcePackage->_Digest->_Snippet->GetPath();
	}

	for (const uLang::TSRef<VerseInc::SGlitch>& Glitch : Diagnostics->GetGlitches())
	{
		Modules.Glitches.Add(MakeGlitchRecord(*Glitch));
	}

	OutHandle.Finalize(MoveTemp(Modules));
}
