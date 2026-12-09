// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "IEOSSDKManager.h"
#include "Online/OnlineAccountIdRegistryEOS.h"
#include <eos_base.h>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAccountIdReplicationTest, 
	"System.Engine.Online.EosAccountIdReplicationTest", 
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::SmokeFilter)
bool FAccountIdReplicationTest::RunTest(const FString& Parameters)
{
	IEOSSDKManager* SDKManager = IEOSSDKManager::Get();
	if(ensure(SDKManager) && ensure(SDKManager->IsInitialized()))
	{
		using namespace UE::Online;

		const EOS_EpicAccountId EasId = EOS_EpicAccountId_FromString("d03352b601a44af7b02ed1faab668e0f");
		check(EOS_EpicAccountId_IsValid(EasId));
		const EOS_ProductUserId EosId = EOS_ProductUserId_FromString("31a0b16a1f0743978458e3733bb3be14");
		check(EOS_ProductUserId_IsValid(EosId));

		{
			FOnlineAccountIdRegistryEOS Registry;
			const FAccountId AccountId = Registry.FindOrAddAccountId(EasId, EosId);
			TArray<uint8> RepData = Registry.ToReplicationData(AccountId);
			const FAccountId AccountId2 = Registry.FromReplicationData(RepData);
			UTEST_EQUAL(TEXT(""), AccountId, AccountId2);
		}

		{
			FOnlineAccountIdRegistryEOS Registry;
			const FAccountId AccountId = Registry.FindOrAddAccountId(EasId, nullptr);
			TArray<uint8> RepData = Registry.ToReplicationData(AccountId);
			const FAccountId AccountId2 = Registry.FromReplicationData(RepData);
			UTEST_EQUAL(TEXT(""), AccountId, AccountId2);
		}

		{
			FOnlineAccountIdRegistryEOS Registry;
			const FAccountId AccountId = Registry.FindOrAddAccountId(nullptr, EosId);
			TArray<uint8> RepData = Registry.ToReplicationData(AccountId);
			const FAccountId AccountId2 = Registry.FromReplicationData(RepData);
			UTEST_EQUAL(TEXT(""), AccountId, AccountId2);
		}

		// Malformed replication data must be rejected rather than read out of bounds.
		{
			FOnlineAccountIdRegistryEOS Registry;
			AddExpectedMessage(TEXT("Rejected malformed data"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);

			// EAS flag set, but none of its 16 bytes present. This is the HackerOne repro.
			UTEST_FALSE(TEXT("EAS flag without bytes"), Registry.FromReplicationData({ 0x01 }).IsValid());

			// No elements flagged.
			UTEST_FALSE(TEXT("No elements"), Registry.FromReplicationData({ 0x00 }).IsValid());

			// Unknown element flag.
			UTEST_FALSE(TEXT("Unknown element flag"), Registry.FromReplicationData({ 0x04 }).IsValid());

			// Both flags set, only enough bytes for one.
			TArray<uint8> OneOfTwo;
			OneOfTwo.Init(0, 1 + 16);
			OneOfTwo[0] = 0x03;
			UTEST_FALSE(TEXT("Both flags with bytes for one"), Registry.FromReplicationData(OneOfTwo).IsValid());

			// Well formed id with a trailing byte.
			TArray<uint8> Trailing = Registry.ToReplicationData(Registry.FindOrAddAccountId(EasId, EosId));
			Trailing.Add(0);
			UTEST_FALSE(TEXT("Trailing byte"), Registry.FromReplicationData(Trailing).IsValid());

			// Empty.
			UTEST_FALSE(TEXT("Empty"), Registry.FromReplicationData({}).IsValid());
		}
	}

	return true;
}
