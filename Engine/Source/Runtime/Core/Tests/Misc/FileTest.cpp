// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS

#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Templates/Tuple.h"
#include "Tests/TestHarnessAdapter.h"
#if WITH_LOW_LEVEL_TESTS
#include "TestCommon/Expectations.h"
#endif

// Root directory for the file tests' scratch files. Defaults to ProjectIntermediateDir; override with
// UE_FILETEST_ROOT to relocate them. Useful on WSL, where ProjectIntermediateDir lives on a
// case-insensitive /mnt drvfs mount and the case-resolution tests would otherwise self-skip -- point
// UE_FILETEST_ROOT at a case-sensitive path like `/tmp` to run them meaningfully.
static FString GetUEFileTestRoot()
{
	const FString Override = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_FILETEST_ROOT"));
	return Override.IsEmpty() ? FPaths::ProjectIntermediateDir() : Override;
}

// These file tests are designed to ensure expected file writing behavior, as well as cross-platform consistency

TEST_CASE_NAMED(FFileTruncateTest, "System::Core::Misc::FileTruncate", "[.][EditorContext][CriticalPriority][EngineFilter]")
{
	const FString TempFilename = FPaths::CreateTempFilename(*GetUEFileTestRoot());
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	ON_SCOPE_EXIT
	{
		// Delete temp file
		PlatformFile.DeleteFile(*TempFilename);
	};

	// Open a test file
	if (TUniquePtr<IFileHandle> TestFile = TUniquePtr<IFileHandle>(PlatformFile.OpenWrite(*TempFilename, /*bAppend*/false, /*bAllowRead*/true)))
	{
		// Append 4 int32 values of incrementing value to this file
		int32 Val = 1;
		TestFile->Write((const uint8*)&Val, sizeof(Val));

		++Val;
		TestFile->Write((const uint8*)&Val, sizeof(Val));

		// Tell here, so we can move back and truncate after writing
		const int64 ExpectedTruncatePos = TestFile->Tell();
		++Val;
		TestFile->Write((const uint8*)&Val, sizeof(Val));

		// Tell here, so we can attempt to read here after truncation
		const int64 TestReadPos = TestFile->Tell();
		++Val;
		TestFile->Write((const uint8*)&Val, sizeof(Val));

		// Validate that the Tell position is at the end of the file, and that the size is reported correctly
		{
			const int64 ActualEOFPos = TestFile->Tell();
			const int64 ExpectedEOFPos = (sizeof(int32) * 4);
			REQUIRE_MESSAGE(FString::Printf(TEXT("File was not the expected size (got %" INT64_FMT ", expected %" INT64_FMT "): %s"), ActualEOFPos, ExpectedEOFPos, *TempFilename), ActualEOFPos == ExpectedEOFPos);

			const int64 ActualFileSize = TestFile->Size();
			REQUIRE_MESSAGE(FString::Printf(TEXT("File was not the expected size (got %" INT64_FMT ", expected %" INT64_FMT "): %s"), ActualFileSize, ExpectedEOFPos, *TempFilename), ActualFileSize == ExpectedEOFPos);
		}

		// Truncate the file at our test pos
		REQUIRE_MESSAGE(FString::Printf(TEXT("File truncation request failed: %s"), *TempFilename), TestFile->Truncate(ExpectedTruncatePos));

		// Validate that the size is reported correctly
		{
			const int64 ActualFileSize = TestFile->Size();
			REQUIRE_MESSAGE(FString::Printf(TEXT("File was not the expected size after truncation (got %" INT64_FMT ", expected %" INT64_FMT "): %s"), ActualFileSize, ExpectedTruncatePos, *TempFilename), ActualFileSize == ExpectedTruncatePos);
		}

		// Validate that we can't read past the truncation point
		{
			int32 Dummy = 0;
			REQUIRE_MESSAGE(FString::Printf(TEXT("File read seek outside the truncated range: %s"), *TempFilename), !(TestFile->Seek(TestReadPos) && TestFile->Read((uint8*)&Dummy, sizeof(Dummy))));
		}
	}
	else
	{
		REQUIRE_MESSAGE(FString::Printf(TEXT("File failed to open: %s"), *TempFilename), false);
	}
}

