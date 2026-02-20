// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/UnrealString.h"
#include "Engine/Engine.h"
#include "HAL/FileManager.h"
#include "Logging/LogMacros.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Utils/TmvMediaPathUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::TmvMedia::Tests
{
	/** Test Utility to create temporary directories and delete them when done. */
	struct FTestFilesAndDirectories
	{
		~FTestFilesAndDirectories()
		{
			for (const FString& File : CreatedFiles)
			{
				IFileManager::Get().Delete(*File);
			}

			for(const FString& Directory : ReverseIterate(CreatedDirectories))
			{
				IFileManager::Get().DeleteDirectory(*Directory);
			}
		}

		bool MakeDirectory(const FString& InPath)
		{
			if (FPaths::DirectoryExists(InPath))
			{
				return true;
			}
			if (IFileManager::Get().MakeDirectory(*InPath))
			{
				CreatedDirectories.Add(InPath);
				return true;
			}
			return false;
		}

		bool MakeFile(const FString& InFilepath)
		{
			if (FPaths::FileExists(InFilepath))
			{
				return true;
			}
			const TUniquePtr<FArchive> FileWriter(IFileManager::Get().CreateFileWriter(*InFilepath));
			if (FileWriter)
			{
				int32 value = 1234;
				(*FileWriter) << value;
				CreatedFiles.Add(InFilepath);
				return true;
			}
			return false;
		}


	private:
		TArray<FString> CreatedDirectories;
		TArray<FString> CreatedFiles;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTmvMediaSanitizePathTests, "System.Plugins.TmvMedia.SanitizePath", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FTmvMediaSanitizePathTests::RunTest(const FString& Parameters)
{
	using namespace UE::TmvMedia::Tests;
	
	// The test needs some existing files in different folders.
	FTestFilesAndDirectories TestFilesAndDirectories;

	auto MakeTempTestFileAndPath = [&TestFilesAndDirectories](const FString& InBasePath)
	{
		const FString MoviesDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(InBasePath, TEXT("Movies")));
		const FString SequenceDirectory = FPaths::Combine(MoviesDirectory, TEXT("TmvMediaTestSequence"));
		const FString SequenceImgPath = FPaths::Combine(SequenceDirectory, TEXT("Image0000.exr"));
		if (TestFilesAndDirectories.MakeDirectory(MoviesDirectory))
		{
			if (TestFilesAndDirectories.MakeDirectory(SequenceDirectory))
			{
				return TestFilesAndDirectories.MakeFile(SequenceImgPath);
			}
		}
		return false;
	};

	// Prepare temporary files under different base paths. We want the Content vs Project one to test priority.
	bool bSetupSuccess = true;
	bSetupSuccess &= MakeTempTestFileAndPath(FPaths::ProjectContentDir());
	bSetupSuccess &= MakeTempTestFileAndPath(FPaths::ProjectDir());
	bSetupSuccess &= MakeTempTestFileAndPath(FPaths::EngineDir());

	// If the setup failed, issue a warning to help troubleshooting CIS.
	if (!bSetupSuccess)
	{
		AddWarning(TEXT("Failed to create the test media files and folders."));
	}

	// ---- Tests Begin here

	// Testing GetSanitizedPath
	auto TestSanitizePath = [this](const FString& InPath, const FString& InExpectedResult, FString& OutError)
	{
		const FString SanitizedPath = UE::TmvMedia::PathUtils::GetSanitizedPath(InPath);
		if (SanitizedPath != InExpectedResult)
		{
			OutError = FString::Printf(TEXT("GetSanitizedPath failed: Input: \"%s\" Result: \"%s\" Expected \"%s\""), *InPath, *SanitizedPath, *InExpectedResult);
			return false;
		}
		return true;
	};

	// Testing ConvertPathToFull, this is the complement to GetSanitizedPath.
	auto TestConvertPathToFull = [this](const FString& InSanitizedPath, const FString& InExpectedResult, FString& OutError)
	{
		const FString FullPath = UE::TmvMedia::PathUtils::ConvertSanitizedPathToFull(InSanitizedPath);
		if (FullPath != InExpectedResult)
		{
			OutError = FString::Printf(TEXT("ConvertPathToFull failed: Input: \"%s\" Result: \"%s\" Expected: \"%s\""), *InSanitizedPath, *FullPath, *InExpectedResult);
			return false;
		}
		return true;
	};

	FString Error;
	
	// Empty path
	AddErrorIfFalse(TestSanitizePath(TEXT(""), TEXT(""), Error), Error);
	
	{
		// ------------- Already sanitized paths ----------------
		{
			// directory only - existing
			const FString ExpectedSanitized = TEXT("./Movies/TmvMediaTestSequence");
			AddErrorIfFalse(TestSanitizePath(TEXT("./Movies/TmvMediaTestSequence"), ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("./Movies/TmvMediaTestSequence/"), ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT(".\\Movies\\TmvMediaTestSequence"), ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT(".\\Movies\\TmvMediaTestSequence\\"), ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("\".\\Movies\\TmvMediaTestSequence\""), ExpectedSanitized, Error), Error);

			const FString ExpectedFull = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()), TEXT("Movies/TmvMediaTestSequence"));
			AddErrorIfFalse(TestConvertPathToFull(ExpectedSanitized, ExpectedFull, Error), Error);
		}		
		{
			// directory only - non-existing
			const FString ExpectedSanitized = TEXT("./Movies/TmvMediaTestSequenceNotExisting");
			AddErrorIfFalse(TestSanitizePath(TEXT("./Movies/TmvMediaTestSequenceNotExisting"), ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("./Movies/TmvMediaTestSequenceNotExisting/"), ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT(".\\Movies\\TmvMediaTestSequenceNotExisting"), ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT(".\\Movies\\TmvMediaTestSequenceNotExisting\\"), ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("\".\\Movies\\TmvMediaTestSequenceNotExisting\""), ExpectedSanitized, Error), Error);

			const FString ExpectedFull = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()), TEXT("Movies/TmvMediaTestSequenceNotExisting"));
			AddErrorIfFalse(TestConvertPathToFull(ExpectedSanitized, ExpectedFull, Error), Error);
		}
		{
			// Already sanitized - with filename - existing
			const FString ExpectedSanitized = TEXT("./Movies/TmvMediaTestSequence/Image0000.exr");
			AddErrorIfFalse(TestSanitizePath(TEXT("./Movies/TmvMediaTestSequence/Image0000.exr"), ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT(".\\Movies\\TmvMediaTestSequence\\Image0000.exr"), ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("\".\\Movies\\TmvMediaTestSequence\\Image0000.exr\""), ExpectedSanitized, Error), Error);

			const FString ExpectedFull = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()), TEXT("Movies/TmvMediaTestSequence/Image0000.exr"));
			AddErrorIfFalse(TestConvertPathToFull(ExpectedSanitized, ExpectedFull, Error), Error);
		}
		{
			// Already sanitized - with filename - non-existing
			const FString ExpectedSanitized = TEXT("./Movies/TmvMediaTestSequenceNotExisting/Image0000.exr");
			AddErrorIfFalse(TestSanitizePath(TEXT("./Movies/TmvMediaTestSequenceNotExisting/Image0000.exr"), ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT(".\\Movies\\TmvMediaTestSequenceNotExisting\\Image0000.exr"), ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("\".\\Movies\\TmvMediaTestSequenceNotExisting\\Image0000.exr\""), ExpectedSanitized, Error), Error);

			const FString ExpectedFull = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()), TEXT("Movies/TmvMediaTestSequenceNotExisting/Image0000.exr"));
			AddErrorIfFalse(TestConvertPathToFull(ExpectedSanitized, ExpectedFull, Error), Error);
		}
	}
	
	{
		// ------------- Project Relative ----------------
		{
			// directory only - existing
			const FString ExpectedSanitized = TEXT("./Movies/TmvMediaTestSequence");
			const FString ProjectRelative = FPaths::Combine(FPaths::ProjectDir(), TEXT("Movies/TmvMediaTestSequence"));
			AddErrorIfFalse(TestSanitizePath(ProjectRelative, ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(FPaths::ConvertRelativePathToFull(ProjectRelative), ExpectedSanitized, Error), Error);

			const FString ExpectedFull = FPaths::ConvertRelativePathToFull(ProjectRelative);
			AddErrorIfFalse(TestConvertPathToFull(ExpectedSanitized, ExpectedFull, Error), Error);
		}
		{
			// directory only - non-existing ---- Experimental
			const FString ExpectedSanitized = TEXT("./Movies/TmvMediaTestSequenceNotExisting");
			const FString ProjectRelative = FPaths::Combine(FPaths::ProjectDir(), TEXT("Movies/TmvMediaTestSequenceNotExisting"));
			AddErrorIfFalse(TestSanitizePath(ProjectRelative, ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(FPaths::ConvertRelativePathToFull(ProjectRelative), ExpectedSanitized, Error), Error);

			const FString ExpectedFull = FPaths::ConvertRelativePathToFull(ProjectRelative);
			AddErrorIfFalse(TestConvertPathToFull(ExpectedSanitized, ExpectedFull, Error), Error);
		}
		{
			// with filename - existing
			const FString ExpectedSanitized = TEXT("./Movies/TmvMediaTestSequence/Image0000.exr");
			const FString ProjectRelative = FPaths::Combine(FPaths::ProjectDir(), TEXT("Movies/TmvMediaTestSequence/Image0000.exr"));
			AddErrorIfFalse(TestSanitizePath(ProjectRelative, ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(FPaths::ConvertRelativePathToFull(ProjectRelative), ExpectedSanitized, Error), Error);

			const FString ExpectedFull = FPaths::ConvertRelativePathToFull(ProjectRelative);
			AddErrorIfFalse(TestConvertPathToFull(ExpectedSanitized, ExpectedFull, Error), Error);
		}
		{
			// with filename - non-existing ---- Experimental
			const FString ExpectedSanitized = TEXT("./Movies/TmvMediaTestSequenceNotExisting/Image0000.exr");
			const FString ProjectRelative = FPaths::Combine(FPaths::ProjectDir(), TEXT("Movies/TmvMediaTestSequenceNotExisting/Image0000.exr"));
			AddErrorIfFalse(TestSanitizePath(ProjectRelative, ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(FPaths::ConvertRelativePathToFull(ProjectRelative), ExpectedSanitized, Error), Error);

			const FString ExpectedFull = FPaths::ConvertRelativePathToFull(ProjectRelative);
			AddErrorIfFalse(TestConvertPathToFull(ExpectedSanitized, ExpectedFull, Error), Error);
		}
	}

	{
		// ------------- Content relative -------------
		// Note: Non-existing content relative can't be done with this syntax. Testing only existing files and directories.
		{
			// directory only - existing
			const FString ExpectedSanitized = TEXT("./Content/Movies/TmvMediaTestSequence");
			const FString ContentRelative = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Movies/TmvMediaTestSequence"));
			AddErrorIfFalse(TestSanitizePath(ContentRelative, ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(FPaths::ConvertRelativePathToFull(ContentRelative), ExpectedSanitized, Error), Error);

			const FString ExpectedFull = FPaths::ConvertRelativePathToFull(ContentRelative);
			AddErrorIfFalse(TestConvertPathToFull(ExpectedSanitized, ExpectedFull, Error), Error);
		}
		{
			// With filename - existing
			const FString ExpectedSanitized = TEXT("./Content/Movies/TmvMediaTestSequence/Image0000.exr");
			const FString ContentRelative = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Movies/TmvMediaTestSequence/Image0000.exr"));
			AddErrorIfFalse(TestSanitizePath(ContentRelative, ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(FPaths::ConvertRelativePathToFull(ContentRelative), ExpectedSanitized, Error), Error);

			const FString ExpectedFull = FPaths::ConvertRelativePathToFull(ContentRelative);
			AddErrorIfFalse(TestConvertPathToFull(ExpectedSanitized, ExpectedFull, Error), Error);
		}
	}

	{
		// ------------- Outside of project (ex: engine) -------------
		// expect absolute path
		{
			// directory only - existing
			const FString EngineRelative = FPaths::Combine(FPaths::EngineDir(), TEXT("Movies/TmvMediaTestSequence"));
			const FString EngineAbsolute = FPaths::ConvertRelativePathToFull(EngineRelative);
			const FString ExpectedSanitized = EngineAbsolute;
			
			AddErrorIfFalse(TestSanitizePath(EngineRelative, ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(EngineAbsolute, ExpectedSanitized, Error), Error);

			AddErrorIfFalse(TestConvertPathToFull(ExpectedSanitized, EngineAbsolute, Error), Error);
		}

		{
			// directory only - non-existing
			const FString EngineRelative = FPaths::Combine(FPaths::EngineDir(), TEXT("Movies/TmvMediaTestSequenceNotExisting"));
			const FString EngineAbsolute = FPaths::ConvertRelativePathToFull(EngineRelative);
			const FString ExpectedSanitized = EngineAbsolute;
			
			AddErrorIfFalse(TestSanitizePath(EngineRelative, ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(EngineAbsolute, ExpectedSanitized, Error), Error);

			AddErrorIfFalse(TestConvertPathToFull(ExpectedSanitized, EngineAbsolute, Error), Error);
		}
		
		{
			// with filename - existing
			const FString EngineRelative = FPaths::Combine(FPaths::EngineDir(), TEXT("Movies/TmvMediaTestSequence/Image0000.exr"));
			const FString EngineAbsolute = FPaths::ConvertRelativePathToFull(EngineRelative);
			const FString ExpectedSanitized = EngineAbsolute;
			
			AddErrorIfFalse(TestSanitizePath(EngineRelative, ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(EngineAbsolute, ExpectedSanitized, Error), Error);

			AddErrorIfFalse(TestConvertPathToFull(ExpectedSanitized, EngineAbsolute, Error), Error);
		}

		{
			// with filename - non-existing
			const FString EngineRelative = FPaths::Combine(FPaths::EngineDir(), TEXT("Movies/TmvMediaTestSequenceNotExisting/Image0000.exr"));
			const FString EngineAbsolute = FPaths::ConvertRelativePathToFull(EngineRelative);
			const FString ExpectedSanitized = EngineAbsolute;
			
			AddErrorIfFalse(TestSanitizePath(EngineRelative, ExpectedSanitized, Error), Error);
			AddErrorIfFalse(TestSanitizePath(EngineAbsolute, ExpectedSanitized, Error), Error);

			AddErrorIfFalse(TestConvertPathToFull(ExpectedSanitized, EngineAbsolute, Error), Error);
		}
	}

	{
		// ------------- Project relative with Token -------------
		// Note: also testing "sanitization" of paths with tokens.
		{
			// directory only - existing
			FString Expected = TEXT("{project_dir}/Movies/TmvMediaTestSequence");

			AddErrorIfFalse(TestSanitizePath(TEXT("{project_dir}/Movies/TmvMediaTestSequence"), Expected, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("{project_dir}/Movies/TmvMediaTestSequence/"), Expected, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("{project_dir}\\Movies\\TmvMediaTestSequence"), Expected, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("{project_dir}\\Movies\\TmvMediaTestSequence\\"), Expected, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("\"{project_dir}\\Movies\\TmvMediaTestSequence\""), Expected, Error), Error);

			AddErrorIfFalse(TestSanitizePath(Expected, Expected, Error), Error);

			const FString ExpectedFull = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()), TEXT("Movies/TmvMediaTestSequence"));
			AddErrorIfFalse(TestConvertPathToFull(Expected, ExpectedFull, Error), Error);
		}
		{
			// directory only - non-existing
			FString Expected = TEXT("{project_dir}/Movies/TmvMediaTestSequenceNotExisting");

			AddErrorIfFalse(TestSanitizePath(TEXT("{project_dir}/Movies/TmvMediaTestSequenceNotExisting"), Expected, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("{project_dir}/Movies/TmvMediaTestSequenceNotExisting/"), Expected, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("{project_dir}\\Movies\\TmvMediaTestSequenceNotExisting"), Expected, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("{project_dir}\\Movies\\TmvMediaTestSequenceNotExisting\\"), Expected, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("\"{project_dir}\\Movies\\TmvMediaTestSequenceNotExisting\""), Expected, Error), Error);

			AddErrorIfFalse(TestSanitizePath(Expected, Expected, Error), Error);

			const FString ExpectedFull = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()), TEXT("Movies/TmvMediaTestSequenceNotExisting"));
			AddErrorIfFalse(TestConvertPathToFull(Expected, ExpectedFull, Error), Error);
		}
		{
			// with filename - existing
			FString Expected = TEXT("{project_dir}/Movies/TmvMediaTestSequence/Image0000.exr");
			AddErrorIfFalse(TestSanitizePath(TEXT("{project_dir}/Movies/TmvMediaTestSequence/Image0000.exr"), Expected, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("{project_dir}\\Movies\\TmvMediaTestSequence\\Image0000.exr"), Expected, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("\"{project_dir}\\Movies\\TmvMediaTestSequence\\Image0000.exr\""), Expected, Error), Error);

			const FString ExpectedFull = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()), TEXT("Movies/TmvMediaTestSequence/Image0000.exr"));
			AddErrorIfFalse(TestConvertPathToFull(Expected, ExpectedFull, Error), Error);
		}
		{
			// with filename - non-existing
			FString Expected = TEXT("{project_dir}/Movies/TmvMediaTestSequenceNotExisting/Image0000.exr");
			AddErrorIfFalse(TestSanitizePath(TEXT("{project_dir}/Movies/TmvMediaTestSequenceNotExisting/Image0000.exr"), Expected, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("{project_dir}\\Movies\\TmvMediaTestSequenceNotExisting\\Image0000.exr"), Expected, Error), Error);
			AddErrorIfFalse(TestSanitizePath(TEXT("\"{project_dir}\\Movies\\TmvMediaTestSequenceNotExisting\\Image0000.exr\""), Expected, Error), Error);

			const FString ExpectedFull = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()), TEXT("Movies/TmvMediaTestSequenceNotExisting/Image0000.exr"));
			AddErrorIfFalse(TestConvertPathToFull(Expected, ExpectedFull, Error), Error);
		}
	}

	{
		// ------------- Engine relative with Token -------------
		{
			// directory only - existing
			FString Expected = TEXT("{engine_dir}/Movies/TmvMediaTestSequence");
			AddErrorIfFalse(TestSanitizePath(Expected, Expected, Error), Error);

			const FString ExpectedFull = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::EngineDir()), TEXT("Movies/TmvMediaTestSequence"));
			AddErrorIfFalse(TestConvertPathToFull(Expected, ExpectedFull, Error), Error);
		}
		{
			// directory only - non-existing
			FString Expected = TEXT("{engine_dir}/Movies/TmvMediaTestSequenceNotExisting");
			AddErrorIfFalse(TestSanitizePath(Expected, Expected, Error), Error);

			const FString ExpectedFull = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::EngineDir()), TEXT("Movies/TmvMediaTestSequenceNotExisting"));
			AddErrorIfFalse(TestConvertPathToFull(Expected, ExpectedFull, Error), Error);
		}
		{
			// with filename - existing
			FString Expected = TEXT("{engine_dir}/Movies/TmvMediaTestSequence/Image0000.exr");
			AddErrorIfFalse(TestSanitizePath(Expected, Expected, Error), Error);

			const FString ExpectedFull = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::EngineDir()), TEXT("Movies/TmvMediaTestSequence/Image0000.exr"));
			AddErrorIfFalse(TestConvertPathToFull(Expected, ExpectedFull, Error), Error);
		}
		{
			// with filename - existing
			FString Expected = TEXT("{engine_dir}/Movies/TmvMediaTestSequenceNotExisting/Image0000.exr");
			AddErrorIfFalse(TestSanitizePath(Expected, Expected, Error), Error);

			const FString ExpectedFull = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::EngineDir()), TEXT("Movies/TmvMediaTestSequenceNotExisting/Image0000.exr"));
			AddErrorIfFalse(TestConvertPathToFull(Expected, ExpectedFull, Error), Error);
		}
	}

	return !HasAnyErrors();
}

#endif
