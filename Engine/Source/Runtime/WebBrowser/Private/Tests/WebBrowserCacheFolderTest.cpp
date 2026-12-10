// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_CEF3 && PLATFORM_WINDOWS

#include "Containers/UnrealString.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "WebBrowserSingleton.h"
#include "Windows/WindowsHWrapper.h"

namespace UE::WebBrowser::Private::CacheFolderTest
{
	/** Creates and removes an isolated cache directory for each test. */
	struct FCacheFolderFixture
	{
		/** Creates the first cache folder under a new root folder. */
		FCacheFolderFixture()
			: Root(FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("WebBrowserCacheFolderTest"), FGuid::NewGuid().ToString())))
			, CachePath(FPaths::Combine(Root, TEXT("webcache")))
			, FirstFolder(FWebBrowserSingleton::GenerateWebCacheFolderName(CachePath))
			, LockFile(FPaths::Combine(FirstFolder, TEXT("lockfile")))
		{
			IFileManager::Get().MakeDirectory(*FirstFolder, true);
		}

		/** Removes the root folder and everything under it. */
		~FCacheFolderFixture()
		{
			IFileManager::Get().DeleteDirectory(*Root, false, true);
		}

		const FString Root;
		const FString CachePath;
		const FString FirstFolder;
		const FString LockFile;
	};
}

/** A stale lockfile must not redirect a launch to a different cookie store. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWebBrowserCacheFolderReusesFolderWithStaleLockfileTest, "System.Engine.WebBrowser.CacheFolder.ReusesFolderWithStaleLockfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWebBrowserCacheFolderReusesFolderWithStaleLockfileTest::RunTest(const FString&)
{
	using namespace UE::WebBrowser::Private::CacheFolderTest;

	const FCacheFolderFixture Fixture;
	if (!TestTrue(TEXT("The test writes a lockfile that no process has open"), FFileHelper::SaveStringToFile(TEXT("stale"), *Fixture.LockFile)))
	{
		return false;
	}

	TestEqual(TEXT("GenerateWebCacheFolderName returns the folder with the stale lockfile"), FWebBrowserSingleton::GenerateWebCacheFolderName(Fixture.CachePath), Fixture.FirstFolder);

	return true;
}

/** A lockfile opened with CEF's sharing flags must keep its cache unavailable to another launch. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWebBrowserCacheFolderSkipsFolderWithOpenLockfileTest, "System.Engine.WebBrowser.CacheFolder.SkipsFolderWithOpenLockfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWebBrowserCacheFolderSkipsFolderWithOpenLockfileTest::RunTest(const FString&)
{
	using namespace UE::WebBrowser::Private::CacheFolderTest;

	const FCacheFolderFixture Fixture;
	// Match Chromium's process-singleton lock flags.
	const HANDLE LockFileHandle = ::CreateFileW(*Fixture.LockFile, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
	ON_SCOPE_EXIT
	{
		if (LockFileHandle != INVALID_HANDLE_VALUE)
		{
			::CloseHandle(LockFileHandle);
		}
	};
	if (!TestTrue(TEXT("The test opens a lockfile the way CEF does"), LockFileHandle != INVALID_HANDLE_VALUE))
	{
		return false;
	}

	TestEqual(TEXT("GenerateWebCacheFolderName returns the next numbered folder"), FWebBrowserSingleton::GenerateWebCacheFolderName(Fixture.CachePath), Fixture.FirstFolder + TEXT("_1"));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_CEF3 && PLATFORM_WINDOWS
