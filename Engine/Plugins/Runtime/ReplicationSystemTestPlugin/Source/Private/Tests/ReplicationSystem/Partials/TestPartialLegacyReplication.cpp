// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkAutomationTest.h"
#include "NetworkAutomationTestMacros.h"
#include "Tests/ReplicationSystem/Partials/PartialLegacyReplicationTestTypes.h"
#include "Tests/ReplicationSystem/Partials/PartialLegacyReplicationTestPartials.h"
#include "HAL/IConsoleManager.h"
#include "Net/RepLayout.h"
#include "UObject/CoreNet.h"
#include "UObject/Package.h"

// Tests for partial properties replicated through FRepLayout, which DemoNetDriver and the other non Iris net drivers use
namespace UE::Net::Private
{

namespace PartialLegacyReplicationTest
{

// Sets Net.UsePackedShadowBuffers for the lifetime of the scope, which FRepLayout reads when it's built
class FScopedUsePackedShadowBuffers
{
public:
	explicit FScopedUsePackedShadowBuffers(bool bUsePacked)
	: CVar(IConsoleManager::Get().FindConsoleVariable(TEXT("Net.UsePackedShadowBuffers")))
	{
		check(CVar != nullptr);
		PreviousValue = CVar->GetInt();
		CVar->Set(bUsePacked ? 1 : 0, ECVF_SetByCode);
	}

