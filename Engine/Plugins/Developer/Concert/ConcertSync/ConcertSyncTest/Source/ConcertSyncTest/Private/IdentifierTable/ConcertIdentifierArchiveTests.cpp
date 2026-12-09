// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConcertSyncArchives.h"
#include "GameFramework/Actor.h"
#include "IdentifierTable/ConcertIdentifierTable.h"
#include "IdentifierTable/ConcertTransportArchives.h"
#include "Misc/AutomationTest.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::ConcertSyncTests::IdentifierArchive
{
	// Mirrors the private EConcertIdentifierSource values in ConcertTransportArchives.cpp
	constexpr uint8 SourceLocalIdentifierTableIndexFixedSize = 3;
	constexpr uint8 SourceHardcodedIndexFixedSize = 5;
	constexpr uint8 SourceInvalid = 0xFF;

	TArray<uint8> WriteName(FConcertLocalIdentifierTable& Table, FName Name)
	{
		TArray<uint8> Bytes;
		FConcertIdentifierWriter Writer(&Table, Bytes);
		Writer << Name;
		return Bytes;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConcertIdentifierArchiveRewriteRoundTripTest, "VirtualProduction.Concert.IdentifierArchive.RewriteRoundTrip", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
	bool FConcertIdentifierArchiveRewriteRoundTripTest::RunTest(const FString& Parameters)
	{
		const FName SourceName("ConcertIdentifierArchiveTestName", 7);

		FConcertLocalIdentifierTable LocalTable;
		TArray<uint8> Bytes = WriteName(LocalTable, SourceName);

		// Shift the rewrite table's indices so the rewrite has to change the data
		FConcertLocalIdentifierTable RewriteTable;
		RewriteTable.MapName(FName("ConcertIdentifierArchiveTestOther"));

		FName RewrittenName;
		FConcertIdentifierRewriter Rewriter(&LocalTable, &RewriteTable, Bytes);
		Rewriter << RewrittenName;
		TestFalse(TEXT("Rewriter is not in error"), Rewriter.IsError());
		TestEqual(TEXT("Rewriter read the name"), RewrittenName, SourceName);

		FName ReadName;
		FConcertIdentifierReader Reader(&RewriteTable, Bytes);
		Reader << ReadName;
		TestFalse(TEXT("Reader is not in error"), Reader.IsError());
		TestEqual(TEXT("Rewritten data reads back against the rewrite table"), ReadName, SourceName);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConcertIdentifierArchiveMalformedNameTest, "VirtualProduction.Concert.IdentifierArchive.MalformedNameFailsArchive", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
	bool FConcertIdentifierArchiveMalformedNameTest::RunTest(const FString& Parameters)
	{
		FConcertLocalIdentifierTable LocalTable;
		const TArray<uint8> ValidBytes = WriteName(LocalTable, FName("ConcertIdentifierArchiveTestName"));
		FConcertLocalIdentifierTable RewriteTable;

		{
			TArray<uint8> Bytes = ValidBytes;
			Bytes[0] = SourceInvalid;
			FName Name;
			FConcertIdentifierReader Reader(&LocalTable, Bytes);
			Reader << Name;
			TestTrue(TEXT("Reader: unknown identifier source sets the error"), Reader.IsError());
		}

		{
			TArray<uint8> Bytes;
			FMemoryWriter Writer(Bytes);
			uint8 Source = SourceHardcodedIndexFixedSize;
			int32 HardcodedIndex = MAX_NETWORKED_HARDCODED_NAME + 1;
			int32 NameNumber = 0;
			Writer << Source << HardcodedIndex << NameNumber;

			FName Name;
			FConcertIdentifierReader Reader(&LocalTable, Bytes);
			Reader << Name;
			TestTrue(TEXT("Reader: out of range hardcoded name index sets the error"), Reader.IsError());
		}

		{
			TArray<uint8> Bytes = ValidBytes;
			Bytes[0] = SourceInvalid;
			FName Name;
			FConcertIdentifierRewriter Rewriter(&LocalTable, &RewriteTable, Bytes);
			Rewriter << Name;
			TestTrue(TEXT("Rewriter: unknown identifier source sets the error"), Rewriter.IsError());
		}

		{
			TArray<uint8> Bytes;
			FName Name;
			FConcertIdentifierRewriter Rewriter(&LocalTable, &RewriteTable, Bytes);
			Rewriter << Name;
			TestTrue(TEXT("Rewriter: empty buffer sets the error"), Rewriter.IsError());
		}

		{
			// Truncated after the source byte; the size-mismatched rewrite would raise an ensure if attempted
			TArray<uint8> Bytes = { SourceLocalIdentifierTableIndexFixedSize };
			FName Name;
			FConcertIdentifierRewriter Rewriter(&LocalTable, &RewriteTable, Bytes);
			Rewriter << Name;
			TestTrue(TEXT("Rewriter: truncated name sets the error"), Rewriter.IsError());
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConcertIdentifierArchiveMalformedObjectArrayTest, "VirtualProduction.Concert.IdentifierArchive.MalformedObjectArrayPropertyFailsArchive", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
	bool FConcertIdentifierArchiveMalformedObjectArrayTest::RunTest(const FString& Parameters)
	{
		// Same shape as live edit data for a TArray<TObjectPtr<>> property: element count, then each element's object path
		const FArrayProperty* ObjectArrayProperty = FindFProperty<FArrayProperty>(AActor::StaticClass(), TEXT("Children"));
		if (!TestNotNull(TEXT("AActor::Children property"), ObjectArrayProperty))
		{
			return false;
		}

		// A valid package name makes the path non-null, so only the error guard stops the size-mismatched rewrite (and its ensure)
		FConcertLocalIdentifierTable LocalTable;
		TArray<uint8> Bytes;
		{
			FConcertIdentifierWriter Writer(&LocalTable, Bytes);
			int32 ElementCount = 1;
			FName PackageName("/Game/ConcertIdentifierArchiveTest");
			uint8 AssetNameSource = SourceInvalid;
			Writer << ElementCount << PackageName << AssetNameSource;
		}

		FConcertLocalIdentifierTable RewriteTable;

		FConcertSyncObjectRewriter Rewriter(&LocalTable, &RewriteTable, nullptr, Bytes);
		Rewriter.RewriteProperty(ObjectArrayProperty);
		TestTrue(TEXT("Object array with a malformed element path sets the error"), Rewriter.IsError());

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
