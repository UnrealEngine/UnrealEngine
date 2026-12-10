// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VniManifest.h"
#include "VniLogFile.h"

#include "uLang/SourceProject/IFileSystem.h"
#include "uLang/Common/Algo/Sort.h"
#include "uLang/Common/Containers/Set.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Common/Text/StringUtils.h"
#include "uLang/Semantics/Definition.h"
#include "uLang/Semantics/SemanticProgram.h"

namespace 
{
//-------------------------------------------------------------------------------------------------
const uLang::CSnippet* FindSnippetForDefinitionChecked(const uLang::CDefinition& Definition)
{
	const uLang::CSnippet* MaybeSnippet = static_cast<const uLang::CSnippet*>(Definition._EnclosingScope.GetScopeOfKind(uLang::CScope::EKind::Snippet));
	ULANG_ASSERTF(MaybeSnippet, "Couldn't find the source file for native definition");
	return MaybeSnippet;
}
}

/* FVniManifest
 *****************************************************************************/

FVniManifest::FVniManifest(const Verse::Vst::TNodeRef<Verse::Vst::Package>& InVstPackage)
	: VstPackage(InVstPackage)
{
	using namespace uLang;

	// Compute the package's API macro. Verse VNI packages in UE are guaranteed to be named "<mount_point>/<cpp_module_name>"
	CUTF8String CppModuleName = FilePathUtils::GetFileName(VstPackage->GetName());
	ULANG_ASSERTF(CppModuleName.IsFilled(), "The package '%.*s' contains a malformed package name", VstPackage->GetName().ByteLen(), VstPackage->GetName().Data())
	APIMacro = CUTF8String("%s_API", *ToUpper(CppModuleName));
}

//-------------------------------------------------------------------------------------------------
bool FVniManifest::SaveOutput(uLang::IFileSystem& FileSystem, FDiagnosticsProxy& Diagnostics, const uLang::CUTF8StringView& Contents, const uLang::CUTF8String& RelativeFilePath)
{
	using namespace uLang;
	Outputs.Add(RelativeFilePath);

	CUTF8String FilePath = FilePathUtils::CombinePaths(GetDirectoryPath(), RelativeFilePath);
	CUTF8StringView DirectoryPath;
	CUTF8StringView FileName;
	FilePathUtils::SplitPath(FilePath, DirectoryPath, FileName);

	FVniLog::Get().LogMsgf("*** Writing interface file: '%s'", FilePath.AsCString());

	// Check if there's an existing file with the same contents and don't write it if so.
	CUTF8StringBuilder ExistingContents;
	const bool bReadSuccess = FileSystem.FileRead(FilePath.AsCString(), [&ExistingContents](size_t ExistingSize) -> void*
		{
			return ExistingContents.AppendBuffer(ExistingSize);
		});
	if (bReadSuccess)
	{
		CUTF8String CaseSensitiveFilename;
		if (FileSystem.GetFilenameOnDisk(FilePath.AsCString(), CaseSensitiveFilename)
			&& FileName != CaseSensitiveFilename)
		{
			// Delete the existing file to ensure that the result has the right case on case-insensitive file systems.
			const bool bDeleteSuccess = FileSystem.DeleteFile(FilePath.AsCString());
			Diagnostics.ConditionallyGlitch(bDeleteSuccess, "Failed to delete incorrect-case interface file: '%s'", FilePath.AsCString());
		}
		else if (ExistingContents.MoveToString() == Contents)
		{
			return true;
		}
	}

	// Ensure the directory for the output file exists.
	FileSystem.CreateDirectory(CUTF8String(DirectoryPath).AsCString());

	// Write the new contents to the output file.
	const bool bWriteSuccess = FileSystem.FileWrite(FilePath.AsCString(), (const char*)Contents._Begin, Contents.ByteLen());
	Diagnostics.ConditionallyGlitch(bWriteSuccess, "Failed to write interface file: '%s'", FilePath.AsCString());
	return bWriteSuccess;
}

//-------------------------------------------------------------------------------------------------
FUhtFileWriter& FVniManifest::GetUHTWriter(const uLang::CDefinition& Definition)
{
	using namespace uLang;

	// First see if we already have an entry for this snippet
	const CSnippet* Snippet = FindSnippetForDefinitionChecked(Definition);
	return GetUHTWriter(*Snippet);
}