TEST_CASE_NAMED(FFileAppendTest, "System::Core::Misc::FileAppend", "[.][EditorContext][CriticalPriority][EngineFilter]")
{
	const FString TempFilename = FPaths::CreateTempFilename(*GetUEFileTestRoot());
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	ON_SCOPE_EXIT
	{
		// Delete temp file
		PlatformFile.DeleteFile(*TempFilename);
	};

	// Scratch data for testing
	uint8 One = 1;
	TArray<uint8> TestData;

	// Check a new file can be created
	if (TUniquePtr<IFileHandle> TestFile = TUniquePtr<IFileHandle>(PlatformFile.OpenWrite(*TempFilename, /*bAppend*/false, /*bAllowRead*/true)))
	{
		TestData.AddZeroed(64);

		TestFile->Write(TestData.GetData(), TestData.Num());
	}
	else
	{
		REQUIRE_MESSAGE(FString::Printf(TEXT("File failed to open when new: %s"), *TempFilename), false);
	}

	// Confirm same data
	{
		TArray<uint8> ReadData;
		REQUIRE_MESSAGE(FString::Printf(TEXT("File failed to load after writing: %s"), *TempFilename), FFileHelper::LoadFileToArray(ReadData, *TempFilename));
		REQUIRE_MESSAGE(FString::Printf(TEXT("File data was incorrect after writing: %s"), *TempFilename), ReadData == TestData);
	}

	// Using append flag should open the file, and writing data immediately should append to the end.
	// We should also be capable of seeking writing.
	if (TUniquePtr<IFileHandle> TestFile = TUniquePtr<IFileHandle>(PlatformFile.OpenWrite(*TempFilename, /*bAppend*/true, /*bAllowRead*/true)))
	{
		// Validate the file actually opened in append mode correctly
		{
			const int64 ActualEOFPos = TestFile->Tell();
			const int64 ExpectedEOFPos = TestFile->Size();
			REQUIRE_MESSAGE(FString::Printf(TEXT("File did not seek to the end when opening (got %" INT64_FMT ", expected %" INT64_FMT "): %s"), ActualEOFPos, ExpectedEOFPos, *TempFilename), ActualEOFPos == ExpectedEOFPos);
		}

		TestData.Add(One);
		TestData[10] = One;

		TestFile->Write(&One, 1);
		TestFile->Seek(10);
		TestFile->Write(&One, 1);
	}
	else
	{
		REQUIRE_MESSAGE(FString::Printf(TEXT("File failed to open when appending: %s"), *TempFilename), false);
	}

	// Confirm same data
	{
		TArray<uint8> ReadData;
		REQUIRE_MESSAGE(FString::Printf(TEXT("File failed to load after appending: %s"), *TempFilename), FFileHelper::LoadFileToArray(ReadData, *TempFilename));
		REQUIRE_MESSAGE(FString::Printf(TEXT("File data was incorrect after appending: %s"), *TempFilename), ReadData == TestData);
	}

	// No append should clobber existing file
	if (TUniquePtr<IFileHandle> TestFile = TUniquePtr<IFileHandle>(PlatformFile.OpenWrite(*TempFilename, /*bAppend*/false, /*bAllowRead*/true)))
	{
		TestData.Reset();
		TestData.Add(One);

		TestFile->Write(&One, 1);
	}
	else
	{
		REQUIRE_MESSAGE(FString::Printf(TEXT("File failed to open when clobbering: %s"), *TempFilename), false);
	}

	// Confirm same data
	{
		TArray<uint8> ReadData;
		REQUIRE_MESSAGE(FString::Printf(TEXT("File failed to load after clobbering: %s"), *TempFilename), FFileHelper::LoadFileToArray(ReadData, *TempFilename));
		REQUIRE_MESSAGE(FString::Printf(TEXT("File data was incorrect after clobbering: %s"), *TempFilename), ReadData == TestData);
	}
}

