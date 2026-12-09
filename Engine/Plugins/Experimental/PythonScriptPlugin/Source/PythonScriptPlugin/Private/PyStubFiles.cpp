// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PyStubFiles.h"

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformString.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Crc.h"
#include "Misc/Paths.h"
#include "PyGenUtil.h"
#include "PyUtil.h"
#include "Templates/Function.h"

#if WITH_PYTHON

namespace UE::Python::StubFiles
{

namespace Private
{
	/** Byte order mark that FFileHelper::SaveStringToFile writes ahead of UTF-8 contents. */
	constexpr int64 Utf8BomSize = 3;

	const TCHAR* const PartExportsStart = LINE_TERMINATOR TEXT("__all__ = [") LINE_TERMINATOR;
	const TCHAR* const PartExportsEnd = TEXT("]") LINE_TERMINATOR;
	const TCHAR* const ForwardImportsStart = TEXT("from typing import TYPE_CHECKING") LINE_TERMINATOR TEXT("if TYPE_CHECKING:") LINE_TERMINATOR;

	/** Python names are case-sensitive, unlike the default FStringView map keys. */
	struct FCaseSensitiveNameKeyFuncs : TDefaultMapKeyFuncs<FStringView, int32, /*bInAllowDuplicateKeys*/false>
	{
		static bool Matches(FStringView A, FStringView B)
		{
			return A.Equals(B, ESearchCase::CaseSensitive);
		}

		static uint32 GetKeyHash(FStringView Key)
		{
			return FCrc::MemCrc32(Key.GetData(), Key.Len() * sizeof(TCHAR));
		}
	};

	/** A top-level definition of the stub, and the definitions after it that its code names. */
	struct FDefinitionInfo
	{
		FStringView Text;
		int64 Size = 0;
		TArray<int32> ForwardReferences;
	};

	/** A part module: a run of consecutive definitions. */
	struct FPartLayout
	{
		int32 FirstDefinitionIndex = 0;
		int32 NumDefinitions = 0;
		TSet<int32> ForwardReferences;
	};

	int64 GetUtf8Size(FStringView InText)
	{
		return FPlatformString::ConvertedLength<UTF8CHAR>(InText.GetData(), InText.Len());
	}

	FString GetPartModuleName(const int32 InPartIndex)
	{
		return FString(PartFilenamePrefix) + FString::Printf(TEXT("%03d"), InPartIndex);
	}

	/** Any non-ASCII character counts, as Blueprint authored names that aren't pure ANSI reach the stub unsanitized. */
	bool IsIdentifierStartChar(const TCHAR InChar)
	{
		return (InChar >= TEXT('A') && InChar <= TEXT('Z')) || (InChar >= TEXT('a') && InChar <= TEXT('z')) || InChar == TEXT('_') || InChar > 0x7F;
	}

	bool IsIdentifierChar(const TCHAR InChar)
	{
		return IsIdentifierStartChar(InChar) || (InChar >= TEXT('0') && InChar <= TEXT('9'));
	}

	/**
	 * Calls InFunc with each identifier that the code of a stub definition could resolve as a module name: neither attribute names
	 * (after a '.') nor the words of the docstrings and of the '#:' constant doc comments, which FPyFileWriter writes on lines of their own.
	 */
	void ForEachModuleLevelIdentifier(FStringView InText, TFunctionRef<void(FStringView)> InFunc)
	{
		bool bInDocString = false;
		while (!InText.IsEmpty())
		{
			int32 LineEndIndex = INDEX_NONE;
			if (!InText.FindChar(TEXT('\n'), LineEndIndex))
			{
				LineEndIndex = InText.Len() - 1;
			}
			FStringView Line = InText.Left(LineEndIndex + 1);
			InText.RightChopInline(LineEndIndex + 1);

			const FStringView TrimmedLine = Line.TrimStartAndEnd();
			if (bInDocString)
			{
				bInDocString = TrimmedLine != TEXTVIEW("\"\"\"");
				continue;
			}
			if (TrimmedLine == TEXTVIEW("r\"\"\""))
			{
				bInDocString = true;
				continue;
			}

			const int32 DocCommentIndex = Line.Find(TEXTVIEW(" #: "));
			if (DocCommentIndex != INDEX_NONE)
			{
				Line.LeftInline(DocCommentIndex);
			}

			for (int32 CharIndex = 0; CharIndex < Line.Len();)
			{
				if (!IsIdentifierStartChar(Line[CharIndex]) || (CharIndex > 0 && IsIdentifierChar(Line[CharIndex - 1])))
				{
					++CharIndex;
					continue;
				}

				const int32 IdentifierStartIndex = CharIndex;
				while (CharIndex < Line.Len() && IsIdentifierChar(Line[CharIndex]))
				{
					++CharIndex;
				}
				if (IdentifierStartIndex == 0 || Line[IdentifierStartIndex - 1] != TEXT('.'))
				{
					InFunc(Line.Mid(IdentifierStartIndex, CharIndex - IdentifierStartIndex));
				}
			}
		}
	}