//-------------------------------------------------------------------------------------------------
FUhtFileWriter& FVniManifest::GetUHTWriter(const uLang::TArray<uLang::CFunction*>& Functions, const uLang::TArray<uLang::CDataDefinition*>& Data)
{
	using namespace uLang;

	uLang::TSet<const CSnippet*> SnippetSet;
	for (CFunction* Function : Functions)
	{
		SnippetSet.Insert(FindSnippetForDefinitionChecked(*Function));
	}
	for (CDataDefinition* Datum : Data)
	{
		SnippetSet.Insert(FindSnippetForDefinitionChecked(*Datum));
	}

	uLang::TArray<const CSnippet*> Snippets;
	for (const CSnippet* Snippet : SnippetSet)
	{
		Snippets.Add(Snippet);
	}

	uLang::Algo::Sort(Snippets, [](const CSnippet* Lhs, const CSnippet* Rhs) { return Lhs->AsNameStringView() < Rhs->AsNameStringView(); });
	return GetUHTWriter(*Snippets[0]);
}

//-------------------------------------------------------------------------------------------------
FUhtFileWriter& FVniManifest::GetUHTWriter(const uLang::CSnippet& Snippet)
{
	using namespace uLang;

	// First see if we already have an entry for this snippet
	FUhtFileWriter** SnippetFound = SnippetToManifest.Find(&Snippet);
	if (SnippetFound != nullptr)
	{
		return **SnippetFound;
	}

	// Get just the file name of the snippet
	CUTF8String SnippetFileName = FilePathUtils::GetFileName(Snippet.AsNameStringView());
	CUTF8StringView SnippetFileNameView = SnippetFileName;
	for (;;)
	{
		CUTF8StringView StemView;
		CUTF8StringView ExtensionView;
		FilePathUtils::SplitFileName(SnippetFileNameView, StemView, ExtensionView);
		SnippetFileNameView = StemView;
		if (ExtensionView.IsEmpty())
		{
			break;
		}
	}

	// Get the lowercase version of the name
	int NameLen = SnippetFileName.ByteLen();
	CUTF8String LowercaseName;
	UTF8Char* Chars = LowercaseName.Resize(NameLen);
	for (int Index = 0; Index < NameLen; ++Index)
	{
		Chars[Index] = CUnicode::ToLower_ASCII(SnippetFileName[Index]);
	}

	// From the lowercase name, get a case sensitive name
	const CUTF8String* CaseSensitiveName = InsensitiveToSensitiveNames.Find(LowercaseName);
	if (CaseSensitiveName == nullptr)
	{
		CaseSensitiveName = &SnippetFileName;
		InsensitiveToSensitiveNames.Insert(LowercaseName, SnippetFileName);
	}

	// Locate the an existing manifest or add one
	TUPtr<FUhtFileWriter>* Found = NameToManifests.Find(*CaseSensitiveName);
	if (Found == nullptr)
	{
		CUTF8String HeaderName("UHT_Sample.%s.h", **CaseSensitiveName);
		TUPtr<FUhtFileWriter> Value = TUPtr<FUhtFileWriter>::New(uLang::Move(HeaderName));
		Found = &NameToManifests.Insert(*CaseSensitiveName, Move(Value))._Value;
	}
	SnippetToManifest.Insert(&Snippet, &**Found);
	return **Found;
}

//-------------------------------------------------------------------------------------------------
void FVniManifest::FinalizeOutput(uLang::IFileSystem& FileSystem, FDiagnosticsProxy& Diagnostics)
{
	using namespace uLang;

	// Save any UHT sample files
	for (uLang::TKeyValuePair<uLang::CUTF8String, uLang::TUPtr<FUhtFileWriter>>& Kvp : NameToManifests)
	{
		Kvp._Value->SaveOutput(FileSystem, Diagnostics, *this);
	}

	// Clear any extra files
	DeleteOutdatedGenratedFiles(FileSystem);
}

//-------------------------------------------------------------------------------------------------
void FVniManifest::DeleteOutdatedGenratedFiles(uLang::IFileSystem& FileSystem)
{
	using namespace uLang;

	uLang::TSet<CUTF8String> WrittenFiles;
	for (const CUTF8String& Output : Outputs)
	{
		WrittenFiles.Insert(Output);
	}

	uLang::TSet<CUTF8String> FilesToDelete;
	FileSystem.IterateDirectory(CUTF8String(GetDirectoryPath()).AsCString(), false, [&WrittenFiles, &FilesToDelete](const char* FileName, const char* DirPath, bool bIsDirectory) {
		if (!bIsDirectory)
		{
			CUTF8String FileNameString(FileName);
			if (!WrittenFiles.Contains(FileNameString))
			{
				FilesToDelete.Insert(Move(FileNameString));
			}
		}
		return true;
		});

	for (const CUTF8String& FileName : FilesToDelete)
	{
		CUTF8String FilePath = FilePathUtils::CombinePaths(GetDirectoryPath(), FileName);
		FileSystem.DeleteFile(FilePath.AsCString());
	}
}
