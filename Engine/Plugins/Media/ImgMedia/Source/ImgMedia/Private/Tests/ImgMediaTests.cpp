// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "HAL/FileManager.h"
#include "Logging/LogMacros.h"
#include "Misc/AutomationTest.h"

#include "Assets/ImgMediaMipMapInfo.h"
#include "ImgMediaSource.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImgMediaTests, "System.Plugins.ImgMedia.TileSelection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImgMediaTests::RunTest(const FString& Parameters)
{
	{
		// Single continuous region
		FImgMediaTileSelection Selection = FImgMediaTileSelection(10, 10);
		for (int32 Ty = 3; Ty < 7; Ty++)
		{
			for (int32 Tx = 1; Tx < 6; Tx++)
			{
				Selection.SetVisible(Tx, Ty);
			}
		}

		FIntRect R0 = Selection.GetVisibleRegion();
		FIntRect R1 = Selection.GetVisibleRegions()[0];
		AddErrorIfFalse(R0 == R1, TEXT("FImgMediaTests: Mismatched tile regions."));
	}

	{
		//Two regions on both sides
		FImgMediaTileSelection Selection = FImgMediaTileSelection(10, 10);
		for (int32 Ty = 0; Ty < 10; Ty++)
		{
			for (int32 Tx = 0; Tx < 2; Tx++)
			{
				Selection.SetVisible(Tx, Ty);
			}

			for (int32 Tx = 8; Tx < 10; Tx++)
			{
				Selection.SetVisible(Tx, Ty);
			}
		}
		TArray<FIntRect> Result = Selection.GetVisibleRegions();

		bool bExpectedNum = Result.Num() == 2;
		if (bExpectedNum)
		{
			AddErrorIfFalse(Result[0] == FIntRect(FIntPoint(0, 0), FIntPoint(2, 10)), TEXT("FImgMediaTests: Mismatched tile regions."));
			AddErrorIfFalse(Result[1] == FIntRect(FIntPoint(8, 0), FIntPoint(10, 10)), TEXT("FImgMediaTests: Mismatched tile regions."));
		}
		else
		{
			AddError(TEXT("FImgMediaTests: Expected 2 regions."));
		}
	}

	{
		//Each row has a different length, resulting in one region for each row with the current algo.
		FImgMediaTileSelection Selection = FImgMediaTileSelection(10, 10);
		for (int32 Ty = 0; Ty < 10; Ty++)
		{
			for (int32 Tx = 0; Tx < Ty + 1; Tx++)
			{
				Selection.SetVisible(Tx, Ty);
			}
		}

		TArray<FIntRect> Result = Selection.GetVisibleRegions();

		AddErrorIfFalse(Result.Num() == 10, TEXT("FImgMediaTests: Expected 10 regions."));
	}

	{
		//Worst case: checkerboard pattern where each tile becomes a region.
		FImgMediaTileSelection Selection = FImgMediaTileSelection(4, 4);
		Selection.SetVisible(0, 0); Selection.SetVisible(2, 0);
		Selection.SetVisible(1, 1); Selection.SetVisible(3, 1);
		Selection.SetVisible(0, 2); Selection.SetVisible(2, 2);
		Selection.SetVisible(1, 3); Selection.SetVisible(3, 3);

		TArray<FIntRect> Result = Selection.GetVisibleRegions();

		AddErrorIfFalse(Result.Num() == 8, TEXT("FImgMediaTests: Expected 8 regions."));
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImgMediaSanitizePathTests, "System.Plugins.ImgMedia.SanitizePath", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImgMediaSanitizePathTests::RunTest(const FString& Parameters)
{
	// Setup the test, needs some existing files in different folders
	TArray<FString> CreatedDirectories;
	TArray<FString> CreatedFiles;
	
	auto MakeDirectory = [&CreatedDirectories](const FString& InPath) -> bool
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
	};

	auto MakeFile = [&CreatedFiles](const FString& InFilepath) -> bool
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
	};

	{
		const FString ContentMoviesDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Movies")));
		const FString ContentSequenceDirectory = FPaths::Combine(ContentMoviesDirectory, TEXT("ImgMediaTestSequence"));
		const FString ContentSequenceImgPath = FPaths::Combine(ContentSequenceDirectory, TEXT("Image0000.exr"));
		MakeDirectory(ContentMoviesDirectory);
		MakeDirectory(ContentSequenceDirectory);
		MakeFile(ContentSequenceImgPath);
	}
	{
		const FString ProjectMoviesDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("Movies")));
		const FString ProjectSequenceDirectory = FPaths::Combine(ProjectMoviesDirectory, TEXT("ImgMediaTestSequence"));
		const FString ProjectSequenceImgPath = FPaths::Combine(ProjectSequenceDirectory, TEXT("Image0000.exr"));
		MakeDirectory(ProjectMoviesDirectory);
		MakeDirectory(ProjectSequenceDirectory);
		MakeFile(ProjectSequenceImgPath);
	}
	{
		const FString EngineMoviesDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineDir(), TEXT("Movies")));
		const FString EngineSequenceDirectory = FPaths::Combine(EngineMoviesDirectory, TEXT("ImgMediaTestSequence"));
		const FString EngineSequenceImgPath = FPaths::Combine(EngineSequenceDirectory, TEXT("Image0000.exr"));
		MakeDirectory(EngineMoviesDirectory);
		MakeDirectory(EngineSequenceDirectory);
		MakeFile(EngineSequenceImgPath);
	}
	
	ON_SCOPE_EXIT
	{
		for (const FString& File : CreatedFiles)
		{
			IFileManager::Get().Delete(*File);
		}
		
		for(const FString& Directory : ReverseIterate(CreatedDirectories))
		{
			IFileManager::Get().DeleteDirectory(*Directory);
		}
	};

	// ---- Tests Begin here

	auto TestSanitizeTokenizedPath = [this](const FString& InPath, const FString& InExpectedResult, FString& OutError)
	{
		const FString SanitizedPath = UImgMediaSource::SanitizeTokenizedSequencePath(InPath);
		if (SanitizedPath != InExpectedResult)
		{
			OutError = FString::Printf(TEXT("SanitizeTokenizedSequencePath failed: Input: \"%s\" Result: \"%s\" Expected \"%s\""), *InPath, *SanitizedPath, *InExpectedResult);
			return false;
		}
		return true;
	};

	FString Error;
	
	// Empty path
	AddErrorIfFalse(TestSanitizeTokenizedPath(TEXT(""), TEXT(""), Error), Error);

	// Already sanitized
	AddErrorIfFalse(TestSanitizeTokenizedPath(TEXT("./Movies/ImgMediaTestSequence"), TEXT("./Movies/ImgMediaTestSequence"), Error), Error);
	AddErrorIfFalse(TestSanitizeTokenizedPath(TEXT("./Movies/ImgMediaTestSequence/"), TEXT("./Movies/ImgMediaTestSequence"), Error), Error);
	AddErrorIfFalse(TestSanitizeTokenizedPath(TEXT(".\\Movies\\ImgMediaTestSequence"), TEXT("./Movies/ImgMediaTestSequence"), Error), Error);
	AddErrorIfFalse(TestSanitizeTokenizedPath(TEXT(".\\Movies\\ImgMediaTestSequence\\"), TEXT("./Movies/ImgMediaTestSequence"), Error), Error);
	AddErrorIfFalse(TestSanitizeTokenizedPath(TEXT("\".\\Movies\\ImgMediaTestSequence\""), TEXT("./Movies/ImgMediaTestSequence"), Error), Error);

	// With the filename (it should remove it)
	AddErrorIfFalse(TestSanitizeTokenizedPath(TEXT("./Movies/ImgMediaTestSequence/Image0000.exr"), TEXT("./Movies/ImgMediaTestSequence"), Error), Error);
	AddErrorIfFalse(TestSanitizeTokenizedPath(TEXT(".\\Movies\\ImgMediaTestSequence\\Image0000.exr"), TEXT("./Movies/ImgMediaTestSequence"), Error), Error);
	AddErrorIfFalse(TestSanitizeTokenizedPath(TEXT("\".\\Movies\\ImgMediaTestSequence\\Image0000.exr\""), TEXT("./Movies/ImgMediaTestSequence"), Error), Error);
	
	{
		// Project relative
		FString ProjectRelative = FPaths::Combine(FPaths::ProjectDir(), TEXT("Movies/ImgMediaTestSequence"));
		AddErrorIfFalse(TestSanitizeTokenizedPath(ProjectRelative, TEXT("./Movies/ImgMediaTestSequence"), Error), Error);
		AddErrorIfFalse(TestSanitizeTokenizedPath(FPaths::ConvertRelativePathToFull(ProjectRelative), TEXT("./Movies/ImgMediaTestSequence"), Error), Error);

		// With filename
		ProjectRelative = FPaths::Combine(ProjectRelative, TEXT("Image0000.exr"));
		AddErrorIfFalse(TestSanitizeTokenizedPath(ProjectRelative, TEXT("./Movies/ImgMediaTestSequence"), Error), Error);
		AddErrorIfFalse(TestSanitizeTokenizedPath(FPaths::ConvertRelativePathToFull(ProjectRelative), TEXT("./Movies/ImgMediaTestSequence"), Error), Error);
	}

	{
		// Content relative
		FString ContentRelative = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Movies/ImgMediaTestSequence"));
		AddErrorIfFalse(TestSanitizeTokenizedPath(ContentRelative, TEXT("./Movies/ImgMediaTestSequence"), Error), Error);
		AddErrorIfFalse(TestSanitizeTokenizedPath(FPaths::ConvertRelativePathToFull(ContentRelative), TEXT("./Movies/ImgMediaTestSequence"), Error), Error);

		// With filename
		ContentRelative = FPaths::Combine(ContentRelative, TEXT("Image0000.exr"));
		AddErrorIfFalse(TestSanitizeTokenizedPath(ContentRelative, TEXT("./Movies/ImgMediaTestSequence"), Error), Error);
		AddErrorIfFalse(TestSanitizeTokenizedPath(FPaths::ConvertRelativePathToFull(ContentRelative), TEXT("./Movies/ImgMediaTestSequence"), Error), Error);
	}

	{
		// Outside of project (ex: engine), expect absolute path
		FString EngineRelative = FPaths::Combine(FPaths::EngineDir(), TEXT("Movies/ImgMediaTestSequence"));
		FString EngineRelativeFull = FPaths::ConvertRelativePathToFull(EngineRelative);	// expected
		AddErrorIfFalse(TestSanitizeTokenizedPath(EngineRelative, EngineRelativeFull, Error), Error);
		AddErrorIfFalse(TestSanitizeTokenizedPath(FPaths::ConvertRelativePathToFull(EngineRelative), EngineRelativeFull, Error), Error);

		// With filename
		EngineRelative = FPaths::Combine(EngineRelative,  TEXT("Image0000.exr"));
		AddErrorIfFalse(TestSanitizeTokenizedPath(EngineRelative, EngineRelativeFull, Error), Error);
		AddErrorIfFalse(TestSanitizeTokenizedPath(FPaths::ConvertRelativePathToFull(EngineRelative), EngineRelativeFull, Error), Error);
	}

	{
		// Project relative with Token
		FString Expected = TEXT("{project_dir}/Movies/ImgMediaTestSequence");
		AddErrorIfFalse(TestSanitizeTokenizedPath(Expected, Expected, Error), Error);
		AddErrorIfFalse(TestSanitizeTokenizedPath(TEXT("{project_dir}/Movies/ImgMediaTestSequence/Image0000.exr"), Expected, Error), Error);
	}

	{
		// Engine relative with Token
		FString Expected = TEXT("{engine_dir}/Movies/ImgMediaTestSequence");
		AddErrorIfFalse(TestSanitizeTokenizedPath(Expected, Expected, Error), Error);
		AddErrorIfFalse(TestSanitizeTokenizedPath(TEXT("{engine_dir}/Movies/ImgMediaTestSequence/Image0000.exr"), Expected, Error), Error);
	}
	
	return !HasAnyErrors();
}

#endif
