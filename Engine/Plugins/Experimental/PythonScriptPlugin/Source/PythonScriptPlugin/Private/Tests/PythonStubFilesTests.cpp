// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_PYTHON

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "PyStubFiles.h"

BEGIN_DEFINE_SPEC(
	FPythonStubFilesSpec,
	"Python.StubFiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	FString Contents;
	FPyStubFileLayout Layout;
	FString Header;
	FString AdditionalCode;
	TArray<FString> DefinitionTexts;

	void AddDefinition(const FString& InName, const int32 InNumBodyLines, const FString& InExtraCode = FString(), const TCHAR* InBaseName = TEXT("_ObjectBase"))
	{
		FString DefinitionText = FString::Printf(TEXT("class %s(%s):") LINE_TERMINATOR, *InName, InBaseName);
		DefinitionText += InExtraCode;
		for (int32 LineIndex = 0; LineIndex < InNumBodyLines; ++LineIndex)
		{
			DefinitionText += FString::Printf(TEXT("    def method_%d(self) -> None: ...") LINE_TERMINATOR, LineIndex);
		}
		DefinitionText += LINE_TERMINATOR;
		Contents += DefinitionText;
		DefinitionTexts.Add(MoveTemp(DefinitionText));
		Layout.Definitions.Add({ InName, Contents.Len() });
	}

	void Finish()
	{
		Layout.AdditionalCodeStartIndex = Contents.Len();
		Contents += AdditionalCode;
	}
END_DEFINE_SPEC(FPythonStubFilesSpec)

void FPythonStubFilesSpec::Define()
{
	BeforeEach([this]()
	{
		Header = TEXT("from __future__ import annotations") LINE_TERMINATOR TEXT("from typing import Any") LINE_TERMINATOR LINE_TERMINATOR;
		AdditionalCode = TEXT("##### Additional Code #####") LINE_TERMINATOR LINE_TERMINATOR TEXT("def helper(): ...") LINE_TERMINATOR;
		Contents = Header;
		Layout = FPyStubFileLayout();
		Layout.HeaderEndIndex = Contents.Len();
		DefinitionTexts.Reset();
		Contents += TEXT("##### Glue Code #####") LINE_TERMINATOR LINE_TERMINATOR;
		AddDefinition(TEXT("_ObjectBase"), 2, FString(), TEXT("object"));
		for (int32 DefinitionIndex = 0; DefinitionIndex < 20; ++DefinitionIndex)
		{
			AddDefinition(FString::Printf(TEXT("Type%d"), DefinitionIndex), 20);
		}
		Finish();
	});

	It(TEXT("Keeps a stub that fits the limit as an unchanged single file"), [this]()
	{
		const int64 MaxFileSizes[] = { 0, -1, UE::Python::StubFiles::GetSavedFileSize(Contents) };
		for (const int64 MaxFileSize : MaxFileSizes)
		{
			const TArray<FPyStubFile> StubFiles = UE::Python::StubFiles::BuildStubFiles(Contents, Layout, MaxFileSize);
			if (TestEqual(TEXT("Number of files"), StubFiles.Num(), 1))
			{
				TestEqual(TEXT("Filename"), StubFiles[0].Filename, FString(UE::Python::StubFiles::MainFilename));
				TestTrue(TEXT("Contents are unchanged"), StubFiles[0].Contents.Equals(Contents, ESearchCase::CaseSensitive));
			}
		}
	});

	It(TEXT("Splits a larger stub between definitions into parts that fit the limit"), [this]()
	{
		const int64 MaxFileSize = UE::Python::StubFiles::GetSavedFileSize(Contents) / 4;
		const TArray<FPyStubFile> StubFiles = UE::Python::StubFiles::BuildStubFiles(Contents, Layout, MaxFileSize);
		if (!TestTrue(TEXT("The stub is split"), StubFiles.Num() > 2))
		{
			return;
		}

		const FPyStubFile& MainFile = StubFiles[0];
		TestEqual(TEXT("Main filename"), MainFile.Filename, FString(UE::Python::StubFiles::MainFilename));
		TestTrue(TEXT("Main file starts with the header"), MainFile.Contents.StartsWith(Header, ESearchCase::CaseSensitive));
		const int32 AdditionalCodeIndex = MainFile.Contents.Find(AdditionalCode, ESearchCase::CaseSensitive);
		const int32 PartLinkerIndex = MainFile.Contents.Find(TEXT("def _link_unreal_stub_parts():"), ESearchCase::CaseSensitive);
		TestTrue(TEXT("Main file holds the additional code"), AdditionalCodeIndex != INDEX_NONE);
		TestTrue(TEXT("Main file links the parts after the additional code, so the parts get its names too"), PartLinkerIndex > AdditionalCodeIndex);
		TestTrue(TEXT("Main file ends by deleting the part linker"), MainFile.Contents.EndsWith(TEXT("del _link_unreal_stub_parts") LINE_TERMINATOR, ESearchCase::CaseSensitive));

		int32 NextDefinitionIndex = 0;
		for (int32 PartIndex = 1; PartIndex < StubFiles.Num(); ++PartIndex)
		{
			const FPyStubFile& PartFile = StubFiles[PartIndex];
			const FString PartModuleName = FString(UE::Python::StubFiles::PartFilenamePrefix) + FString::Printf(TEXT("%03d"), PartIndex - 1);
			TestEqual(TEXT("Part filename"), PartFile.Filename, PartModuleName + TEXT(".py"));
			TestTrue(TEXT("Part fits the limit"), UE::Python::StubFiles::GetSavedFileSize(PartFile.Contents) <= MaxFileSize);
			TestTrue(TEXT("Part starts with the header"), PartFile.Contents.StartsWith(Header, ESearchCase::CaseSensitive));
			TestTrue(TEXT("Main file imports the part"), MainFile.Contents.Contains(FString::Printf(TEXT("from %s import *"), *PartModuleName), ESearchCase::CaseSensitive));
			for (int32 PreviousPartIndex = 0; PreviousPartIndex < PartIndex - 1; ++PreviousPartIndex)
			{
				const FString PreviousPartImport = TEXT("from ") + FString(UE::Python::StubFiles::PartFilenamePrefix) + FString::Printf(TEXT("%03d import *"), PreviousPartIndex);
				TestTrue(TEXT("Part imports the previous parts"), PartFile.Contents.Contains(PreviousPartImport, ESearchCase::CaseSensitive));
			}

			// The definitions must follow each other, whole and in order, across the parts
			const int32 FirstDefinitionIndex = NextDefinitionIndex;
			int32 SearchFromIndex = 0;
			while (NextDefinitionIndex < DefinitionTexts.Num())
			{
				const int32 FoundIndex = PartFile.Contents.Find(DefinitionTexts[NextDefinitionIndex], ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchFromIndex);
				if (FoundIndex == INDEX_NONE)
				{
					break;
				}
				TestTrue(TEXT("Part exports the definition"), PartFile.Contents.Contains(FString::Printf(TEXT("\"%s\","), *Layout.Definitions[NextDefinitionIndex].Name), ESearchCase::CaseSensitive));
				SearchFromIndex = FoundIndex + DefinitionTexts[NextDefinitionIndex].Len();
				++NextDefinitionIndex;
			}
			TestTrue(TEXT("Part holds at least one definition"), NextDefinitionIndex > FirstDefinitionIndex);
		}
		TestEqual(TEXT("Every definition is in a part"), NextDefinitionIndex, DefinitionTexts.Num());
	});

	It(TEXT("Imports for type checkers the types of later parts that the type hints of a part name"), [this]()
	{
		Contents.LeftInline(Layout.AdditionalCodeStartIndex);
		AddDefinition(TEXT("Referencing"), 1,
			TEXT("    r\"\"\"") LINE_TERMINATOR TEXT("    Mentions DocOnlyType.") LINE_TERMINATOR TEXT("    \"\"\"") LINE_TERMINATOR
			TEXT("    def get(self) -> Optional[HintedType]: ...") LINE_TERMINATOR
			TEXT("    def get_other(self) -> OtherHintedType: ...") LINE_TERMINATOR
			TEXT("    value: int = 1 #: Mentions CommentOnlyType") LINE_TERMINATOR
			TEXT("    def attribute(self) -> None: return self.AttributeOnlyType") LINE_TERMINATOR);
		for (int32 DefinitionIndex = 0; DefinitionIndex < 10; ++DefinitionIndex)
		{
			AddDefinition(FString::Printf(TEXT("Filler%d"), DefinitionIndex), 20);
		}
		for (const TCHAR* LaterName : { TEXT("HintedType"), TEXT("DocOnlyType"), TEXT("CommentOnlyType"), TEXT("AttributeOnlyType"), TEXT("OtherHintedType") })
		{
			AddDefinition(LaterName, 1);
		}
		Finish();

		const int64 MaxFileSize = UE::Python::StubFiles::GetSavedFileSize(DefinitionTexts[1]) * 4;
		const TArray<FPyStubFile> StubFiles = UE::Python::StubFiles::BuildStubFiles(Contents, Layout, MaxFileSize);
		const FPyStubFile* ReferencingPart = StubFiles.FindByPredicate([](const FPyStubFile& InStubFile)
		{
			return InStubFile.Contents.Contains(TEXT("class Referencing("), ESearchCase::CaseSensitive);
		});
		const FPyStubFile* HintedTypePart = StubFiles.FindByPredicate([](const FPyStubFile& InStubFile)
		{
			return InStubFile.Contents.Contains(TEXT("class HintedType("), ESearchCase::CaseSensitive);
		});
		const FPyStubFile* OtherHintedTypePart = StubFiles.FindByPredicate([](const FPyStubFile& InStubFile)
		{
			return InStubFile.Contents.Contains(TEXT("class OtherHintedType("), ESearchCase::CaseSensitive);
		});
		if (TestNotNull(TEXT("Part of the referencing type"), ReferencingPart) && TestNotNull(TEXT("Part of the hinted type"), HintedTypePart)
			&& TestTrue(TEXT("The hinted type is in a later part"), ReferencingPart != HintedTypePart)
			&& TestTrue(TEXT("Both hinted types are in the same part"), HintedTypePart == OtherHintedTypePart))
		{
			const FString HintedTypeModule = FPaths::GetBaseFilename(HintedTypePart->Filename);
			const TCHAR* ForwardImportsStart = TEXT("if TYPE_CHECKING:") LINE_TERMINATOR;
			const int32 ForwardImportsStartIndex = ReferencingPart->Contents.Find(ForwardImportsStart, ESearchCase::CaseSensitive);
			if (TestTrue(TEXT("The forward imports are for type checkers only"), ForwardImportsStartIndex != INDEX_NONE))
			{
				FString ForwardImports = ReferencingPart->Contents.RightChop(ForwardImportsStartIndex + FCString::Strlen(ForwardImportsStart));
				ForwardImports.LeftInline(ForwardImports.Find(LINE_TERMINATOR LINE_TERMINATOR, ESearchCase::CaseSensitive));
				TestEqual(TEXT("The hinted types of one part are imported together"), ForwardImports, FString::Printf(TEXT("    from %s import HintedType, OtherHintedType"), *HintedTypeModule));
			}
		}
	});

	It(TEXT("Gives a definition larger than the limit a part of its own"), [this]()
	{
		AddExpectedMessage(TEXT("exceeds the stub file size limit"), EAutomationExpectedMessageFlags::Contains, 0);

		Contents.LeftInline(Layout.AdditionalCodeStartIndex);
		AddDefinition(TEXT("HugeType"), 2000);
		AddDefinition(TEXT("LastType"), 1);
		Finish();

		const int64 MaxFileSize = UE::Python::StubFiles::GetSavedFileSize(DefinitionTexts[1]) * 4;
		const TArray<FPyStubFile> StubFiles = UE::Python::StubFiles::BuildStubFiles(Contents, Layout, MaxFileSize);
		const FPyStubFile* HugePart = StubFiles.FindByPredicate([this](const FPyStubFile& InStubFile)
		{
			return InStubFile.Contents.Contains(DefinitionTexts.Last(1), ESearchCase::CaseSensitive);
		});
		if (TestNotNull(TEXT("Part holding the huge definition"), HugePart))
		{
			TestFalse(TEXT("The huge definition is alone in its part"), HugePart->Contents.Contains(DefinitionTexts.Last(0), ESearchCase::CaseSensitive));
			TestFalse(TEXT("The huge definition is alone in its part"), HugePart->Contents.Contains(DefinitionTexts.Last(2), ESearchCase::CaseSensitive));
		}
	});

	It(TEXT("Deletes the part files of a previous generation only"), [this]()
	{
		const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir()) / TEXT("PythonStubFiles") / FGuid::NewGuid().ToString();
		const FString KeptPart = FString(UE::Python::StubFiles::PartFilenamePrefix) + TEXT("000.py");
		const FString StalePart = FString(UE::Python::StubFiles::PartFilenamePrefix) + TEXT("001.py");
		for (const FString& Filename : { FString(UE::Python::StubFiles::MainFilename), KeptPart, StalePart, FString(TEXT("_unreal.py")) })
		{
			if (!TestTrue(FString::Printf(TEXT("Created %s"), *Filename), FFileHelper::SaveStringToFile(TEXT("pass"), *(Directory / Filename))))
			{
				IFileManager::Get().DeleteDirectory(*Directory, /*RequireExists*/false, /*Tree*/true);
				return;
			}
		}

		UE::Python::StubFiles::DeleteStalePartFiles(Directory, { FString(UE::Python::StubFiles::MainFilename), KeptPart });

		TestTrue(TEXT("unreal.py is kept"), FPaths::FileExists(Directory / FString(UE::Python::StubFiles::MainFilename)));
		TestTrue(TEXT("Current part is kept"), FPaths::FileExists(Directory / KeptPart));
		TestFalse(TEXT("Stale part is deleted"), FPaths::FileExists(Directory / StalePart));
		TestTrue(TEXT("Other modules are kept"), FPaths::FileExists(Directory / TEXT("_unreal.py")));

		IFileManager::Get().DeleteDirectory(*Directory, /*RequireExists*/false, /*Tree*/true);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_PYTHON