TEST_CASE_NAMED(FFileShrinkBuffersTest, "System::Core::Misc::FileShrinkBuffers", "[.][EditorContext][CriticalPriority][EngineFilter]")
{
	const FString TempFilename = FPaths::CreateTempFilename(*GetUEFileTestRoot());
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	ON_SCOPE_EXIT
	{
		// Delete temp file
		PlatformFile.DeleteFile(*TempFilename);
	};

	// Scratch data for testing
	uint8 One = 1;
	TArray<uint8> TestData;

	// Check a new file can be created
	if (TUniquePtr<IFileHandle> TestFile = TUniquePtr<IFileHandle>(PlatformFile.OpenWrite(*TempFilename, /*bAppend*/false, /*bAllowRead*/true)))
	{
		for (uint8 i = 0; i < 64; ++i)
		{
			TestData.Add(i);
		}

		TestFile->Write(TestData.GetData(), TestData.Num());
	}
	else
	{
		REQUIRE_MESSAGE(FString::Printf(TEXT("File failed to open when new: %s"), *TempFilename), false);
	}

	// Confirm same data
	{
		TArray<uint8> ReadData;
		REQUIRE_MESSAGE(FString::Printf(TEXT("File failed to load after writing: %s"), *TempFilename), FFileHelper::LoadFileToArray(ReadData, *TempFilename));
		REQUIRE_MESSAGE(FString::Printf(TEXT("File data was incorrect after writing: %s"), *TempFilename), ReadData == TestData);
	}

	// Using ShrinkBuffers should not disrupt our read position in the file
	if (TUniquePtr<IFileHandle> TestFile = TUniquePtr<IFileHandle>(PlatformFile.OpenRead(*TempFilename, /*bAllowWrite*/false)))
	{
		// Validate the file actually opened and is of the right size
		CHECK_EQUALS(TEXT("File not of expected size at time of ShrinkBuffers read test"), TestFile->Size(), static_cast<decltype(TestFile->Size())>(TestData.Num()));

		const int32 FirstHalfSize = TestData.Num() / 2;
		const int32 SecondHalfSize = TestData.Num() - FirstHalfSize;

		TArray<uint8> FirstHalfReadData;
		FirstHalfReadData.AddUninitialized(FirstHalfSize);
		CHECK_MESSAGE(TEXT("Failed to read first half of test file"), TestFile->Read(FirstHalfReadData.GetData(), FirstHalfReadData.Num()));

		for (int32 i = 0; i < FirstHalfSize; ++i)
		{
			CHECK_EQUALS(TEXT("Mismatch in data before ShrinkBuffers was called"), FirstHalfReadData[i], TestData[i]);
		}

		TestFile->ShrinkBuffers();

		TArray<uint8> SecondHalfReadData;
		SecondHalfReadData.AddUninitialized(SecondHalfSize);
		CHECK_MESSAGE(TEXT("Failed to read second half of test file"), TestFile->Read(SecondHalfReadData.GetData(), SecondHalfReadData.Num()));

		for (int32 i = 0; i < SecondHalfSize; ++i)
		{
			CHECK_EQUALS(TEXT("Mismatch in data after ShrinkBuffers was called"), SecondHalfReadData[i], TestData[FirstHalfSize + i]);
		}
	}
	else
	{
		REQUIRE_MESSAGE(FString::Printf(TEXT("File failed to open file for reading: %s"), *TempFilename), false);
	}
}

