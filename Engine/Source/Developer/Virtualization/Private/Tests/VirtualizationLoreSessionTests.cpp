// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "VirtualizationLoreSession.h"

#include "Async/Async.h"
#include "HAL/PlatformProcess.h"
#include "LoreArgs.h"
#include "LoreCoreAPI.h"
#include "LoreResult.h"
#include "LoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"

namespace UE::Virtualization
{

namespace LoreSessionTestPrivate
{
bool BufferEquals(const FSharedBuffer& Buffer, TConstArrayView<uint8> Bytes)
{
	return Buffer.GetSize() == StaticCast<uint64>(Bytes.Num()) && FMemory::Memcmp(Buffer.GetData(), Bytes.GetData(), Bytes.Num()) == 0;
}

FString ToHex(const uint8* Data, int32 Num)
{
	FString Out;
	BytesToHexLower(Data, Num, Out);
	return Out;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreKeyMappingTest, "System.Virtualization.Lore.KeyMapping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreKeyMappingTest::RunTest(const FString& Parameters)
{
	using namespace LoreSessionTestPrivate;

	FIoHash Id;
	LexFromString(Id, TEXT("28d9f72215138b8f24586c62d422a372d99ffb63"));
	const Private::FLoreStorageKey Key = Private::MakeLoreStorageKey(Id);
	TestEqual(TEXT("Key bytes"), ToHex(Key.Key, 32), FString(TEXT("28d9f728d9f72215138b8f24586c62d422a372d99ffb63554556410100000000")));
	TestEqual(TEXT("Context bytes"), ToHex(Key.Context, 16), FString(TEXT("75652e7669728475a16c2e6173736574")));

	FIoHash Other;
	LexFromString(Other, TEXT("0102030405060708090a0b0c0d0e0f1011121314"));
	const Private::FLoreStorageKey OtherKey = Private::MakeLoreStorageKey(Other);
	TestNotEqual(TEXT("Two ids give two keys"), ToHex(Key.Key, 32), ToHex(OtherKey.Key, 32));
	TestEqual(TEXT("Same context"), ToHex(Key.Context, 16), ToHex(OtherKey.Context, 16));
	TestEqual(TEXT("Front copies id head"), ToHex(OtherKey.Key, 3), ToHex(OtherKey.Key + 3, 3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendLoginHostMatchingTest, "System.Virtualization.Lore.Login.HostMatching",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendLoginHostMatchingTest::RunTest(const FString& Parameters)
{
	const FString Host = TEXT("lore.example.test");
	TestEqual(TEXT("Scheme only"), Private::GetLoreHostOfRemoteUrl(TEXT("lores://lore.example.test")), Host);
	TestEqual(TEXT("Scheme and port"), Private::GetLoreHostOfRemoteUrl(TEXT("lores://lore.example.test:9")), Host);
	TestEqual(TEXT("Scheme and path"), Private::GetLoreHostOfRemoteUrl(TEXT("lores://lore.example.test/a/b")), Host);
	TestEqual(TEXT("Scheme, port and path"), Private::GetLoreHostOfRemoteUrl(TEXT("lores://lore.example.test:443/a")), Host);
	TestEqual(TEXT("No scheme"), Private::GetLoreHostOfRemoteUrl(TEXT("lore.example.test:443/a")), Host);
	TestEqual(TEXT("Bare host"), Private::GetLoreHostOfRemoteUrl(TEXT("lore.example.test")), Host);
	TestEqual(TEXT("Upper case is lowered"), Private::GetLoreHostOfRemoteUrl(TEXT("LORES://Lore.EXAMPLE.Test:9")), Host);
	TestEqual(TEXT("A trailing dot is dropped"), Private::GetLoreHostOfRemoteUrl(TEXT("lores://lore.example.test./a")), Host);
	TestEqual(TEXT("User info is dropped"), Private::GetLoreHostOfRemoteUrl(TEXT("lores://user:pw@lore.example.test:9/a")), Host);
	TestEqual(TEXT("User info that looks like a host is dropped"), Private::GetLoreHostOfRemoteUrl(TEXT("lores://example.test@evil.test/a")),
		FString(TEXT("evil.test")));
	TestEqual(TEXT("Query and fragment are dropped"), Private::GetLoreHostOfRemoteUrl(TEXT("lores://lore.example.test?x=1#y")), Host);
	TestEqual(TEXT("Bracketed IPv6 with a port"), Private::GetLoreHostOfRemoteUrl(TEXT("lores://[::1]:443/a")), FString(TEXT("::1")));
	TestEqual(TEXT("Bracketed IPv6 alone"), Private::GetLoreHostOfRemoteUrl(TEXT("lores://[2001:DB8::1]")), FString(TEXT("2001:db8::1")));
	TestTrue(TEXT("Empty input has no host"), Private::GetLoreHostOfRemoteUrl(TEXT("")).IsEmpty());
	TestTrue(TEXT("A scheme alone has no host"), Private::GetLoreHostOfRemoteUrl(TEXT("lores://")).IsEmpty());
	TestTrue(TEXT("A port alone has no host"), Private::GetLoreHostOfRemoteUrl(TEXT("lores://:443/a")).IsEmpty());
	TestTrue(TEXT("An unclosed bracket has no host"), Private::GetLoreHostOfRemoteUrl(TEXT("lores://[::1:443")).IsEmpty());
	TestTrue(TEXT("Text after a bracket that is not a port has no host"), Private::GetLoreHostOfRemoteUrl(TEXT("lores://[::1]x")).IsEmpty());

	TestTrue(TEXT("The domain itself covers"), Private::DoLoreDomainsCoverHost(TEXT("lore.example.test"), Host));
	TestTrue(TEXT("A parent domain covers a subdomain"), Private::DoLoreDomainsCoverHost(TEXT("example.test"), Host));
	TestTrue(TEXT("Any of several domains covers"), Private::DoLoreDomainsCoverHost(TEXT("other.test, example.test"), Host));
	TestTrue(TEXT("Case does not matter"), Private::DoLoreDomainsCoverHost(TEXT("EXAMPLE.Test"), TEXT("Lore.Example.TEST")));
	TestTrue(TEXT("A leading dot on the domain is how Lore stores a root domain"), Private::DoLoreDomainsCoverHost(TEXT(".example.test"), Host));
	TestTrue(TEXT("A leading dot covers the root domain itself too"), Private::DoLoreDomainsCoverHost(TEXT(".example.test"), TEXT("example.test")));
	TestTrue(TEXT("A wildcard prefix is tolerated"), Private::DoLoreDomainsCoverHost(TEXT("*.example.test"), Host));
	TestTrue(TEXT("Trailing dots are ignored"), Private::DoLoreDomainsCoverHost(TEXT("example.test."), TEXT("lore.example.test.")));
	TestFalse(TEXT("A host that merely ends with the domain's letters is not covered"),
		Private::DoLoreDomainsCoverHost(TEXT("example.test"), TEXT("evilexample.test")));
	TestFalse(TEXT("Nor with a leading dot on the domain"), Private::DoLoreDomainsCoverHost(TEXT(".example.test"), TEXT("evilexample.test")));
	TestFalse(TEXT("A domain in the middle of the host is not covered"),
		Private::DoLoreDomainsCoverHost(TEXT("example.test"), TEXT("example.test.evil")));
	TestFalse(TEXT("Another domain does not cover"), Private::DoLoreDomainsCoverHost(TEXT("other.test"), Host));
	TestFalse(TEXT("A subdomain does not cover its parent"), Private::DoLoreDomainsCoverHost(TEXT("lore.example.test"), TEXT("example.test")));
	TestFalse(TEXT("An empty list covers nothing"), Private::DoLoreDomainsCoverHost(TEXT(""), Host));
	TestFalse(TEXT("Empty entries cover nothing"), Private::DoLoreDomainsCoverHost(TEXT(" , ., *. ,"), Host));
	TestFalse(TEXT("An empty host is never covered"), Private::DoLoreDomainsCoverHost(TEXT("example.test, ."), TEXT("")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendLoginStateMappingTest, "System.Virtualization.Lore.Login.StateMapping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendLoginStateMappingTest::RunTest(const FString& Parameters)
{
	const FString Host = Private::GetLoreHostOfRemoteUrl(TEXT("lores://user@LORE.Example.Test:9"));
	TestTrue(TEXT("An identity of the auth service that covers the host decides"),
		Private::IsLoreLoginIdentityForHost(TEXT("https://auth.first"), TEXT(""), TEXT("other.test, example.test"), Host));
	TestFalse(TEXT("An identity of another host does not"),
		Private::IsLoreLoginIdentityForHost(TEXT("https://auth.other"), TEXT(""), TEXT("other.test"), Host));
	TestFalse(TEXT("An identity with a resource does not"),
		Private::IsLoreLoginIdentityForHost(TEXT("https://auth.resource"), TEXT("some-resource"), TEXT("example.test"), Host));
	// An identity that names no auth service cannot be asked about; the next one that fits decides.
	TestFalse(TEXT("An identity without an auth URL does not"), Private::IsLoreLoginIdentityForHost(TEXT(""), TEXT(""), TEXT("example.test"), Host));
	// An identity for a look-alike host says nothing about this one.
	TestFalse(TEXT("Not for a look-alike host"),
		Private::IsLoreLoginIdentityForHost(TEXT("https://auth.first"), TEXT(""), TEXT("example.test"), TEXT("evilexample.test")));
	TestFalse(TEXT("Not for a host with the domain in the middle"),
		Private::IsLoreLoginIdentityForHost(TEXT("https://auth.first"), TEXT(""), TEXT("example.test"), TEXT("example.test.evil")));
	TestFalse(TEXT("Not for a remote without a host"),
		Private::IsLoreLoginIdentityForHost(TEXT("https://auth.first"), TEXT(""), TEXT("example.test"),
			Private::GetLoreHostOfRemoteUrl(TEXT("lores://:443"))));

	TestEqual(TEXT("A valid session is LoggedIn"), Private::GetLoreLoginState(true, true), ELoreLoginState::LoggedIn);
	TestEqual(TEXT("A token whose session is no longer valid is Expired"), Private::GetLoreLoginState(true, false), ELoreLoginState::Expired);
	TestEqual(TEXT("An identity without a token is NotLoggedIn"), Private::GetLoreLoginState(false, false), ELoreLoginState::NotLoggedIn);
	TestEqual(TEXT("Without a token the session flag means nothing"), Private::GetLoreLoginState(false, true), ELoreLoginState::NotLoggedIn);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendSessionStatusMappingTest, "System.Virtualization.Lore.Session.StatusMapping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendSessionStatusMappingTest::RunTest(const FString& Parameters)
{
	using namespace LoreSessionTestPrivate;

	// What the Lore remote answers an unknown key with: 79 for a lookup, 80 for a read; a local store says 80 for both.
	const int32 MutableKeyNotFound = 79;
	const int32 AddressNotFound = 80;
	{
		Private::FLoreLookupAnswers Lookup(5);
		TestTrue(TEXT("Every status starts as Error"), Lookup.Status.Num() == 5
			&& !Lookup.Status.ContainsByPredicate([](ELoreItemStatus Item) { return Item != ELoreItemStatus::Error; }));
		TestTrue(TEXT("Without any answer the call failed"), Lookup.IsCallFailure(0));
		Lookup.OnItemComplete(4, 7, true);
		TestTrue(TEXT("While an item has no answer the call failed"), Lookup.IsCallFailure(7));
		Lookup.OnItemComplete(0, 0, false);
		Lookup.OnItemComplete(1, 0, true);
		Lookup.OnItemComplete(2, MutableKeyNotFound, true);
		Lookup.OnItemComplete(3, AddressNotFound, true);
		TestEqual(TEXT("A non-zero value is Found"), Lookup.Status[0], ELoreItemStatus::Found);
		TestEqual(TEXT("A zero value is NotFound"), Lookup.Status[1], ELoreItemStatus::NotFound);
		TestEqual(TEXT("Code 79 is NotFound"), Lookup.Status[2], ELoreItemStatus::NotFound);
		TestEqual(TEXT("Code 80 is NotFound"), Lookup.Status[3], ELoreItemStatus::NotFound);
		TestEqual(TEXT("Any other code is Error"), Lookup.Status[4], ELoreItemStatus::Error);
		// Lore ends a call with an error when one of its items has one; that is the failure of the item alone.
		TestFalse(TEXT("Every item answered: the call did not fail, whatever its status"), Lookup.IsCallFailure(7) || Lookup.IsCallFailure(0));
		Lookup.OnItemComplete(0, 7, true);
		TestEqual(TEXT("A second answer for an item is ignored"), Lookup.Status[0], ELoreItemStatus::Found);
	}
	{
		Private::FLoreLookupAnswers Lookup(1);
		Lookup.OnItemComplete(0, 7, true);
		TestFalse(TEXT("A lookup whose only item has an error did not fail as a call"), Lookup.IsCallFailure(7));
		TestEqual(TEXT("Its item is an Error"), Lookup.Status[0], ELoreItemStatus::Error);
	}
	{
		Private::FLoreLookupAnswers Lookup(2);
		Lookup.OnItemComplete(0, 0, false);
		Lookup.OnItemComplete(1, 0, true);
		TestFalse(TEXT("Answers without an error and a call without one: no failure"), Lookup.IsCallFailure(0));
		TestTrue(TEXT("A call error that no item reported is a failure of the call"), Lookup.IsCallFailure(7));
	}
	{
		const TArray<uint8> Bytes = {1, 2, 3};
		Private::FLoreReadAnswers Read(4);
		TestTrue(TEXT("Every read status starts as Error, without bytes"), Read.Status.Num() == 4 && Read.Data.Num() == 4
			&& Read.Status[0] == ELoreItemStatus::Error && Read.Data[0].IsNull());
		TestTrue(TEXT("Without any answer the read failed"), Read.IsCallFailure(0));
		Read.OnItemComplete(3, 7);
		TestTrue(TEXT("While an item has no answer the read failed"), Read.IsCallFailure(7));
		Read.OnHeader(0, 3);
		Read.OnData(0, 0, Bytes);
		Read.OnItemComplete(0, 0);
		Read.OnItemComplete(1, AddressNotFound);
		Read.OnItemComplete(2, MutableKeyNotFound);
		TestTrue(TEXT("A complete item is Found with its bytes"), Read.Status[0] == ELoreItemStatus::Found && BufferEquals(Read.Data[0], Bytes));
		TestTrue(TEXT("Code 80 is NotFound without bytes"), Read.Status[1] == ELoreItemStatus::NotFound && Read.Data[1].IsNull());
		TestEqual(TEXT("Code 79 is NotFound"), Read.Status[2], ELoreItemStatus::NotFound);
		TestEqual(TEXT("Any other code is Error"), Read.Status[3], ELoreItemStatus::Error);
		TestFalse(TEXT("Every item answered: the read did not fail, whatever its status"), Read.IsCallFailure(7) || Read.IsCallFailure(0));

		// The bytes were handed out with the first completion; a second one must not replace them.
		Read.OnItemComplete(0, 0);
		TestTrue(TEXT("A second completion keeps the bytes"), Read.Status[0] == ELoreItemStatus::Found && BufferEquals(Read.Data[0], Bytes));
		Read.OnHeader(0, 3);
		Read.OnItemComplete(0, 7);
		TestTrue(TEXT("So does a failed one after a new header"), Read.Status[0] == ELoreItemStatus::Found && BufferEquals(Read.Data[0], Bytes));
	}
	{
		Private::FLoreReadAnswers Read(1);
		Read.OnItemComplete(0, 7);
		TestFalse(TEXT("A read whose only item has an error did not fail as a call"), Read.IsCallFailure(7));
		TestTrue(TEXT("Its item is an Error without bytes"), Read.Status[0] == ELoreItemStatus::Error && Read.Data[0].IsNull());
	}
	{
		const TArray<uint8> Bytes = {1, 2, 3};
		Private::FLoreReadAnswers Read(1);
		Read.OnHeader(0, 3);
		Read.OnData(0, 0, Bytes);
		Read.OnItemComplete(0, 0);
		TestFalse(TEXT("A read without any error did not fail"), Read.IsCallFailure(0));
		TestTrue(TEXT("A call error that no item reported is a failure of the read"), Read.IsCallFailure(7));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendSessionBadStreamsTest, "System.Virtualization.Lore.Session.RejectsBadStreams",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendSessionBadStreamsTest::RunTest(const FString& Parameters)
{
	using namespace LoreSessionTestPrivate;

	const TArray<uint8> Ten = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
	const TConstArrayView<uint8> Head = TConstArrayView<uint8>(Ten).Left(5);
	const TConstArrayView<uint8> Tail = TConstArrayView<uint8>(Ten).Right(5);
	const TConstArrayView<uint8> Mid = TConstArrayView<uint8>(Ten).Mid(3, 4);

	{
		Private::FLoreItemAssembly Item;
		TestFalse(TEXT("Oversized announce refused"), Item.Begin(Private::FLoreItemAssembly::MaxItemSize + 1));
		TestFalse(TEXT("Oversized announce has a reason"), Item.Reason.IsEmpty());
		TestFalse(TEXT("Oversized item never completes"), Item.IsComplete());
	}
	{
		// An announced size alone, however large, allocates nothing, and a part that does not start where the bytes
		// so far end is refused: Lore delivers the parts of an item first to last.
		Private::FLoreItemAssembly Far;
		TestTrue(TEXT("Cap itself is allowed"), Far.Begin(Private::FLoreItemAssembly::MaxItemSize));
		TestFalse(TEXT("A part at the far end of a huge item is refused"), Far.AddPart(Private::FLoreItemAssembly::MaxItemSize - 5, Tail));
		TestFalse(TEXT("The refused item can no longer complete"), Far.IsComplete());
	}
	{
		Private::FLoreItemAssembly Item;
		TestTrue(TEXT("Begin"), Item.Begin(10));
		TestFalse(TEXT("The last part first is refused"), Item.AddPart(5, Tail));
		Item.AddPart(0, Head);
		TestFalse(TEXT("The item can no longer complete"), Item.IsComplete());
	}
	{
		Private::FLoreItemAssembly Item;
		Item.Begin(10);
		Item.AddPart(0, Ten);
		TestFalse(TEXT("More bytes than announced are refused"), Item.AddPart(10, Head));
		TestFalse(TEXT("The item can no longer complete"), Item.IsComplete());
	}
	{
		Private::FLoreItemAssembly Item;
		TestTrue(TEXT("Begin"), Item.Begin(10));
		Item.AddPart(0, Head);
		Item.AddPart(5, Tail);
		TestTrue(TEXT("Exact cover completes"), Item.IsComplete());
		TestTrue(TEXT("The assembled bytes are the parts in place"), BufferEquals(Item.MoveToShared(), Ten));
	}
	{
		Private::FLoreItemAssembly Item;
		Item.Begin(10);
		Item.AddPart(0, Head);
		Item.AddPart(0, Head);
		Item.AddPart(5, Tail);
		TestFalse(TEXT("Repeated chunk is not complete"), Item.IsComplete());
	}
	{
		Private::FLoreItemAssembly Item;
		Item.Begin(10);
		Item.AddPart(0, Head);
		Item.AddPart(3, Mid);
		Item.AddPart(5, Tail);
		TestFalse(TEXT("Overlapping chunk is not complete"), Item.IsComplete());
	}
	{
		Private::FLoreItemAssembly Item;
		Item.Begin(10);
		Item.AddPart(0, Head);
		Item.AddPart(6, Mid.Left(4));
		TestFalse(TEXT("Gap is not complete"), Item.IsComplete());
	}
	{
		Private::FLoreItemAssembly Item;
		Item.Begin(10);
		Item.AddPart(0, Head);
		Item.AddPart(5, Tail);
		Item.AddPart(8, Head);
		TestFalse(TEXT("Chunk outside the range is not complete"), Item.IsComplete());
	}
	{
		Private::FLoreItemAssembly Item;
		Item.Begin(10);
		Item.AddPart(0, Head);
		TestFalse(TEXT("Zero-length chunk refused"), Item.AddPart(5, TConstArrayView<uint8>()));
		Item.AddPart(5, Tail);
		TestFalse(TEXT("Item with a zero-length chunk is not complete"), Item.IsComplete());
	}
	{
		Private::FLoreItemAssembly Item;
		Item.Begin(10);
		Item.AddPart(0, Ten);
		Item.Begin(10);
		TestFalse(TEXT("Second header without new data is not complete"), Item.IsComplete());
		Item.AddPart(0, Ten);
		TestTrue(TEXT("Second header then full data completes"), Item.IsComplete());
	}

	{
		// Many parts, the last one shorter than the others.
		const uint64 Size = 16 * 1024 * 1024 + 3;
		TArray<uint8> Part;
		Part.Init(0x5A, 1024 * 1024);
		Private::FLoreItemAssembly Item;
		TestTrue(TEXT("Begin"), Item.Begin(Size));
		uint64 Offset = 0;
		for (; Offset + Part.Num() <= Size; Offset += Part.Num())
		{
			Item.AddPart(Offset, Part);
		}
		TestFalse(TEXT("Not complete before the last part"), Item.IsComplete());
		Item.AddPart(Offset, TConstArrayView<uint8>(Part).Left(IntCastChecked<int32>(Size - Offset)));
		TestTrue(TEXT("Complete with the last part"), Item.IsComplete());
		const FSharedBuffer Buffer = Item.MoveToShared();
		TestTrue(TEXT("The assembled buffer has the announced size and the bytes"), Buffer.GetSize() == Size
			&& static_cast<const uint8*>(Buffer.GetData())[0] == 0x5A && static_cast<const uint8*>(Buffer.GetData())[Size - 1] == 0x5A);
	}

	// The same rejections for the items of one read: a bad stream is an Error for that item, the others keep their answer.
	{
		AddExpectedError(TEXT("rejected: announced item size"), EAutomationExpectedErrorFlags::Contains, 1);
		Private::FLoreReadAnswers Read(6);
		// Several parts, as a real stream delivers them.
		Read.OnHeader(0, 10);
		Read.OnData(0, 0, Head);
		Read.OnData(0, 5, Tail);
		Read.OnItemComplete(0, 0);
		Read.OnHeader(1, Private::FLoreItemAssembly::MaxItemSize + 1);
		Read.OnItemComplete(1, 0);
		Read.OnHeader(2, 10);
		Read.OnData(2, 0, Head);
		Read.OnData(2, 6, Mid);
		Read.OnItemComplete(2, 0);
		Read.OnHeader(3, 10);
		Read.OnData(3, 0, Head);
		Read.OnData(3, 0, Head);
		Read.OnData(3, 5, Tail);
		Read.OnItemComplete(3, 0);
		Read.OnHeader(4, 10);
		Read.OnData(4, 5, Tail);
		Read.OnData(4, 0, Head);
		Read.OnItemComplete(4, 0);
		Read.OnHeader(5, 10);
		Read.OnData(5, 0, Ten);
		Read.OnItemComplete(5, 7);

		TestFalse(TEXT("The call did not fail"), Read.IsCallFailure(7));
		TestTrue(TEXT("Good item found"), Read.Status[0] == ELoreItemStatus::Found && BufferEquals(Read.Data[0], Ten));
		TestTrue(TEXT("Oversized announce is an Error without bytes"), Read.Status[1] == ELoreItemStatus::Error && Read.Data[1].IsNull());
		TestTrue(TEXT("Stream with a gap is an Error without bytes"), Read.Status[2] == ELoreItemStatus::Error && Read.Data[2].IsNull());
		TestTrue(TEXT("Stream with a repeated part is an Error without bytes"), Read.Status[3] == ELoreItemStatus::Error && Read.Data[3].IsNull());
		TestTrue(TEXT("Parts out of order are an Error without bytes"), Read.Status[4] == ELoreItemStatus::Error && Read.Data[4].IsNull());
		TestTrue(TEXT("An item that fails after its data is an Error without bytes"), Read.Status[5] == ELoreItemStatus::Error
			&& Read.Data[5].IsNull());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendSessionStrayItemIdsTest, "System.Virtualization.Lore.Session.IgnoresOutOfRangeItemIds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendSessionStrayItemIdsTest::RunTest(const FString& Parameters)
{
	using namespace LoreSessionTestPrivate;

	const TArray<uint8> Bytes = {1, 2, 3};
	const uint8 StrayBytes[] = {9, 9, 9, 9};
	// An answer for an item nobody asked about, one past the batch and far beyond it.
	for (const uint64 StrayId : { uint64(2), MAX_uint64 })
	{
		Private::FLoreLookupAnswers Lookup(2);
		Lookup.OnItemComplete(StrayId, 0, false);
		TestTrue(TEXT("Lookup: a stray answer does not count as an answer"), Lookup.IsCallFailure(0));
		Lookup.OnItemComplete(0, 0, false);
		Lookup.OnItemComplete(1, 79, true);
		TestTrue(TEXT("Lookup: the batch keeps its answers"), Lookup.Status.Num() == 2 && Lookup.Status[0] == ELoreItemStatus::Found
			&& Lookup.Status[1] == ELoreItemStatus::NotFound);

		Private::FLoreReadAnswers Read(2);
		Read.OnHeader(StrayId, sizeof(StrayBytes));
		Read.OnData(StrayId, 0, StrayBytes);
		Read.OnItemComplete(StrayId, 0);
		TestTrue(TEXT("Read: a stray answer does not count as an answer"), Read.IsCallFailure(0));
		Read.OnHeader(0, 3);
		Read.OnData(0, 0, Bytes);
		Read.OnItemComplete(0, 0);
		Read.OnItemComplete(1, 80);
		TestTrue(TEXT("Read: the known key has its bytes"), Read.Status.Num() == 2 && Read.Status[0] == ELoreItemStatus::Found
			&& BufferEquals(Read.Data[0], Bytes));
		TestTrue(TEXT("Read: the unknown key has none"), Read.Data.Num() == 2 && Read.Status[1] == ELoreItemStatus::NotFound
			&& Read.Data[1].IsNull());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendSessionBatchesTest, "System.Virtualization.Lore.Session.Batches",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendSessionBatchesTest::RunTest(const FString& Parameters)
{
	using namespace Private;

	// The ranges the batches of three were called with, as "start+count", and how the whole ended.
	auto Split = [](int32 Num, int32 FailingCall = INDEX_NONE)
	{
		FString Seen;
		int32 Calls = 0;
		const bool bAnswered = ForEachLoreBatch(Num, 3, [&](int32 Start, int32 Count)
		{
			Seen += FString::Printf(TEXT("%d+%d "), Start, Count);
			return Calls++ != FailingCall;
		});
		return Seen + (bAnswered ? TEXT("answered") : TEXT("failed"));
	};
	TestEqual(TEXT("No id makes one empty call"), Split(0), FString(TEXT("0+0 answered")));
	TestEqual(TEXT("One id"), Split(1), FString(TEXT("0+1 answered")));
	TestEqual(TEXT("A full batch is one call"), Split(3), FString(TEXT("0+3 answered")));
	TestEqual(TEXT("One id more makes a second call"), Split(4), FString(TEXT("0+3 3+1 answered")));
	TestEqual(TEXT("Two full batches and one id"), Split(7), FString(TEXT("0+3 3+3 6+1 answered")));
	TestEqual(TEXT("A failing batch ends the call; the ones after it are not asked"), Split(7, 1), FString(TEXT("0+3 3+3 failed")));

	// Lore's code 31 says the store is overloaded, for an item or for the call; a miss (80) does not.
	FLoreLookupAnswers Misses(2);
	Misses.OnItemComplete(0, 0, false);
	Misses.OnItemComplete(1, 80, false);
	TestFalse(TEXT("A lookup with a miss is not overloaded"), Misses.IsOverloaded(80));
	TestTrue(TEXT("A lookup call that ends with 31 is overloaded"), Misses.IsOverloaded(31));
	FLoreLookupAnswers Refused(2);
	Refused.OnItemComplete(0, 0, false);
	Refused.OnItemComplete(1, 31, false);
	TestTrue(TEXT("A lookup with an item answered 31 is overloaded"), Refused.IsOverloaded(-1));
	TestEqual(TEXT("The refused item has no answer"), Refused.Status[1], ELoreItemStatus::Error);
	FLoreReadAnswers Read(1);
	TestFalse(TEXT("A read is not overloaded before any answer"), Read.IsOverloaded(0));
	TestTrue(TEXT("A read call that ends with 31 is overloaded"), Read.IsOverloaded(31));
	Read.OnItemComplete(0, 31);
	TestTrue(TEXT("A read with an item answered 31 is overloaded"), Read.IsOverloaded(-1));
	return true;
}

namespace LoreServiceTestPrivate
{
const TCHAR* const ShuttingDown = TEXT("the Lore backend is shutting down");

FIoHash MakeId(uint8 Seed)
{
	return FIoHash::HashBuffer(&Seed, sizeof(Seed));
}

/** The production service on an in-memory Lore store that has no remote, with Lore told not to reach for one. */
struct FOfflineStore
{
	FLoreGlobalArgs Globals;
	FLoreStore Store;
	FLorePartition Partition{TEXT("01a1f4c98e3872b08af3df775c113d9c")};
	FLoreService Service;
	TSharedPtr<ILoreSession> Session;

	/** False, with an info line, in a build without the Lore library. */
	bool Open(FAutomationTestBase& Test)
	{
#if WITH_LORE
		FModuleManager::Get().LoadModule(TEXT("LoreCore"));
		Globals.SetOffline(true);
		FLoreStorageOpenArgs OpenArgs;
		OpenArgs.SetInMemory(true);
		LoreCore::LoreStorageOpen(Globals, OpenArgs, FLoreEventCallbackConfig([this](FLoreEventView Event, uint64)
		{
			if (Event.GetTag() == LORE_EVENT_STORAGE_OPENED)
			{
				Store = FLoreStore(Event.AsStorageOpened().GetHandleId());
			}
		}));
		if (Store.IsValid())
		{
			Session = Service.AdoptStoreForTesting(Store.GetHandleId(), Partition.GetBytes());
		}
		return Test.TestTrue(TEXT("Fixture store opened and adopted"), Session.IsValid());
#else
		Test.AddInfo(TEXT("Lore is not available in this build, skipping"));
		return false;
#endif
	}

	~FOfflineStore()
	{
		if (Session)
		{
			Session->Close();
		}
	}

	/** True when the store was still open; false once the session or the service closed it. */
	bool CloseStore()
	{
		FLoreStorageCloseArgs CloseArgs;
		CloseArgs.SetHandle(Store);
		return LoreCore::LoreStorageClose(Globals, CloseArgs, FLoreEventCallbackConfig([](FLoreEventView, uint64) {})).IsSuccess();
	}

	/** Stores Bytes the way the payload mirror publishes a payload: under the key and context of its id. */
	void Put(const FIoHash& Id, TConstArrayView<uint8> Bytes)
	{
		const Private::FLoreStorageKey Key = Private::MakeLoreStorageKey(Id);
		FLoreStoragePutResolvedItem Item;
		Item.SetId(0).SetPartition(Partition).SetKey(FLoreHash(MakeConstArrayView(Key.Key))).SetContext(FLoreContext(MakeConstArrayView(Key.Context)))
			.SetData(TArray<uint8>(Bytes));
		TArray<FLoreStoragePutResolvedItem> Items;
		Items.Add(MoveTemp(Item));
		FLoreStoragePutResolvedArgs Args;
		Args.SetHandle(Store).SetItems(MoveTemp(Items));
		LoreCore::LoreStoragePutResolved(Globals, Args, FLoreEventCallbackConfig([](FLoreEventView, uint64) {}));
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreServiceExistsTest, "System.Virtualization.Lore.Service.Exists",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreServiceExistsTest::RunTest(const FString& Parameters)
{
	using namespace LoreServiceTestPrivate;
	using namespace LoreSessionTestPrivate;

	FOfflineStore Fixture;
	if (!Fixture.Open(*this))
	{
		return true;
	}
	const TArray<uint8> Bytes = {1, 2, 3, 4, 5};
	const FIoHash A = MakeId(1);
	const FIoHash B = MakeId(2);
	const FIoHash C = MakeId(3);
	const FIoHash Unknown = MakeId(4);
	const FIoHash Late = MakeId(5);
	Fixture.Put(A, Bytes);
	Fixture.Put(B, Bytes);
	Fixture.Put(C, Bytes);

	TArray<ELoreItemStatus> Status;
	FString Error;
	TestTrue(TEXT("An empty list is answered"), Fixture.Session->DoPayloadsExist({}, Status, Error));
	TestEqual(TEXT("An empty list gives no status"), Status.Num(), 0);

	// A miss ends the Lore call with an error although every item got its answer.
	const FIoHash Ids[] = {A, Unknown, B, C};
	if (TestTrue(TEXT("Batch answered"), Fixture.Session->DoPayloadsExist(Ids, Status, Error))
		&& TestEqual(TEXT("One status per id"), Status.Num(), 4))
	{
		TestEqual(TEXT("A found"), Status[0], ELoreItemStatus::Found);
		TestEqual(TEXT("Unknown not found"), Status[1], ELoreItemStatus::NotFound);
		TestEqual(TEXT("B found"), Status[2], ELoreItemStatus::Found);
		TestEqual(TEXT("C found"), Status[3], ELoreItemStatus::Found);
	}

	const FIoHash LateId[] = {Late};
	TestTrue(TEXT("A batch of misses is answered"), Fixture.Session->DoPayloadsExist(LateId, Status, Error));
	TestTrue(TEXT("Late id missing before it is written"), Status.Num() == 1 && Status[0] == ELoreItemStatus::NotFound);
	Fixture.Put(Late, Bytes);
	TestTrue(TEXT("Second call answered"), Fixture.Session->DoPayloadsExist(LateId, Status, Error));
	TestTrue(TEXT("Late id found on the next call"), Status.Num() == 1 && Status[0] == ELoreItemStatus::Found);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreServicePullTest, "System.Virtualization.Lore.Service.Pull",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreServicePullTest::RunTest(const FString& Parameters)
{
	using namespace LoreServiceTestPrivate;
	using namespace LoreSessionTestPrivate;

	FOfflineStore Fixture;
	if (!Fixture.Open(*this))
	{
		return true;
	}
	TArray<uint8> BytesA;
	for (int32 Index = 0; Index < 5000; ++Index)
	{
		BytesA.Add(StaticCast<uint8>(Index * 13 + 5));
	}
	const TArray<uint8> BytesB = {9, 8, 7};
	const FIoHash A = MakeId(1);
	const FIoHash B = MakeId(2);
	const FIoHash Unknown = MakeId(3);
	Fixture.Put(A, BytesA);
	Fixture.Put(B, BytesB);

	TArray<ELoreItemStatus> Status;
	TArray<FSharedBuffer> Data;
	FString Error;
	TestTrue(TEXT("An empty list is answered"), Fixture.Session->PullPayloads({}, Status, Data, Error));
	TestTrue(TEXT("An empty list gives nothing"), Status.IsEmpty() && Data.IsEmpty());

	const FIoHash Ids[] = {B, Unknown, A};
	if (TestTrue(TEXT("Batch answered"), Fixture.Session->PullPayloads(Ids, Status, Data, Error))
		&& TestEqual(TEXT("One status per id"), Status.Num(), 3) && TestEqual(TEXT("One buffer per id"), Data.Num(), 3))
	{
		TestTrue(TEXT("B found with its bytes, request order kept"), Status[0] == ELoreItemStatus::Found && BufferEquals(Data[0], BytesB));
		TestTrue(TEXT("Unknown not found, without bytes"), Status[1] == ELoreItemStatus::NotFound && Data[1].IsNull());
		TestTrue(TEXT("A found with its bytes"), Status[2] == ELoreItemStatus::Found && BufferEquals(Data[2], BytesA));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreServiceBatchesTest, "System.Virtualization.Lore.Service.Batches",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreServiceBatchesTest::RunTest(const FString& Parameters)
{
	using namespace LoreServiceTestPrivate;

	FOfflineStore Fixture;
	if (!Fixture.Open(*this))
	{
		return true;
	}
	const int32 BatchSize = Private::LoreMaxIdsPerCall;
	TArray<FIoHash> Ids;
	for (int32 Index = 0; Index < 2 * BatchSize + 1; ++Index)
	{
		Ids.Add(FIoHash::HashBuffer(&Index, sizeof(Index)));
	}
	// One stored id at each end of each batch; its one byte is its place in this list.
	const int32 Stored[] = {0, BatchSize - 1, BatchSize, 2 * BatchSize - 1, 2 * BatchSize};
	for (uint8 Place = 0; Place < UE_ARRAY_COUNT(Stored); ++Place)
	{
		Fixture.Put(Ids[Stored[Place]], MakeArrayView(&Place, 1));
	}

	for (const int32 Num : {BatchSize, BatchSize + 1, 2 * BatchSize + 1})
	{
		const TConstArrayView<FIoHash> Asked = MakeArrayView(Ids).Left(Num);
		TArray<ELoreItemStatus> Exists;
		TArray<ELoreItemStatus> Pulled;
		TArray<FSharedBuffer> Data;
		FString Error;
		if (!TestTrue(TEXT("The lookup is answered"), Fixture.Session->DoPayloadsExist(Asked, Exists, Error) && Exists.Num() == Num)
			|| !TestTrue(TEXT("The read is answered"), Fixture.Session->PullPayloads(Asked, Pulled, Data, Error) && Pulled.Num() == Num
				&& Data.Num() == Num))
		{
			continue;
		}
		int32 NumStored = 0;
		int32 NumInPlace = 0;
		for (uint8 Place = 0; Place < UE_ARRAY_COUNT(Stored) && Stored[Place] < Num; ++Place)
		{
			const int32 Index = Stored[Place];
			++NumStored;
			NumInPlace += Exists[Index] == ELoreItemStatus::Found && Pulled[Index] == ELoreItemStatus::Found && Data[Index].GetSize() == 1
				&& *StaticCast<const uint8*>(Data[Index].GetData()) == Place;
		}
		TestEqual(*FString::Printf(TEXT("%d ids: every stored id is found at its index, with its byte"), Num), NumInPlace, NumStored);
		int32 NumFound = 0;
		int32 NumMissing = 0;
		for (int32 Index = 0; Index < Num; ++Index)
		{
			NumFound += Exists[Index] == ELoreItemStatus::Found && Pulled[Index] == ELoreItemStatus::Found;
			NumMissing += Exists[Index] == ELoreItemStatus::NotFound && Pulled[Index] == ELoreItemStatus::NotFound && Data[Index].IsNull();
		}
		TestEqual(*FString::Printf(TEXT("%d ids: no other id is found"), Num), NumFound, NumStored);
		TestEqual(*FString::Printf(TEXT("%d ids: every other id is missing"), Num), NumMissing, Num - NumStored);
	}

	// A shutdown between two calls is not held up by the list, and the call after it fails and ends the list.
	int32 Calls = 0;
	TArray<ELoreItemStatus> Status;
	FString Error;
	const bool bAnswered = Private::ForEachLoreBatch(3, 1, [&](int32 Start, int32 Count)
	{
		++Calls;
		const bool bBatchAnswered = Fixture.Session->DoPayloadsExist(MakeArrayView(Ids).Mid(Start, Count), Status, Error);
		if (Start == 0)
		{
			Fixture.Service.Shutdown();
		}
		return bBatchAnswered;
	});
	TestFalse(TEXT("The list fails after a shutdown between two batches"), bAnswered);
	TestEqual(TEXT("The batch after the shutdown is the last one asked"), Calls, 2);
	TestEqual(TEXT("The failure says why"), Error, FString(ShuttingDown));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreServiceCloseTest, "System.Virtualization.Lore.Service.Close",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreServiceCloseTest::RunTest(const FString& Parameters)
{
	using namespace LoreServiceTestPrivate;

	FOfflineStore Fixture;
	if (!Fixture.Open(*this))
	{
		return true;
	}
	const TArray<uint8> Bytes = {1, 2, 3};
	const FIoHash Ids[] = {MakeId(1)};
	Fixture.Put(Ids[0], Bytes);

	TArray<ELoreItemStatus> Status;
	TArray<FSharedBuffer> Data;
	FString Error;
	TestTrue(TEXT("Answers before Close"), Fixture.Session->DoPayloadsExist(Ids, Status, Error) && Status[0] == ELoreItemStatus::Found);

	Fixture.Session->Close();
	Fixture.Session->Close();
	TestFalse(TEXT("Close closed the store"), Fixture.CloseStore());

	TestFalse(TEXT("The lookup fails after Close"), Fixture.Session->DoPayloadsExist(Ids, Status, Error));
	TestEqual(TEXT("The lookup says why"), Error, FString(TEXT("session closed")));
	TestTrue(TEXT("The lookup status is Error"), Status.Num() == 1 && Status[0] == ELoreItemStatus::Error);
	Error.Empty();
	TestFalse(TEXT("The read fails after Close"), Fixture.Session->PullPayloads(Ids, Status, Data, Error));
	TestEqual(TEXT("The read says why"), Error, FString(TEXT("session closed")));
	TestTrue(TEXT("The read has no bytes"), Data.Num() == 1 && Data[0].IsNull());

	// A second session of the same service is not affected.
	FOfflineStore Other;
	if (Other.Open(*this))
	{
		Other.Put(Ids[0], Bytes);
		TestTrue(TEXT("Another session still answers"), Other.Session->DoPayloadsExist(Ids, Status, Error) && Status[0] == ELoreItemStatus::Found);

		// A session that is dropped without Close closes its store all the same.
		Other.Session.Reset();
		TestFalse(TEXT("Dropping the session closed the store"), Other.CloseStore());
	}

	// Dropped after Shutdown, a session makes no Lore call: Shutdown closed its store.
	FOfflineStore Late;
	if (Late.Open(*this))
	{
		Late.Service.Shutdown();
		Late.Session.Reset();
		TestFalse(TEXT("Shutdown had closed the store"), Late.CloseStore());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreServiceShutdownTest, "System.Virtualization.Lore.Service.Shutdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreServiceShutdownTest::RunTest(const FString& Parameters)
{
	using namespace LoreServiceTestPrivate;

	FOfflineStore Fixture;
	if (!Fixture.Open(*this))
	{
		return true;
	}
	const TArray<uint8> Bytes = {1, 2, 3};
	const FIoHash Ids[] = {MakeId(1)};
	Fixture.Put(Ids[0], Bytes);

	TArray<ELoreItemStatus> Status;
	TArray<FSharedBuffer> Data;
	FString Error;
	TestTrue(TEXT("The session answers before Shutdown"), Fixture.Session->DoPayloadsExist(Ids, Status, Error)
		&& Status[0] == ELoreItemStatus::Found);

	TestFalse(TEXT("No session without a remote"), Fixture.Service.OpenSession(FString(), TEXT("x/y"), Error).IsValid());
	TestTrue(TEXT("The reason names the remote"), Error.Contains(TEXT("RemoteUrl")));
	TestFalse(TEXT("No session without a repository"), Fixture.Service.OpenSession(TEXT("lores://example.invalid"), FString(), Error).IsValid());
	TestTrue(TEXT("The reason names the repository"), Error.Contains(TEXT("RepositoryName")));

	Fixture.Service.Shutdown();
	Fixture.Service.Shutdown();
	TestFalse(TEXT("Shutdown closed the store of the open session"), Fixture.CloseStore());

	Error.Empty();
	TestFalse(TEXT("The lookup fails after Shutdown"), Fixture.Session->DoPayloadsExist(Ids, Status, Error));
	TestEqual(TEXT("The lookup says why"), Error, FString(ShuttingDown));
	TestTrue(TEXT("The lookup status is Error"), Status.Num() == 1 && Status[0] == ELoreItemStatus::Error);
	Error.Empty();
	TestFalse(TEXT("The read fails after Shutdown"), Fixture.Session->PullPayloads(Ids, Status, Data, Error));
	TestEqual(TEXT("The read says why"), Error, FString(ShuttingDown));
	TestTrue(TEXT("The read has no bytes"), Data.Num() == 1 && Data[0].IsNull());
	// Makes no Lore call: the store is closed, and in a real shutdown Lore may be gone.
	Fixture.Session->Close();

	Error.Empty();
	TestFalse(TEXT("Lore is unavailable after Shutdown"), Fixture.Service.IsAvailable(Error));
	TestEqual(TEXT("IsAvailable says why"), Error, FString(ShuttingDown));
	TestEqual(TEXT("The login state is Unknown after Shutdown"), Fixture.Service.GetLoginState(TEXT("lores://example.invalid")),
		ELoreLoginState::Unknown);
	Error.Empty();
	TestFalse(TEXT("No session opens after Shutdown"), Fixture.Service.OpenSession(TEXT("lores://example.invalid"), TEXT("x/y"), Error).IsValid());
	TestEqual(TEXT("OpenSession says why"), Error, FString(ShuttingDown));
	Error.Empty();
	TestFalse(TEXT("No login after Shutdown"), Fixture.Service.LoginInteractive(TEXT("lores://example.invalid"), Error));
	TestEqual(TEXT("LoginInteractive says why"), Error, FString(ShuttingDown));
	TestFalse(TEXT("No store is adopted after Shutdown"), Fixture.Service.AdoptStoreForTesting(1, Fixture.Partition.GetBytes()).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreServiceLoginTest, "System.Virtualization.Lore.Service.Login",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreServiceLoginTest::RunTest(const FString& Parameters)
{
	using namespace LoreServiceTestPrivate;

	const FLoreAuthListArgs ListArgs = Private::MakeLoreAuthListArgs();
	const lore_auth_list_args_t NativeListArgs = ListArgs;
	TestTrue(TEXT("The stored identities are listed without their tokens"), NativeListArgs.with_token == 0);

	FLoreService Service;
	FLoreResult Answer;
	FString SeenRemoteUrl;
	std::atomic<int32> Calls{0};
	Service.SetLoginCallForTesting([&](const FString& RemoteUrl)
	{
		++Calls;
		SeenRemoteUrl = RemoteUrl;
		return MakeFulfilledPromise<FLoreResult>(Answer).GetFuture();
	});

	Answer.StatusCode = 0;
	Answer.bEndEventDelivered = true;
	FString Error;
	TestTrue(TEXT("A finished login succeeds"), Service.LoginInteractive(TEXT("lores://example.invalid"), Error));
	TestEqual(TEXT("The login is for the remote"), SeenRemoteUrl, FString(TEXT("lores://example.invalid")));
	TestTrue(TEXT("A finished login carries no error"), Error.IsEmpty());

	Answer = FLoreResult();
	Answer.StatusCode = 9;
	Answer.Errors.Add(TEXT("browser closed"));
	TestFalse(TEXT("A login Lore reports as failed fails"), Service.LoginInteractive(TEXT("lores://example.invalid"), Error));
	TestEqual(TEXT("Lore's reason is reported as a failed login"), Error, FString(TEXT("login failed: browser closed")));

	// A login that never finishes: Shutdown must not wait for it, but it must not return while the caller is still
	// inside the call either, because the module may unload right after.
	FEvent* Entered = FPlatformProcess::GetSynchEventFromPool(true);
	TPromise<FLoreResult> Pending;
	Calls = 0;
	Service.SetLoginCallForTesting([&](const FString&)
	{
		++Calls;
		Entered->Trigger();
		return Pending.GetFuture();
	});
	TFuture<FString> Login = Async(EAsyncExecution::Thread, [&Service]()
	{
		FString LoginError;
		Service.LoginInteractive(TEXT("lores://example.invalid"), LoginError);
		return LoginError;
	});

	const bool bEntered = Entered->Wait(FTimespan::FromSeconds(10));
	TestTrue(TEXT("Login started"), bEntered);
	if (bEntered)
	{
		const double Start = FPlatformTime::Seconds();
		Service.Shutdown();
		const double ShutdownSeconds = FPlatformTime::Seconds() - Start;
		TestTrue(*FString::Printf(TEXT("Shutdown returns quickly (%.3f s)"), ShutdownSeconds), ShutdownSeconds < 2.0);
		const bool bReturned = Login.WaitFor(FTimespan::FromSeconds(2));
		TestTrue(TEXT("The pending caller returned"), bReturned);
		if (bReturned)
		{
			TestEqual(TEXT("The pending caller was told why"), Login.Get(), FString(ShuttingDown));
		}

		TestFalse(TEXT("A login after Shutdown fails"), Service.LoginInteractive(TEXT("lores://example.invalid"), Error));
		TestEqual(TEXT("A login after Shutdown says why"), Error, FString(ShuttingDown));
		TestEqual(TEXT("A login after Shutdown starts no login"), Calls.load(), 1);
	}

	Pending.EmplaceValue(FLoreResult());
	Login.Wait();
	FPlatformProcess::ReturnSynchEventToPool(Entered);
	return true;
}

} // namespace UE::Virtualization

#endif // WITH_DEV_AUTOMATION_TESTS
