// Copyright Epic Games, Inc. All Rights Reserved.

// Regression coverage for the ServerMutePlayer null TSharedRef dereference (VLN-10368 / HackerOne #3740574)
//
// A connected client can crash a dedicated server with a single ServerMutePlayer RPC whose
// FUniqueNetIdRepl argument is V2 encoded. The wrapper ends up IsValid() == true (so the
// UFUNCTION(server, reliable, WithValidation) gate, which only checks PlayerId.IsValid(), passes)
// while GetUniqueNetId() returns a null FUniqueNetIdPtr (a V2 wrapper holds an FAccountId, not a V1
// shared pointer). The mute sink then calls PlayerId.ToSharedRef() on that null pointer:
//   APlayerController::ServerMutePlayer_Implementation
//     -> FPlayerMuteList::ServerMutePlayer
//     -> FPlayerMuteList::AddVoiceBlockReason -> VoicePacketFilterMap.FindOrAdd(PlayerId.ToSharedRef())
//
// ServerUnmutePlayer, ServerBlockPlayer and ServerUnblockPlayer share the same sink.
//
// These tests use EngineFilter (run only on explicit request, never at engine/commandlet startup), and
// never call GetUniqueNetId() on a V2 wrapper, so the non-fatal ensure(IsV1()) inside GetV1() never fires.

#include "Misc/AutomationTest.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Online/CoreOnline.h"
#include "GameFramework/OnlineReplStructs.h"
#include "GameFramework/PlayerMuteList.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace MuteListSecurityTest
{
	// Build the dangerous wrapper an attacker delivers: a V2 (FAccountId) FUniqueNetIdRepl whose
	// IsValid() is true but which is not V1, so GetUniqueNetId() would return null.
	//
	// EOnlineServices::GameDefined_3 has no registered IOnlineAccountIdRegistry in a bare editor, so
	// FOnlineIdRegistryRegistry::ToAccountId falls through to FOnlineForeignAccountIdRegistry, which
	// mints a non-zero (therefore valid) FAccountId from any non-empty byte array. This is the same
	// resolution NetSerializeLoadV2 performs on the attacker-controlled OnlineServices value and
	// ReplicationData blob
	static FUniqueNetIdRepl MakeCraftedV2UniqueNetId()
	{
		const TArray<uint8> CraftedRepData = { 0xDE, 0xAD, 0xBE, 0xEF };
		const UE::Online::FAccountId ForeignAccountId =
			UE::Online::FOnlineIdRegistryRegistry::Get().ToAccountId(UE::Online::EOnlineServices::GameDefined_3, CraftedRepData);

		FUniqueNetIdRepl CraftedId;
		CraftedId.SetAccountId(ForeignAccountId);
		return CraftedId;
	}
}

// Proves the gate-vs-sink contradiction, and that it is reachable over the wire: a crafted V2 id
// survives a full NetSerialize save/load round trip (the path an RPC argument takes) and lands
// server-side as IsValid() == true (so Server*Player_Validate accepts it) while being a non-V1 id
// (so GetUniqueNetId() yields the null FUniqueNetIdPtr the mute sink would dereference)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUniqueNetIdReplV2ValidateSinkMismatchTest, "System.Engine.Online.UniqueNetIdRepl.V2 Validate Sink Mismatch", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FUniqueNetIdReplV2ValidateSinkMismatchTest::RunTest(const FString& Parameters)
{
	FUniqueNetIdRepl CraftedId = MuteListSecurityTest::MakeCraftedV2UniqueNetId();
	if (!TestTrue(TEXT("Foreign registry produced a valid V2 account id to craft the payload from"), CraftedId.IsValid() && CraftedId.IsV2()))
	{
		return false;
	}

	// Serialize out and back in exactly as FUniqueNetIdRepl RPC arguments are (legacy FArchive NetSerialize)
	bool bSaveSuccess = false;
	TArray<uint8> WireBytes;
	{
		FMemoryWriter Writer(WireBytes);
		CraftedId.NetSerialize(Writer, nullptr, bSaveSuccess);
	}

	FUniqueNetIdRepl ReceivedId;
	bool bLoadSuccess = false;
	{
		FMemoryReader Reader(WireBytes);
		ReceivedId.NetSerialize(Reader, nullptr, bLoadSuccess);
	}

	// This is the value Server*Player_Validate inspects, and it accepts the id
	TestTrue(TEXT("Validate gate (PlayerId.IsValid()) accepts the crafted V2 id"), ReceivedId.IsValid());

	// ...but the id is not V1, so GetUniqueNetId() returns null: the null the mute sink would ToSharedRef()
	TestFalse(TEXT("Received id is not V1, so GetUniqueNetId() would be null"), ReceivedId.IsV1());

	return true;
}

// Reproduces the crash at the sink, and doubles as the regression test for the fix.
// The mute sink is fed the null FUniqueNetIdPtr that GetUniqueNetId() returns for a V2 id (constructed
// directly here so the test does not trip the non-fatal ensure(IsV1())).
// Pre-fix: AddVoiceBlockReason dereferences the null TSharedRef and crashes
// (check() assertion in Development, access violation in Test/Shipping).
// Post-fix: AddVoiceBlockReason / RemoveVoiceBlockReason reject the null id and return false
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayerMuteListServerMuteV2NullDerefTest, "System.Engine.Online.PlayerMuteList.ServerMutePlayer V2 NullDeref", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FPlayerMuteListServerMuteV2NullDerefTest::RunTest(const FString& Parameters)
{
	FUniqueNetIdRepl CraftedId = MuteListSecurityTest::MakeCraftedV2UniqueNetId();

	// The dangerous state the WithValidation gate lets through: valid wrapper, but not a V1 id
	TestTrue(TEXT("Crafted V2 id passes IsValid() (validation gate)"), CraftedId.IsValid());
	TestFalse(TEXT("Crafted V2 id is not V1, so GetUniqueNetId() yields null (the sink input)"), CraftedId.IsV1());

	// The exact null FUniqueNetIdPtr that FPlayerMuteList::ServerMutePlayer feeds the sink for a V2 id
	const FUniqueNetIdPtr SinkInputForV2Id = nullptr;

	FPlayerMuteList MuteList;

	// Exact call FPlayerMuteList::ServerMutePlayer makes: AddVoiceBlockReason(MuteId.GetUniqueNetId(), ...)
	const bool bFirstMuteReason = MuteList.AddVoiceBlockReason(SinkInputForV2Id, EVoiceBlockReasons::Muted);

	// Reaching here means the sink survived the null id, i.e. the fix is in place
	AddInfo(TEXT("Survived AddVoiceBlockReason without crashing; the sink rejected the null id"));
	TestFalse(TEXT("Muting a null id must not register a block reason"), bFirstMuteReason);

	// Same sink reached by ServerUnmutePlayer / ServerUnblockPlayer
	const bool bLastMuteReason = MuteList.RemoveVoiceBlockReason(SinkInputForV2Id, EVoiceBlockReasons::Muted);
	TestFalse(TEXT("Unmuting a null id must not report a removed block reason"), bLastMuteReason);

	return true;
}

#endif //WITH_DEV_AUTOMATION_TESTS