// Verifies that files and directories created with one casing can be queried, opened, and read
// through a path that uses a different casing for the components we create.
// This works natively on case-insensitive filesystems (Windows, default macOS) and, on case-sensitive
// filesystems (Linux), relies on UE's platform-file case-correction layer.
TEST_CASE_NAMED(FFileCaseInsensitiveOpenTest, "System::Core::Misc::FileCaseInsensitiveOpen", "[.][EditorContext][CriticalPriority][EngineFilter]")
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	IFileManager& FileManager = IFileManager::Get();

	// Unique root so repeated/parallel runs don't collide. Created implicitly with its exact case by
	// the MakeDirectory call below, so we only mismatch the case of the components we deliberately create.
	const FString TestRoot = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(GetUEFileTestRoot(), FString::Printf(TEXT("FileCaseTest_%s"), *FGuid::NewGuid().ToString())));

	// The casing we create on disk.
	const FString CreatedDir  = FPaths::Combine(TestRoot, TEXT("MixedCaseDir"), TEXT("SubDir"));
	const FString CreatedFile = FPaths::Combine(CreatedDir, TEXT("TestFile.txt"));

	ON_SCOPE_EXIT
	{
		// Remove the whole tree even if a check failed mid-test.
		FileManager.DeleteDirectory(*TestRoot, /*bRequireExists*/false, /*bTree*/true);
	};

	REQUIRE_MESSAGE(FString::Printf(TEXT("Failed to create directory tree: %s"), *CreatedDir),
		FileManager.MakeDirectory(*CreatedDir, /*bTree*/true));

	const FString FileContents = TEXT("Case-insensitive open test payload.");
	REQUIRE_MESSAGE(FString::Printf(TEXT("Failed to write test file: %s"), *CreatedFile),
		FFileHelper::SaveStringToFile(FileContents, *CreatedFile));

	// Request the same items with deliberately mismatched case in every component we created
	// ("MixedCaseDir" -> "mixedcasedir", "SubDir" -> "SUBDIR", "TestFile.txt" -> "TESTFILE.TXT").
	const FString MismatchedDir  = FPaths::Combine(TestRoot, TEXT("mixedcasedir"), TEXT("SUBDIR"));
	const FString MismatchedFile = FPaths::Combine(MismatchedDir, TEXT("TESTFILE.TXT"));

	// Directory should resolve through the mismatched-case path.
	CHECK_MESSAGE(FString::Printf(TEXT("DirectoryExists failed for mismatched-case directory: %s"), *MismatchedDir),
		PlatformFile.DirectoryExists(*MismatchedDir));

	// File should resolve through the mismatched-case path.
	CHECK_MESSAGE(FString::Printf(TEXT("FileExists failed for mismatched-case file: %s"), *MismatchedFile),
		PlatformFile.FileExists(*MismatchedFile));

	// We should be able to open the file for reading through the mismatched-case path.
	{
		TUniquePtr<IFileHandle> ReadHandle(PlatformFile.OpenRead(*MismatchedFile, /*bAllowWrite*/false));
		REQUIRE_MESSAGE(FString::Printf(TEXT("OpenRead failed for mismatched-case file: %s"), *MismatchedFile),
			ReadHandle.IsValid());
		CHECK_MESSAGE(TEXT("Opened mismatched-case file reported empty size"), ReadHandle->Size() > 0);
	}

	// And reading the contents back through the mismatched-case path should match what we wrote.
	{
		FString Loaded;
		REQUIRE_MESSAGE(FString::Printf(TEXT("LoadFileToString failed for mismatched-case file: %s"), *MismatchedFile),
			FFileHelper::LoadFileToString(Loaded, *MismatchedFile));
		// Case-SENSITIVE compare: FString::operator== is case-insensitive in UE, which would not byte-exactly
		// verify the round-tripped contents.
		CHECK_MESSAGE(FString::Printf(TEXT("Contents read through mismatched-case path did not match (got '%s')"), *Loaded),
			Loaded.Equals(FileContents, ESearchCase::CaseSensitive));
	}
}