	/**
	 * Code each part module starts with (after the shared header). The part sets __name__ so that the classes and functions it
	 * defines report 'unreal' as their __module__, like those of a single-file stub (Sphinx and type reprs rely on it), and it
	 * star-imports the earlier parts, which define its base classes and the types its default values use.
	 */
	FString MakePartPrologue(const int32 InPartIndex)
	{
		FString Prologue = LINE_TERMINATOR;
		Prologue += FString::Printf(TEXT("# Part %d of the unreal module stub, see unreal.py") LINE_TERMINATOR, InPartIndex);
		Prologue += TEXT("__name__ = \"unreal\"") LINE_TERMINATOR;
		for (int32 PreviousPartIndex = 0; PreviousPartIndex < InPartIndex; ++PreviousPartIndex)
		{
			Prologue += FString::Printf(TEXT("from %s import *") LINE_TERMINATOR, *GetPartModuleName(PreviousPartIndex));
		}
		return Prologue;
	}

	/**
	 * Import, for type checkers only, of the types of a later part that the type hints of this part name. Python never runs it (the
	 * later part imports this one), and the type checkers resolve a named import through such a cycle, unlike a star import.
	 */
	FString MakeForwardImport(const int32 InPartIndex, TConstArrayView<FStringView> InNames)
	{
		FString Import = FString::Printf(TEXT("    from %s import "), *GetPartModuleName(InPartIndex));
		Import += FString::Join(InNames, TEXT(", "));
		Import += LINE_TERMINATOR;
		return Import;
	}

	/**
	 * Entry of a name in the __all__ list that ends a part. Listing every definition, rather than leaving 'import *' to pick the
	 * public names, also exports the underscore-prefixed ones (_ObjectBase, _EnumEntry, ...) and none of the part's own imports.
	 */
	FString MakePartExport(FStringView InName)
	{
		return FString::Printf(TEXT("    \"%.*s\",") LINE_TERMINATOR, InName.Len(), InName.GetData());
	}

	/** Code of the thin unreal.py of a split stub after the shared header: the imports of its parts. */
	FString MakeMainModuleImports(const int32 InNumParts)
	{
		FString Imports = LINE_TERMINATOR TEXT("# This stub is split into part modules, see the 'Max Stub File Size' Python user setting") LINE_TERMINATOR;
		for (int32 PartIndex = 0; PartIndex < InNumParts; ++PartIndex)
		{
			Imports += FString::Printf(TEXT("from %s import *") LINE_TERMINATOR, *GetPartModuleName(PartIndex));
		}
		Imports += LINE_TERMINATOR;
		return Imports;
	}

