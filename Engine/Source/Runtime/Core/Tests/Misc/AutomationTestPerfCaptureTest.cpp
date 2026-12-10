// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/AutomationTestPerfCapture.h"
#include "Misc/Paths.h"
#include "Tests/TestHarnessAdapter.h"

#if CSV_PROFILER

TEST_CASE_NAMED(FAutomationTestPerfCaptureFileNameTest, "System::Core::Misc::AutomationTestPerfCapture::MakeFileName", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::AutomationTest::PerfCapture;

	// The cap the implementation truncates to. Mirrored rather than exported, so that changing the
	// implementation's value without meaning to shows up here as a failure.
	constexpr int32 MaxFileNameLength = 100;

	SECTION("a short path is only separator-folded")
	{
		CHECK(MakeFileName(TEXT("Suite.Group.does a thing")) == TEXT("Suite_Group_does_a_thing"));
	}

	SECTION("characters no file system accepts are replaced")
	{
		// Colons come from beautified names like 'Driver.By::TextFilter' and are what NTFS reads as
		// an alternate data stream; quotes appear in tests that name a log string.
		const FString FileName = MakeFileName(TEXT("Suite.By::Path.message is \"all\"?"));

		const FString Invalid = FPaths::GetInvalidFileSystemChars();
		for (int32 Index = 0; Index < Invalid.Len(); ++Index)
		{
			CHECK_FALSE(FileName.Contains(Invalid.Mid(Index, 1)));
		}
	}

	SECTION("an over-long path is truncated to the cap")
	{
		const FString LongPath = TEXT("Suite.Group.") + FString::ChrN(400, TEXT('x'));

		CHECK(MakeFileName(LongPath).Len() == MaxFileNameLength);
	}

	SECTION("paths differing only past the cap still produce distinct names")
	{
		// FCsvProfiler opens the file it is given without uniquifying, so two names that collided
		// would leave the second capture silently overwriting the first.
		const FString Prefix = TEXT("Suite.Group.") + FString::ChrN(400, TEXT('x'));

		CHECK(MakeFileName(Prefix + TEXT("one")) != MakeFileName(Prefix + TEXT("two")));
	}

	SECTION("the same path always produces the same name")
	{
		const FString Path = TEXT("Suite.Group.") + FString::ChrN(400, TEXT('x'));

		CHECK(MakeFileName(Path) == MakeFileName(Path));
	}
}

#endif // CSV_PROFILER

#endif // WITH_TESTS