// Two subdirectories whose names differ ONLY by case -- an uppercase "SUB" and a mixed-case "Sub" --
// each holding one uniquely-named file. Both files are requested through the same wrong-case directory
// prefix (".../parent/sub/..."). The platform-file case mapper caches the first-resolved real directory
// as THE mapping for that prefix; before the fix, that cached directory shadowed its case-sibling, so
// the file living in the sibling became unfindable.
//
// This can only happen on a case-sensitive filesystem; on case-insensitive volumes "SUB" and "Sub" are
// the same directory. The test detects that at runtime by counting the real on-disk subdirectories
// (readdir is not case-mapped) and skips when they collapse to one.
TEST_CASE_NAMED(FFileCompetingCaseDirectoriesTest, "System::Core::Misc::FileCompetingCaseDirectories", "[.][EditorContext][CriticalPriority][EngineFilter]")
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	IFileManager& FileManager = IFileManager::Get();

	const FString TestRoot = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(GetUEFileTestRoot(), FString::Printf(TEXT("FileCompetingCaseTest_%s"), *FGuid::NewGuid().ToString())));

	ON_SCOPE_EXIT
	{
		FileManager.DeleteDirectory(*TestRoot, /*bRequireExists*/false, /*bTree*/true);
	};

	// Resolve a wrong-case RequestPath and assert it maps to the file holding ExpectedContents.
	// Comparing contents (case-sensitively -- FString::operator== is case-insensitive in UE) proves we
	// resolved to the correct physical file, not merely to *a* file that happened to exist.
	auto CheckResolvesTo = [&PlatformFile](const TCHAR* What, const FString& RequestPath, const FString& ExpectedContents)
	{
		CHECK_MESSAGE(FString::Printf(TEXT("%s: FileExists failed for %s"), What, *RequestPath),
			PlatformFile.FileExists(*RequestPath));

		FString Loaded;
		REQUIRE_MESSAGE(FString::Printf(TEXT("%s: LoadFileToString failed for %s"), What, *RequestPath),
			FFileHelper::LoadFileToString(Loaded, *RequestPath));
		CHECK_MESSAGE(FString::Printf(TEXT("%s: resolved to the wrong file (got '%s', expected '%s')"), What, *Loaded, *ExpectedContents),
			Loaded.Equals(ExpectedContents, ESearchCase::CaseSensitive));
	};

	// One scenario builds a fresh competing-directory tree under <TestRoot>/<ScenarioDir>/Parent, then
	// looks up the two files. bQueryUpperDirFirst chooses which file is looked up first -- and the first
	// lookup is what pins the shared cache entry.
	auto RunScenario = [&](const TCHAR* ScenarioDir, bool bQueryUpperDirFirst)
	{
		const FString ParentDir = FPaths::Combine(TestRoot, ScenarioDir, TEXT("Parent"));
		const FString UpperDir  = FPaths::Combine(ParentDir, TEXT("SUB")); // uppercase sibling
		const FString MixedDir  = FPaths::Combine(ParentDir, TEXT("Sub")); // mixed-case sibling

		REQUIRE_MESSAGE(FString::Printf(TEXT("Failed to create %s"), *UpperDir), FileManager.MakeDirectory(*UpperDir, /*bTree*/true));
		FileManager.MakeDirectory(*MixedDir); // No-op on a case-insensitive FS (same directory as SUB).

		// Count the REAL on-disk subdirectories of Parent. readdir is not case-mapped, so this reflects the
		// actual filesystem: 2 => case-sensitive (run the scenario); fewer => case-insensitive (skip).
		int32 NumRealSubDirs = 0;
		PlatformFile.IterateDirectory(*ParentDir, [&NumRealSubDirs](const TCHAR*, bool bIsDir) { if (bIsDir) { ++NumRealSubDirs; } return true; });
		if (NumRealSubDirs < 2) //-V547
		{
			INFO("Filesystem is case-insensitive; competing-case directories cannot coexist. Skipping.");
			return;
		}

		// One uniquely-named file in each directory. The leaf names are distinct words (not case-variants
		// of each other), so a requested leaf unambiguously identifies which directory must contain it.
		const FString UpperFile     = FPaths::Combine(UpperDir, TEXT("UpperOnly.txt")); // exists only in SUB
		const FString MixedFile     = FPaths::Combine(MixedDir, TEXT("MixedOnly.txt")); // exists only in Sub
		const FString UpperContents = TEXT("payload-living-in-the-uppercase-dir");
		const FString MixedContents = TEXT("payload-living-in-the-mixedcase-dir");
		REQUIRE_MESSAGE(TEXT("Failed to write UpperOnly.txt"), FFileHelper::SaveStringToFile(UpperContents, *UpperFile));
		REQUIRE_MESSAGE(TEXT("Failed to write MixedOnly.txt"), FFileHelper::SaveStringToFile(MixedContents, *MixedFile));

		// Request both files through the SAME wrong-case directory prefix (".../parent/sub/", whose casing
		// matches neither real directory), so resolving each one drives the shared cached prefix entry.
		const FString ScenarioLower = FString(ScenarioDir).ToLower();
		const FString RequestUpperFile = FPaths::Combine(TestRoot, ScenarioLower, TEXT("parent"), TEXT("sub"), TEXT("upperonly.txt"));
		const FString RequestMixedFile = FPaths::Combine(TestRoot, ScenarioLower, TEXT("parent"), TEXT("sub"), TEXT("mixedonly.txt"));

		if (bQueryUpperDirFirst)
		{
			CheckResolvesTo(TEXT("SUB cached first -> find file in SUB"), RequestUpperFile, UpperContents);
			CheckResolvesTo(TEXT("SUB cached first -> find file in sibling Sub"), RequestMixedFile, MixedContents);
		}
		else
		{
			CheckResolvesTo(TEXT("Sub cached first -> find file in Sub"), RequestMixedFile, MixedContents);
			CheckResolvesTo(TEXT("Sub cached first -> find file in sibling SUB"), RequestUpperFile, UpperContents);
		}
	};

	// Run both orderings in independent subtrees (distinct cache keys) so the fix is validated regardless
	// of which of the two case-sibling directories gets cached as "canonical" first.
	RunScenario(TEXT("QueryUpperFirst"), /*bQueryUpperDirFirst*/true);
	RunScenario(TEXT("QueryMixedFirst"), /*bQueryUpperDirFirst*/false);
}

