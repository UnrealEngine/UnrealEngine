// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestSoftPathNetSerializerFixture.h"
#include "Iris/Serialization/SoftObjectNetSerializers.h"
#include "Misc/ScopeExit.h"
#include "Tests/ReplicationSystem/ReplicatedTestObject.h"
#include "UObject/SoftObjectPtr.h"

namespace UE::Net::Private
{

class FTestSoftObjectNetSerializer : public TTestSoftPathNetSerializerFixture<FSoftObjectPtr>
{
public:
	FTestSoftObjectNetSerializer() : Super(UE_NET_GET_SERIALIZER(FSoftObjectNetSerializer), SerializerConfig) {}

	void TestQuantizedIsEqualComparesObjectReferences();
	void TestQuantizeSwitchesBetweenObjectAndPath();

protected:
	typedef TTestSoftPathNetSerializerFixture<FSoftObjectPtr> Super;

	virtual void SetUpTestValues() override;
	virtual FSoftObjectPtr MakeValue(const FString& PathString) const override { return FSoftObjectPtr(FSoftObjectPath(PathString)); }

	static const FSoftObjectNetSerializerConfig SerializerConfig;
};

const FSoftObjectNetSerializerConfig FTestSoftObjectNetSerializer::SerializerConfig;

void FTestSoftObjectNetSerializer::SetUpTestValues()
{
	TestValues.Add(FSoftObjectPtr());
	// A value with a subobject path is followed by one without so the subpath allocation is reused and then released.
	TestValues.Add(FSoftObjectPtr(FSoftObjectPath(TEXT("/Script/NonExistingPlugin.NonExistingClass:NonExistingInstance"))));
	TestValues.Add(FSoftObjectPtr(FSoftObjectPath(TEXT("/Script/NonExistingPlugin.NonExistingClass"))));

	// Non-stably named objects take the object reference path and are covered by the dedicated tests below.
}

UE_NET_TEST_FIXTURE(FTestSoftObjectNetSerializer, TestQuantize)
{
	TestQuantize();
}

UE_NET_TEST_FIXTURE(FTestSoftObjectNetSerializer, TestCloneDynamicState)
{
	TestCloneDynamicState();
}

UE_NET_TEST_FIXTURE(FTestSoftObjectNetSerializer, TestFreeDynamicState)
{
	TestFreeDynamicState();
}

UE_NET_TEST_FIXTURE(FTestSoftObjectNetSerializer, TestSerialize)
{
	TestSerialize();
}

UE_NET_TEST_FIXTURE(FTestSoftObjectNetSerializer, TestRoundtripSerialize)
{
	TestRoundtripSerialize();
}

UE_NET_TEST_FIXTURE(FTestSoftObjectNetSerializer, TestSerializeDelta)
{
	TestSerializeDelta();
}

UE_NET_TEST_FIXTURE(FTestSoftObjectNetSerializer, TestIsEqual)
{
	TestIsEqual();
}

UE_NET_TEST_FIXTURE(FTestSoftObjectNetSerializer, TestValidate)
{
	TestValidate();
}

UE_NET_TEST_FIXTURE(FTestSoftObjectNetSerializer, TestAssetPathIsTokenized)
{
	TestAssetPathIsTokenized();
}

UE_NET_TEST_FIXTURE(FTestSoftObjectNetSerializer, TestQuantizedEqualIgnoresTokenAuthority)
{
	TestQuantizedEqualIgnoresTokenAuthority();
}

UE_NET_TEST_FIXTURE(FTestSoftObjectNetSerializer, TestQuantizedIsEqualComparesObjectReferences)
{
	TestQuantizedIsEqualComparesObjectReferences();
}

UE_NET_TEST_FIXTURE(FTestSoftObjectNetSerializer, TestQuantizeSwitchesBetweenObjectAndPath)
{
	TestQuantizeSwitchesBetweenObjectAndPath();
}

void FTestSoftObjectNetSerializer::TestQuantizedIsEqualComparesObjectReferences()
{
	UTestReplicatedIrisObject* Object0 = Server->CreateObject<UTestReplicatedIrisObject>();
	UTestReplicatedIrisObject* Object1 = Server->CreateObject<UTestReplicatedIrisObject>();
	UE_NET_ASSERT_FALSE(Object0->IsFullNameStableForNetworking());

	const FSoftObjectPtr Value0(Object0);
	const FSoftObjectPtr Value1(Object1);

	FNetExportContext::FBatchExports CurrentPacketBatchExports;
	FNetExports::FExportScope ExportScope = NetExports.MakeExportScope(ServerNetSerializationContext, CurrentPacketBatchExports);

	Quantize(ServerNetSerializationContext, Value0, StateBuffer0);
	ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer0); };
	Quantize(ServerNetSerializationContext, Value1, StateBuffer1);
	ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer1); };
	Quantize(ServerNetSerializationContext, Value0, StateBuffer2);
	ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer2); };

	// The quantized states hold object references rather than paths, so that is what has to be compared.
	UE_NET_ASSERT_TRUE(IsQuantizedEqual(ServerNetSerializationContext, StateBuffer0, StateBuffer2));
	UE_NET_ASSERT_FALSE(IsQuantizedEqual(ServerNetSerializationContext, StateBuffer0, StateBuffer1));
}

void FTestSoftObjectNetSerializer::TestQuantizeSwitchesBetweenObjectAndPath()
{
	UTestReplicatedIrisObject* Object = Server->CreateObject<UTestReplicatedIrisObject>();

	const FSoftObjectPtr ObjectValue(Object);
	const FSoftObjectPtr PathValue(FSoftObjectPath(TEXT("/Script/NonExistingPlugin.NonExistingClass:NonExistingInstance")));

	FNetExportContext::FBatchExports CurrentPacketBatchExports;
	FNetExports::FExportScope ExportScope = NetExports.MakeExportScope(ServerNetSerializationContext, CurrentPacketBatchExports);

	ON_SCOPE_EXIT { FreeDynamicState(ServerNetSerializationContext, StateBuffer0); };

	// Quantizing in place has to release the path allocation when switching to an object and rebuild it when switching back.
	const FSoftObjectPtr ValueSequence[] = {PathValue, ObjectValue, PathValue, ObjectValue};
	for (const FSoftObjectPtr& Value : ValueSequence)
	{
		Quantize(ServerNetSerializationContext, Value, StateBuffer0);
		UE_NET_ASSERT_FALSE(ServerNetSerializationContext.HasErrorOrOverflow());

		FSoftObjectPtr DequantizedValue;
		Dequantize(ServerNetSerializationContext, StateBuffer0, DequantizedValue);
		UE_NET_ASSERT_TRUE(IsEqual(ServerNetSerializationContext, Value, DequantizedValue));
	}
}

}