	/**
	 * Code that ends the thin unreal.py of a split stub (after the additional code, whose names it includes), giving each part the
	 * final names of the whole module: typing.get_type_hints() (used by Sphinx) evaluates the hints of a function in the globals of
	 * the part that defines it, and a hint may name a type of a later part. Assigning rather than keeping a part's own bindings
	 * resolves a name that several definitions share to the last one, as in a single-file stub. The helper deletes itself so it
	 * isn't one of the names.
	 */
	FString MakeMainModulePartLinker(const int32 InNumParts)
	{
		FString PartNames;
		for (int32 PartIndex = 0; PartIndex < InNumParts; ++PartIndex)
		{
			PartNames += FString::Printf(TEXT("\"%s\", "), *GetPartModuleName(PartIndex));
		}

		FString Linker = LINE_TERMINATOR;
		Linker += TEXT("def _link_unreal_stub_parts():") LINE_TERMINATOR;
		Linker += TEXT("    import sys") LINE_TERMINATOR;
		Linker += TEXT("    module_globals = dict(globals())") LINE_TERMINATOR;
		Linker += TEXT("    del module_globals[\"_link_unreal_stub_parts\"]") LINE_TERMINATOR;
		Linker += FString::Printf(TEXT("    for part_name in (%s):") LINE_TERMINATOR, *PartNames);
		Linker += TEXT("        part_globals = sys.modules[part_name].__dict__") LINE_TERMINATOR;
		Linker += TEXT("        for name, value in module_globals.items():") LINE_TERMINATOR;
		Linker += TEXT("            if not name.startswith(\"__\"):") LINE_TERMINATOR;
		Linker += TEXT("                part_globals[name] = value") LINE_TERMINATOR;
		Linker += TEXT("_link_unreal_stub_parts()") LINE_TERMINATOR;
		Linker += TEXT("del _link_unreal_stub_parts") LINE_TERMINATOR;
		return Linker;
	}
}

int64 GetSavedFileSize(FStringView InContents)
{
	return Private::Utf8BomSize + Private::GetUtf8Size(InContents);
}

TArray<FPyStubFile> BuildStubFiles(FStringView InContents, const FPyStubFileLayout& InLayout, const int64 InMaxFileSizeBytes)
{
	TArray<FPyStubFile> StubFiles;

	if (InMaxFileSizeBytes <= 0 || InLayout.Definitions.Num() == 0 || GetSavedFileSize(InContents) <= InMaxFileSizeBytes)
	{
		StubFiles.Add({ FString(MainFilename), FString(InContents) });
		return StubFiles;
	}

	check(InLayout.HeaderEndIndex >= 0 && InLayout.HeaderEndIndex <= InLayout.AdditionalCodeStartIndex && InLayout.AdditionalCodeStartIndex <= InContents.Len());

	const FStringView Header = InContents.Left(InLayout.HeaderEndIndex);
	const int32 NumDefinitions = InLayout.Definitions.Num();

	// The module binds a name repeated by several definitions to the last one
	TMap<FStringView, int32, FDefaultSetAllocator, Private::FCaseSensitiveNameKeyFuncs> LastDefinitionIndexByName;
	LastDefinitionIndexByName.Reserve(NumDefinitions);
	for (int32 DefinitionIndex = 0; DefinitionIndex < NumDefinitions; ++DefinitionIndex)
	{
		LastDefinitionIndexByName.Add(InLayout.Definitions[DefinitionIndex].Name, DefinitionIndex);
	}

	TArray<Private::FDefinitionInfo> DefinitionInfos;
	DefinitionInfos.SetNum(NumDefinitions);
	{
		TSet<int32> ForwardReferences;
		int32 DefinitionStartIndex = InLayout.HeaderEndIndex;
		for (int32 DefinitionIndex = 0; DefinitionIndex < NumDefinitions; ++DefinitionIndex)
		{
			const bool bIsLastDefinition = DefinitionIndex == NumDefinitions - 1;
			const int32 DefinitionEndIndex = bIsLastDefinition ? InLayout.AdditionalCodeStartIndex : InLayout.Definitions[DefinitionIndex].EndIndex;
			check(DefinitionEndIndex >= DefinitionStartIndex);

			Private::FDefinitionInfo& DefinitionInfo = DefinitionInfos[DefinitionIndex];
			DefinitionInfo.Text = InContents.Mid(DefinitionStartIndex, DefinitionEndIndex - DefinitionStartIndex);
			DefinitionInfo.Size = Private::GetUtf8Size(DefinitionInfo.Text) + Private::GetUtf8Size(Private::MakePartExport(InLayout.Definitions[DefinitionIndex].Name));
			DefinitionStartIndex = DefinitionEndIndex;

			ForwardReferences.Reset();
			Private::ForEachModuleLevelIdentifier(DefinitionInfo.Text, [&LastDefinitionIndexByName, &ForwardReferences, DefinitionIndex](FStringView InIdentifier)
			{
				const int32* ReferencedDefinitionIndex = LastDefinitionIndexByName.Find(InIdentifier);
				if (ReferencedDefinitionIndex && *ReferencedDefinitionIndex > DefinitionIndex)
				{
					ForwardReferences.Add(*ReferencedDefinitionIndex);
				}
			});
			DefinitionInfo.ForwardReferences = ForwardReferences.Array();
		}
	}

	// Pack the definitions into parts. The size of the forward import of a name is counted as an import of its own (more than it
	// adds to an import of several names from its part), with the largest part number it could have, and also when the name turns
	// out to be defined in the same part, so a part never ends up larger than estimated.
	const int64 HeaderSize = GetSavedFileSize(Header);
	const int64 PartFixedSize = HeaderSize + Private::GetUtf8Size(Private::PartExportsStart) + Private::GetUtf8Size(Private::PartExportsEnd)
		+ Private::GetUtf8Size(Private::ForwardImportsStart) + Private::GetUtf8Size(LINE_TERMINATOR);
	const int32 MaxPartIndex = NumDefinitions - 1;
	auto GetMaxForwardImportSize = [&InLayout, MaxPartIndex](const int32 InDefinitionIndex)
	{
		const FStringView Name = InLayout.Definitions[InDefinitionIndex].Name;
		return Private::GetUtf8Size(Private::MakeForwardImport(MaxPartIndex, MakeArrayView(&Name, 1)));
	};

	TArray<Private::FPartLayout> PartLayouts;
	TArray<int32> PartIndexByDefinition;
	PartIndexByDefinition.SetNumUninitialized(NumDefinitions);
	int64 CurrentPartSize = 0;
	bool bStartNewPart = true;
	for (int32 DefinitionIndex = 0; DefinitionIndex < NumDefinitions; ++DefinitionIndex)
	{
		const Private::FDefinitionInfo& DefinitionInfo = DefinitionInfos[DefinitionIndex];

		auto GetAddedSize = [&DefinitionInfo, &PartLayouts, &GetMaxForwardImportSize](const bool bInNewPart)
		{
			int64 AddedSize = DefinitionInfo.Size;
			for (const int32 ReferencedDefinitionIndex : DefinitionInfo.ForwardReferences)
			{
				if (bInNewPart || !PartLayouts.Last().ForwardReferences.Contains(ReferencedDefinitionIndex))
				{
					AddedSize += GetMaxForwardImportSize(ReferencedDefinitionIndex);
				}
			}
			return AddedSize;
		};

		int64 AddedSize = bStartNewPart ? 0 : GetAddedSize(/*bInNewPart*/false);
		if (bStartNewPart || CurrentPartSize + AddedSize > InMaxFileSizeBytes)
		{
			Private::FPartLayout& PartLayout = PartLayouts.AddDefaulted_GetRef();
			PartLayout.FirstDefinitionIndex = DefinitionIndex;
			CurrentPartSize = PartFixedSize + Private::GetUtf8Size(Private::MakePartPrologue(PartLayouts.Num() - 1));
			AddedSize = GetAddedSize(/*bInNewPart*/true);
		}

		Private::FPartLayout& PartLayout = PartLayouts.Last();
		PartLayout.ForwardReferences.Append(DefinitionInfo.ForwardReferences);
		++PartLayout.NumDefinitions;
		PartIndexByDefinition[DefinitionIndex] = PartLayouts.Num() - 1;
		CurrentPartSize += AddedSize;

		bStartNewPart = CurrentPartSize > InMaxFileSizeBytes;
		if (bStartNewPart)
		{
			check(PartLayout.NumDefinitions == 1);
			UE_LOGF(LogPython, Warning, "The Python stub definition '%ls' (%lld bytes with the file imports) exceeds the stub file size limit of %lld bytes, so it has a file of its own.",
				*InLayout.Definitions[DefinitionIndex].Name, CurrentPartSize, InMaxFileSizeBytes);
		}
	}

	FPyStubFile& MainFile = StubFiles.AddDefaulted_GetRef();
	MainFile.Filename = FString(MainFilename);
	MainFile.Contents.Append(Header);
	MainFile.Contents.Append(Private::MakeMainModuleImports(PartLayouts.Num()));
	MainFile.Contents.Append(InContents.RightChop(InLayout.AdditionalCodeStartIndex));
	MainFile.Contents.Append(Private::MakeMainModulePartLinker(PartLayouts.Num()));

	const int64 MainFileSize = GetSavedFileSize(MainFile.Contents);
	if (MainFileSize > InMaxFileSizeBytes)
	{
		UE_LOGF(LogPython, Warning, "The Python stub file '%ls' (%lld bytes of imports and additional code) exceeds the stub file size limit of %lld bytes.",
			*MainFile.Filename, MainFileSize, InMaxFileSizeBytes);
	}

	for (int32 PartIndex = 0; PartIndex < PartLayouts.Num(); ++PartIndex)
	{
		const Private::FPartLayout& PartLayout = PartLayouts[PartIndex];
		const int32 EndDefinitionIndex = PartLayout.FirstDefinitionIndex + PartLayout.NumDefinitions;

		TArray<int32> ForwardImports;
		for (const int32 ReferencedDefinitionIndex : PartLayout.ForwardReferences)
		{
			if (ReferencedDefinitionIndex >= EndDefinitionIndex)
			{
				ForwardImports.Add(ReferencedDefinitionIndex);
			}
		}
		ForwardImports.Sort();

		FPyStubFile& PartFile = StubFiles.AddDefaulted_GetRef();
		PartFile.Filename = Private::GetPartModuleName(PartIndex) + TEXT(".py");
		PartFile.Contents.Append(Header);
		PartFile.Contents.Append(Private::MakePartPrologue(PartIndex));
		if (ForwardImports.Num() > 0)
		{
			// Sorted by definition, the imports from each part are consecutive
			PartFile.Contents.Append(Private::ForwardImportsStart);
			TArray<FStringView> ImportNames;
			for (int32 ForwardImportIndex = 0; ForwardImportIndex < ForwardImports.Num();)
			{
				const int32 ImportPartIndex = PartIndexByDefinition[ForwardImports[ForwardImportIndex]];
				ImportNames.Reset();
				for (; ForwardImportIndex < ForwardImports.Num() && PartIndexByDefinition[ForwardImports[ForwardImportIndex]] == ImportPartIndex; ++ForwardImportIndex)
				{
					ImportNames.Add(InLayout.Definitions[ForwardImports[ForwardImportIndex]].Name);
				}
				PartFile.Contents.Append(Private::MakeForwardImport(ImportPartIndex, ImportNames));
			}
		}
		PartFile.Contents.Append(LINE_TERMINATOR);
		for (int32 DefinitionIndex = PartLayout.FirstDefinitionIndex; DefinitionIndex < EndDefinitionIndex; ++DefinitionIndex)
		{
			PartFile.Contents.Append(DefinitionInfos[DefinitionIndex].Text);
		}
		PartFile.Contents.Append(Private::PartExportsStart);
		for (int32 DefinitionIndex = PartLayout.FirstDefinitionIndex; DefinitionIndex < EndDefinitionIndex; ++DefinitionIndex)
		{
			PartFile.Contents.Append(Private::MakePartExport(InLayout.Definitions[DefinitionIndex].Name));
		}
		PartFile.Contents.Append(Private::PartExportsEnd);
	}

	return StubFiles;
}

bool SaveStubFiles(const FString& InDirectory, TConstArrayView<FPyStubFile> InStubFiles, TArray<FString>& OutFilenames)
{
	OutFilenames.Reset(InStubFiles.Num());

	TArray<FString> StubFilenames;
	StubFilenames.Reserve(InStubFiles.Num());
	for (const FPyStubFile& StubFile : InStubFiles)
	{
		OutFilenames.Add(InDirectory / StubFile.Filename);
		StubFilenames.Add(StubFile.Filename);
	}

	// unreal.py is saved last, so a stub interrupted part way never has a new unreal.py importing parts that aren't saved yet
	for (int32 StubFileIndex = InStubFiles.Num() - 1; StubFileIndex >= 0; --StubFileIndex)
	{
		if (!PyGenUtil::SaveGeneratedTextFile(*OutFilenames[StubFileIndex], InStubFiles[StubFileIndex].Contents))
		{
			// The files on disk are now a mix of two generations whose parts no longer match, so leave no stub rather than a broken one
			IFileManager::Get().Delete(*(InDirectory / FString(MainFilename)), /*RequireExists*/false, /*EvenReadOnly*/true, /*Quiet*/true);
			DeleteStalePartFiles(InDirectory, TConstArrayView<FString>());
			return false;
		}
	}

	DeleteStalePartFiles(InDirectory, StubFilenames);
	return true;
}

void DeleteStalePartFiles(const FString& InDirectory, TConstArrayView<FString> InFilenamesToKeep)
{
	TArray<FString> PartFilenames;
	IFileManager::Get().FindFiles(PartFilenames, *(InDirectory / FString(PartFilenamePrefix) + TEXT("*.py")), /*Files*/true, /*Directories*/false);

	for (const FString& PartFilename : PartFilenames)
	{
		if (!InFilenamesToKeep.Contains(PartFilename))
		{
			IFileManager::Get().Delete(*(InDirectory / PartFilename), /*RequireExists*/false, /*EvenReadOnly*/true, /*Quiet*/true);
		}
	}
}

}

#endif	// WITH_PYTHON