// Android low level tests never set GFilePathBase, so no FPaths location is writable there
// (see ConfigUtilitiesTest.cpp). The cooked-client run still covers Android.
#if !(PLATFORM_ANDROID && WITH_LOW_LEVEL_TESTS)

// DeleteDirectory() removes an empty directory and fails on a non-empty one; removing a tree is
// DeleteDirectoryRecursively()'s job. Nothing else in this file distinguishes the two.
TEST_CASE_NAMED(FFileDeleteDirectoryNonRecursiveTest, "System::Core::Misc::FileDeleteDirectoryNonRecursive", "[ClientContext][EditorContext][CriticalPriority][EngineFilter]")
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	auto CreateEmptyFile = [&PlatformFile](const FString& Path)
	{
		return TUniquePtr<IFileHandle>(PlatformFile.OpenWrite(*Path)).IsValid();
	};

	int32 NumRootsRun = 0;

	// Run against each root separately; a platform may back them with different filesystem implementations.
	auto RunContract = [&PlatformFile, &CreateEmptyFile, &NumRootsRun](const TCHAR* What, const FString& RootDir)
	{
		// No ConvertRelativePathToFull: FPaths::IsRelative() treats a "name:/" mount prefix as relative and
		// would prepend the base directory. Names are kept short because some device roots live on a host PC
		// with a 260-character path limit.
		const FString TestRoot = FPaths::Combine(RootDir, FString::Printf(TEXT("DDT_%s"), *FGuid::NewGuid().ToString().Left(8)));

		ON_SCOPE_EXIT
		{
			PlatformFile.DeleteDirectoryRecursively(*TestRoot);
		};

		// Skip roots that are missing or read-only here. The canary also catches a platform layer that silently
		// no-ops writes, which would otherwise let every case below pass vacuously.
		const FString CanaryFile = FPaths::Combine(TestRoot, TEXT("Canary.txt"));
		if (!PlatformFile.CreateDirectoryTree(*TestRoot) || !PlatformFile.DirectoryExists(*TestRoot)
			|| !CreateEmptyFile(CanaryFile) || !PlatformFile.FileExists(*CanaryFile))
		{
			INFO(FString::Printf(TEXT("%s: skipped, %s is not writable"), What, *TestRoot));
			return;
		}
		++NumRootsRun;

		REQUIRE_MESSAGE(FString::Printf(TEXT("%s: could not delete canary file %s"), What, *CanaryFile),
			PlatformFile.DeleteFile(*CanaryFile) && !PlatformFile.FileExists(*CanaryFile));

		{
			const FString EmptyDir = FPaths::Combine(TestRoot, TEXT("Empty"));
			REQUIRE_MESSAGE(FString::Printf(TEXT("%s: failed to create %s"), What, *EmptyDir),
				PlatformFile.CreateDirectoryTree(*EmptyDir));

			CHECK_MESSAGE(FString::Printf(TEXT("%s: DeleteDirectory failed on empty directory %s"), What, *EmptyDir),
				PlatformFile.DeleteDirectory(*EmptyDir));
			CHECK_MESSAGE(FString::Printf(TEXT("%s: empty directory still exists after DeleteDirectory: %s"), What, *EmptyDir),
				!PlatformFile.DirectoryExists(*EmptyDir));
		}

		{
			const FString FileDir  = FPaths::Combine(TestRoot, TEXT("HasFile"));
			const FString KeptFile = FPaths::Combine(FileDir, TEXT("Keep.txt"));
			REQUIRE_MESSAGE(FString::Printf(TEXT("%s: failed to create %s"), What, *FileDir),
				PlatformFile.CreateDirectoryTree(*FileDir));
			REQUIRE_MESSAGE(FString::Printf(TEXT("%s: failed to create %s"), What, *KeptFile),
				CreateEmptyFile(KeptFile));

			CHECK_MESSAGE(FString::Printf(TEXT("%s: DeleteDirectory reported success on non-empty directory %s"), What, *FileDir),
				!PlatformFile.DeleteDirectory(*FileDir));
			CHECK_MESSAGE(FString::Printf(TEXT("%s: DeleteDirectory destroyed a file it should not have touched: %s"), What, *KeptFile),
				PlatformFile.FileExists(*KeptFile));
			CHECK_MESSAGE(FString::Printf(TEXT("%s: non-empty directory was removed: %s"), What, *FileDir),
				PlatformFile.DirectoryExists(*FileDir));
		}

		{
			const FString ParentDir = FPaths::Combine(TestRoot, TEXT("HasSubDir"));
			const FString ChildDir  = FPaths::Combine(ParentDir, TEXT("Child"));
			REQUIRE_MESSAGE(FString::Printf(TEXT("%s: failed to create %s"), What, *ChildDir),
				PlatformFile.CreateDirectoryTree(*ChildDir));

			CHECK_MESSAGE(FString::Printf(TEXT("%s: DeleteDirectory reported success on a directory with a subdirectory: %s"), What, *ParentDir),
				!PlatformFile.DeleteDirectory(*ParentDir));
			CHECK_MESSAGE(FString::Printf(TEXT("%s: DeleteDirectory destroyed a subdirectory it should not have touched: %s"), What, *ChildDir),
				PlatformFile.DirectoryExists(*ChildDir));
		}

		// The recursive form must still take a populated tree.
		{
			const FString TreeRoot   = FPaths::Combine(TestRoot, TEXT("Tree"));
			const FString NestedDir  = FPaths::Combine(TreeRoot, TEXT("Nested"));
			const FString NestedFile = FPaths::Combine(NestedDir, TEXT("Deep.txt"));
			REQUIRE_MESSAGE(FString::Printf(TEXT("%s: failed to create %s"), What, *NestedDir),
				PlatformFile.CreateDirectoryTree(*NestedDir));
			REQUIRE_MESSAGE(FString::Printf(TEXT("%s: failed to create %s"), What, *NestedFile),
				CreateEmptyFile(NestedFile));

			CHECK_MESSAGE(FString::Printf(TEXT("%s: DeleteDirectoryRecursively failed on %s"), What, *TreeRoot),
				PlatformFile.DeleteDirectoryRecursively(*TreeRoot));
			CHECK_MESSAGE(FString::Printf(TEXT("%s: tree still exists after DeleteDirectoryRecursively: %s"), What, *TreeRoot),
				!PlatformFile.DirectoryExists(*TreeRoot));
		}

		// Return value is deliberately not asserted: platforms disagree on deleting a missing directory.
		{
			const FString MissingDir = FPaths::Combine(TestRoot, TEXT("NeverCreated"));
			PlatformFile.DeleteDirectory(*MissingDir);
			CHECK_MESSAGE(FString::Printf(TEXT("%s: DeleteDirectory created %s"), What, *MissingDir),
				!PlatformFile.DirectoryExists(*MissingDir));
		}

		// An over-long filename may be relocated by the platform layer, leaving the directory empty to the OS
		// but not to the engine. A non-recursive delete must still refuse it.
		{
			const FString LongNameDir = FPaths::Combine(TestRoot, TEXT("Long"));
			// 65 bytes: the shortest name over the 64-byte limit some filesystems impose.
			const FString LongName    = FString::ChrN(61, TEXT('a')) + TEXT(".txt");
			const FString LongFile    = FPaths::Combine(LongNameDir, LongName);
			REQUIRE_MESSAGE(FString::Printf(TEXT("%s: failed to create %s"), What, *LongNameDir),
				PlatformFile.CreateDirectoryTree(*LongNameDir));
			REQUIRE_MESSAGE(FString::Printf(TEXT("%s: failed to create %s"), What, *LongFile),
				CreateEmptyFile(LongFile));

			CHECK_MESSAGE(FString::Printf(TEXT("%s: DeleteDirectory reported success on a directory holding a long-named file: %s"), What, *LongNameDir),
				!PlatformFile.DeleteDirectory(*LongNameDir));
			CHECK_MESSAGE(FString::Printf(TEXT("%s: the long-named file did not survive DeleteDirectory: %s"), What, *LongFile),
				PlatformFile.FileExists(*LongFile));

			CHECK_MESSAGE(FString::Printf(TEXT("%s: DeleteDirectoryRecursively failed on %s"), What, *LongNameDir),
				PlatformFile.DeleteDirectoryRecursively(*LongNameDir));
			CHECK_MESSAGE(FString::Printf(TEXT("%s: directory survived DeleteDirectoryRecursively: %s"), What, *LongNameDir),
				!PlatformFile.DirectoryExists(*LongNameDir));
		}
	};

	// Platforms often back these with different filesystem implementations.
	TArray<TPair<const TCHAR*, FString>> Roots;
	Roots.Emplace(TEXT("TempDir"), FPlatformProcess::UserTempDir());
	Roots.Emplace(TEXT("SavedDir"), FPaths::ProjectSavedDir());
	if (FPaths::HasProjectPersistentDownloadDir())
	{
		Roots.Emplace(TEXT("PersistentDownloadDir"), FPaths::ProjectPersistentDownloadDir());
	}

	for (const TPair<const TCHAR*, FString>& Root : Roots)
	{
		if (!Root.Value.IsEmpty())
		{
			RunContract(Root.Key, Root.Value);
		}
	}

	CHECK_MESSAGE(FString(TEXT("No writable root was available; nothing was tested.")), NumRootsRun > 0);
}

#endif // !(PLATFORM_ANDROID && WITH_LOW_LEVEL_TESTS)

#endif //WITH_TESTS
