// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnalysisCache.h"
#include "CoreTypes.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Memory/SharedBuffer.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Templates/UniquePtr.h"

namespace UE::Insights::Automation
{

FString GetTraceServicesUnitTestBaseName();

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnalysisCacheConcurrentSessionsTest, GetTraceServicesUnitTestBaseName() + TEXT("AnalysisCache.ConcurrentSessions"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FAnalysisCacheConcurrentSessionsTest::RunTest(const FString& Parameters)
{
	using namespace TraceServices;

	constexpr uint32 BlockCount = 16;
	const TCHAR* CacheName = TEXT("AnalysisCacheTest");

	auto WriteBlocks = [BlockCount, CacheName](IAnalysisCache& Cache)
	{
		const FCacheId CacheId = Cache.GetCacheId(CacheName);
		FSharedBuffer Blocks = Cache.CreateBlocks(CacheId, BlockCount);
		uint8* Data = (uint8*)Blocks.GetData();
		for (uint64 Index = 0; Index < Blocks.GetSize(); ++Index)
		{
			Data[Index] = uint8(Index % 251);
		}
	};

	auto HasWrittenBlocks = [BlockCount, CacheName](IAnalysisCache& Cache)
	{
		const FCacheId CacheId = Cache.GetCacheId(CacheName);
		const FSharedBuffer Blocks = Cache.GetBlocks(CacheId, 0, BlockCount);
		if (Blocks.IsNull())
		{
			return false;
		}
		const uint8* Data = (const uint8*)Blocks.GetData();
		for (uint64 Index = 0; Index < Blocks.GetSize(); ++Index)
		{
			if (Data[Index] != uint8(Index % 251))
			{
				return false;
			}
		}
		return true;
	};

	auto MakeSessionPath = []()
	{
		return FPaths::Combine(FPaths::AutomationTransientDir(), FString::Printf(TEXT("AnalysisCacheTest_%s.utrace"), *FGuid::NewGuid().ToString()));
	};

	const FString ReferenceSessionPath = MakeSessionPath();
	const FString ConcurrentSessionPath = MakeSessionPath();
	const FString ReferenceCachePath = FPaths::SetExtension(ReferenceSessionPath, TEXT(".ucache"));
	const FString ConcurrentCachePath = FPaths::SetExtension(ConcurrentSessionPath, TEXT(".ucache"));
	IFileManager::Get().MakeDirectory(*FPaths::AutomationTransientDir(), true);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*ReferenceCachePath);
		IFileManager::Get().Delete(*ConcurrentCachePath);
	};

	// The cache relies on the platform refusing a second write handle to a file that is already open for write.
	bool bHasExclusiveWrite = false;
	{
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		const TUniquePtr<IFileHandle> FirstWriter(PlatformFile.OpenWrite(*ReferenceCachePath, true, true));
		const TUniquePtr<IFileHandle> SecondWriter(PlatformFile.OpenWrite(*ReferenceCachePath, true, true));
		bHasExclusiveWrite = FirstWriter.IsValid() && !SecondWriter.IsValid();
	}
	IFileManager::Get().Delete(*ReferenceCachePath);
	if (!bHasExclusiveWrite)
	{
		AddInfo(TEXT("Skipping: this platform does not open files for exclusive write."));
		return true;
	}

	{
		FAnalysisCache Cache(*ReferenceSessionPath);
	}
	TestFalse(TEXT("A session that never uses the cache leaves no cache file"), IFileManager::Get().FileExists(*ReferenceCachePath));

	{
		FAnalysisCache Cache(*ReferenceSessionPath);
		WriteBlocks(Cache);
	}
	const int64 ReferenceSize = IFileManager::Get().FileSize(*ReferenceCachePath);
	TestTrue(TEXT("A single session writes a cache file"), ReferenceSize > 0);

	// Blocks are committed when a session closes, so two sessions opened on the same trace before either has
	// written anything must not both end up appending their blocks to the file.
	AddExpectedMessagePlain(TEXT("possibly already open in another session. Putting cache in transient mode."), ELogVerbosity::Warning);
	{
		TUniquePtr<FAnalysisCache> FirstSession = MakeUnique<FAnalysisCache>(*ConcurrentSessionPath);
		TUniquePtr<FAnalysisCache> SecondSession = MakeUnique<FAnalysisCache>(*ConcurrentSessionPath);
		WriteBlocks(*FirstSession);
		WriteBlocks(*SecondSession);
		FirstSession.Reset();
		SecondSession.Reset();
	}
	TestEqual(TEXT("Concurrent sessions produce a cache file the same size as a single session"), IFileManager::Get().FileSize(*ConcurrentCachePath), ReferenceSize);

	// A session that cannot claim an existing cache still reads it.
	AddExpectedMessagePlain(TEXT("possibly already open in another session. Opening it read-only."), ELogVerbosity::Warning);
	{
		FAnalysisCache FirstSession(*ConcurrentSessionPath);
		FAnalysisCache SecondSession(*ConcurrentSessionPath);
		TestTrue(TEXT("The session owning the cache loads the written blocks"), HasWrittenBlocks(FirstSession));
		TestTrue(TEXT("A concurrent session on a complete cache loads the written blocks"), HasWrittenBlocks(SecondSession));
	}
	TestEqual(TEXT("Reading a complete cache from concurrent sessions does not grow it"), IFileManager::Get().FileSize(*ConcurrentCachePath), ReferenceSize);

	return true;
}

} // namespace UE::Insights::Automation