	~FScopedUsePackedShadowBuffers()
	{
		CVar->Set(PreviousValue, ECVF_SetByCode);
	}

private:
	IConsoleVariable* CVar;
	int32 PreviousValue = 0;
};

void SetTestValues(UTestPartialLegacyReplicationDerivedObject* Object)
{
	Object->OwnerIntA = 1;
	Object->OwnerIntB = 2;
	Object->DerivedInt = 3;

	FTestPartialLegacyReplicatedState& State = Object->GetPartial<FTestPartialLegacyReplicatedState>();
	State.PartialInt = 4;
	State.bPartialBoolA = false;
	State.bPartialBoolB = true;
	State.PartialStaticArray[0] = 5;
	State.PartialStaticArray[1] = 6;
	State.PartialStaticArray[2] = 7;
	State.PartialString = TEXT("Partial");

	Object->GetPartial<FTestPartialLegacyDerivedReplicatedState>().DerivedPartialInt = 8;
}

int32 CountPartialParents(const FRepLayout& RepLayout)
{
	int32 Count = 0;
	for (int32 ParentIndex = 0; ParentIndex < RepLayout.GetNumParents(); ++ParentIndex)
	{
		if (RepLayout.GetParentProperty(ParentIndex)->GetOffset_ForInternal() < 0)
		{
			++Count;
		}
	}
	return Count;
}

}

UE_NET_TEST(PartialLegacyReplication, RepLayoutIncludesPartialProperties)
{
	using namespace PartialLegacyReplicationTest;

	// Partial properties are linked after the class's own properties at negative offsets, which used to trip the ascending offset check
	TSharedPtr<FRepLayout> BaseLayout = FRepLayout::CreateFromClass(UTestPartialLegacyReplicationObject::StaticClass());
	UE_NET_ASSERT_TRUE(BaseLayout.IsValid());
	UE_NET_ASSERT_FALSE(BaseLayout->IsEmpty());

	// OwnerIntA, OwnerIntB, PartialInt, bPartialBoolA, bPartialBoolB, three PartialStaticArray elements and PartialString
	UE_NET_ASSERT_EQ(BaseLayout->GetNumParents(), 9);
	UE_NET_ASSERT_EQ(CountPartialParents(*BaseLayout), 7);

	// The base class's properties and partials, followed by DerivedInt and DerivedPartialInt
	TSharedPtr<FRepLayout> DerivedLayout = FRepLayout::CreateFromClass(UTestPartialLegacyReplicationDerivedObject::StaticClass());
	UE_NET_ASSERT_TRUE(DerivedLayout.IsValid());
	UE_NET_ASSERT_EQ(DerivedLayout->GetNumParents(), 11);
	UE_NET_ASSERT_EQ(CountPartialParents(*DerivedLayout), 8);
}

UE_NET_TEST(PartialLegacyReplication, SerializeObjectReplicatedPropertiesRoundTripsPartialProperties)
{
	using namespace PartialLegacyReplicationTest;

	TSharedPtr<FRepLayout> RepLayout = FRepLayout::CreateFromClass(UTestPartialLegacyReplicationDerivedObject::StaticClass());
	UE_NET_ASSERT_TRUE(RepLayout.IsValid());

	UTestPartialLegacyReplicationDerivedObject* ServerObject = NewObject<UTestPartialLegacyReplicationDerivedObject>(GetTransientPackage());
	UTestPartialLegacyReplicationDerivedObject* ClientObject = NewObject<UTestPartialLegacyReplicationDerivedObject>(GetTransientPackage());
	SetTestValues(ServerObject);
	// Make sure the bool that replicates as false isn't left at its default
	ClientObject->GetPartial<FTestPartialLegacyReplicatedState>().bPartialBoolA = true;

	FNetBitWriter Writer(4096);
	RepLayout->SerializeObjectReplicatedProperties(ServerObject, Writer);
	UE_NET_ASSERT_FALSE(Writer.IsError());

	FNetBitReader Reader(nullptr, Writer.GetData(), Writer.GetNumBits());
	RepLayout->SerializeObjectReplicatedProperties(ClientObject, Reader);
	UE_NET_ASSERT_FALSE(Reader.IsError());
	UE_NET_ASSERT_TRUE(Reader.AtEnd());

	UE_NET_ASSERT_EQ(ClientObject->OwnerIntA, 1);
	UE_NET_ASSERT_EQ(ClientObject->OwnerIntB, 2);
	UE_NET_ASSERT_EQ(ClientObject->DerivedInt, 3);

	const FTestPartialLegacyReplicatedState& State = ClientObject->GetPartial<FTestPartialLegacyReplicatedState>();
	UE_NET_ASSERT_EQ(State.PartialInt, 4);
	UE_NET_ASSERT_FALSE(State.bPartialBoolA);
	UE_NET_ASSERT_TRUE(State.bPartialBoolB);
	UE_NET_ASSERT_EQ(State.PartialStaticArray[0], 5);
	UE_NET_ASSERT_EQ(State.PartialStaticArray[1], 6);
	UE_NET_ASSERT_EQ(State.PartialStaticArray[2], 7);
	UE_NET_ASSERT_EQ(State.PartialString, FString(TEXT("Partial")));

	UE_NET_ASSERT_EQ(ClientObject->GetPartial<FTestPartialLegacyDerivedReplicatedState>().DerivedPartialInt, 8);
}

class FTestPartialLegacyShadowBufferFixture : public FNetworkAutomationTestSuiteFixture
{
protected:
	void TestShadowBufferContainsPartialProperties(bool bUsePackedShadowBuffers);
};

void FTestPartialLegacyShadowBufferFixture::TestShadowBufferContainsPartialProperties(bool bUsePackedShadowBuffers)
{
	using namespace PartialLegacyReplicationTest;

	// Shadow offsets are computed when the layout is built, so the cvar has to be set before that
	FScopedUsePackedShadowBuffers ScopedUsePacked(bUsePackedShadowBuffers);

	TSharedPtr<FRepLayout> RepLayout = FRepLayout::CreateFromClass(UTestPartialLegacyReplicationDerivedObject::StaticClass());
	UE_NET_ASSERT_TRUE(RepLayout.IsValid());

	UTestPartialLegacyReplicationDerivedObject* Object = NewObject<UTestPartialLegacyReplicationDerivedObject>(GetTransientPackage());
	SetTestValues(Object);

	FRepStateStaticBuffer ShadowBuffer = RepLayout->CreateShadowBuffer(FConstRepObjectDataBuffer(Object));
	UE_NET_ASSERT_GT(ShadowBuffer.Num(), 0);

	const FRepShadowDataBuffer ShadowData(ShadowBuffer.GetData());

	const int32* OwnerIntA = RepLayout->GetShadowStateValue<int32>(ShadowData, TEXT("OwnerIntA"));
	UE_NET_ASSERT_NE(OwnerIntA, nullptr);
	UE_NET_ASSERT_EQ(*OwnerIntA, 1);

	const int32* DerivedInt = RepLayout->GetShadowStateValue<int32>(ShadowData, TEXT("DerivedInt"));
	UE_NET_ASSERT_NE(DerivedInt, nullptr);
	UE_NET_ASSERT_EQ(*DerivedInt, 3);

	const int32* PartialInt = RepLayout->GetShadowStateValue<int32>(ShadowData, TEXT("PartialInt"));
	UE_NET_ASSERT_NE(PartialInt, nullptr);
	UE_NET_ASSERT_EQ(*PartialInt, 4);

	const FString* PartialString = RepLayout->GetShadowStateValue<FString>(ShadowData, TEXT("PartialString"));
	UE_NET_ASSERT_NE(PartialString, nullptr);
	UE_NET_ASSERT_EQ(*PartialString, FString(TEXT("Partial")));

	const int32* DerivedPartialInt = RepLayout->GetShadowStateValue<int32>(ShadowData, TEXT("DerivedPartialInt"));
	UE_NET_ASSERT_NE(DerivedPartialInt, nullptr);
	UE_NET_ASSERT_EQ(*DerivedPartialInt, 8);
}

UE_NET_TEST_FIXTURE(FTestPartialLegacyShadowBufferFixture, PackedShadowBufferContainsPartialProperties)
{
	TestShadowBufferContainsPartialProperties(true);
}

// Unpacked shadow buffers mirror the object's memory and can't hold partials, so classes with partials use a packed one regardless
UE_NET_TEST_FIXTURE(FTestPartialLegacyShadowBufferFixture, UnpackedShadowBufferSettingStillContainsPartialProperties)
{
	TestShadowBufferContainsPartialProperties(false);
}

}
