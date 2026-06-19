// Copyright Epic Games, Inc. All Rights Reserved.

// A connected client can crash a dedicated server with a single ServerMutePlayer RPC whose
// FUniqueNetIdRepl argument is V2 encoded. The wrapper ends up in a state where IsValid() is true
// (so the UFUNCTION(server, reliable, WithValidation) gate, which only checks PlayerId.IsValid(),
// passes) while GetUniqueNetId() returns a null FUniqueNetIdPtr (a V2 wrapper holds an FAccountId,
// not a V1 shared pointer). The mute sink then calls PlayerId.ToSharedRef() on that null pointer:
//   APlayerController::ServerMutePlayer_Implementation
//     -> FPlayerMuteList::ServerMutePlayer            (PlayerMuteList.cpp:82)
//     -> FPlayerMuteList::AddVoiceBlockReason         (PlayerMuteList.cpp:55)
//     -> VoicePacketFilterMap.FindOrAdd(PlayerId.ToSharedRef())   <- null TSharedRef dereference
//
// ServerUnmutePlayer, ServerBlockPlayer and ServerUnblockPlayer share the same sink via
// AddVoiceBlockReason / RemoveVoiceBlockReason

#include "Misc/AutomationTest.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Online/CoreOnline.h"
#include "GameFramework/OnlineReplStructs.h"
#include "GameFramework/PlayerMuteList.h"

#if WITH_DEV_AUTOMATION_TESTS

DEFINE_LOG_CATEGORY_STATIC(LogMuteListSecurityTest, Log, All);

namespace MuteListSecurityTest
{
	// Build the dangerous wrapper an attacker delivers: a V2 (FAccountId) FUniqueNetIdRepl whose
	// IsValid() is true but whose GetUniqueNetId() is null.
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

// Proves the gate-vs-sink contradiction without crashing, and proves it is reachable over the wire:
// a crafted V2 id survives a full NetSerialize save/load round trip (the path an RPC argument takes)
// and lands server-side as IsValid() == true while GetUniqueNetId() == null
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUniqueNetIdReplV2ValidateSinkMismatchTest, "System.Engine.Online.UniqueNetIdRepl.V2 Validate Sink Mismatch", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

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

	// This is the value APlayerController::ServerMutePlayer_Validate inspects, and it accepts the id
	TestTrue(TEXT("ServerMutePlayer_Validate gate (PlayerId.IsValid()) accepts the crafted V2 id"), ReceivedId.IsValid());
	TestTrue(TEXT("Received id is the V2 (FAccountId) variant"), ReceivedId.IsV2());

	// ...yet the value the mute sink dereferences with ToSharedRef() is null
	const FUniqueNetIdPtr SinkValue = ReceivedId.GetUniqueNetId();
	TestFalse(TEXT("GetUniqueNetId() is null for a V2 id (the null the mute sink will ToSharedRef)"), SinkValue.IsValid());

	return true;
}

// Reproduces the crash at the sink, and doubles as the regression test once the fix lands.
// Pre-fix: the AddVoiceBlockReason call below dereferences a null TSharedRef and crashes
// (check() assertion in Development, access violation in Test/Shipping).
// Post-fix: AddVoiceBlockReason / RemoveVoiceBlockReason reject the null V1 ptr and return false,
// so this test runs to completion and passes
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayerMuteListServerMuteV2NullDerefTest, "System.Engine.Online.PlayerMuteList.ServerMutePlayer V2 NullDeref", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FPlayerMuteListServerMuteV2NullDerefTest::RunTest(const FString& Parameters)
{
	FUniqueNetIdRepl CraftedId = MuteListSecurityTest::MakeCraftedV2UniqueNetId();

	// The dangerous state the WithValidation gate lets through
	TestTrue(TEXT("Crafted V2 id passes IsValid() (validation gate)"), CraftedId.IsValid());
	TestFalse(TEXT("Crafted V2 id has a null V1 ptr (sink input)"), CraftedId.GetUniqueNetId().IsValid());

	FPlayerMuteList MuteList;

	UE_LOG(LogMuteListSecurityTest, Warning, TEXT("Driving the ServerMutePlayer sink: FPlayerMuteList::AddVoiceBlockReason with a null V1 ptr from a valid V2 id. Pre-fix this dereferences a null TSharedRef."));

	// Exact line FPlayerMuteList::ServerMutePlayer runs (PlayerMuteList.cpp:82 -> :55):
	//   AddVoiceBlockReason(MuteId.GetUniqueNetId(), ...) -> VoicePacketFilterMap.FindOrAdd(PlayerId.ToSharedRef())
	const bool bFirstMuteReason = MuteList.AddVoiceBlockReason(CraftedId.GetUniqueNetId(), EVoiceBlockReasons::Muted);

	// Reaching here means the sink survived the null V1 ptr, i.e. the fix is in place
	AddInfo(TEXT("Survived AddVoiceBlockReason without crashing; the sink rejected the null V1 ptr"));
	TestFalse(TEXT("Muting a null V1 ptr must not register a block reason"), bFirstMuteReason);

	// Same sink reached by ServerUnmutePlayer / ServerUnblockPlayer (PlayerMuteList.cpp:67)
	const bool bLastMuteReason = MuteList.RemoveVoiceBlockReason(CraftedId.GetUniqueNetId(), EVoiceBlockReasons::Muted);
	TestFalse(TEXT("Unmuting a null V1 ptr must not report a removed block reason"), bLastMuteReason);

	return true;
}

#endif //WITH_DEV_AUTOMATION_TESTS
