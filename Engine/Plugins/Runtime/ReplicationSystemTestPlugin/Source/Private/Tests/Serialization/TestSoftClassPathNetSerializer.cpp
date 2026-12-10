// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestSoftPathNetSerializerFixture.h"
#include "Iris/Serialization/SoftObjectNetSerializers.h"
#include "Tests/ReplicationSystem/ReplicatedTestObject.h"
#include "UObject/SoftObjectPath.h"

namespace UE::Net::Private
{

class FTestSoftClassPathNetSerializer : public TTestSoftPathNetSerializerFixture<FSoftClassPath>
{
public:
	FTestSoftClassPathNetSerializer() : Super(UE_NET_GET_SERIALIZER(FSoftClassPathNetSerializer), SerializerConfig) {}

protected:
	typedef TTestSoftPathNetSerializerFixture<FSoftClassPath> Super;

	virtual void SetUpTestValues() override;
	virtual FSoftClassPath MakeValue(const FString& PathString) const override { return FSoftClassPath(PathString); }

	static const FSoftClassPathNetSerializerConfig SerializerConfig;
};

const FSoftClassPathNetSerializerConfig FTestSoftClassPathNetSerializer::SerializerConfig;

void FTestSoftClassPathNetSerializer::SetUpTestValues()
{
	TestValues.Add(FSoftClassPath());
	TestValues.Add(FSoftClassPath(TEXT("/Script/NonExistingPlugin.NonExistingClass")));
	TestValues.Add(FSoftClassPath(TEXT("/Script/ReplicationSystemTestPlugin.MockDataStream")));
	check(TestValues[TestValues.Num() - 1].ResolveClass() != nullptr);
}

UE_NET_TEST_FIXTURE(FTestSoftClassPathNetSerializer, TestQuantize)
{
	TestQuantize();
}

UE_NET_TEST_FIXTURE(FTestSoftClassPathNetSerializer, TestCloneDynamicState)
{
	TestCloneDynamicState();
}

UE_NET_TEST_FIXTURE(FTestSoftClassPathNetSerializer, TestFreeDynamicState)
{
	TestFreeDynamicState();
}

UE_NET_TEST_FIXTURE(FTestSoftClassPathNetSerializer, TestSerialize)
{
	TestSerialize();
}

UE_NET_TEST_FIXTURE(FTestSoftClassPathNetSerializer, TestRoundtripSerialize)
{
	TestRoundtripSerialize();
}

UE_NET_TEST_FIXTURE(FTestSoftClassPathNetSerializer, TestSerializeDelta)
{
	TestSerializeDelta();
}

UE_NET_TEST_FIXTURE(FTestSoftClassPathNetSerializer, TestIsEqual)
{
	TestIsEqual();
}

UE_NET_TEST_FIXTURE(FTestSoftClassPathNetSerializer, TestValidate)
{
	TestValidate();
}

UE_NET_TEST_FIXTURE(FTestSoftClassPathNetSerializer, TestAssetPathIsTokenized)
{
	TestAssetPathIsTokenized();
}

UE_NET_TEST_FIXTURE(FTestSoftClassPathNetSerializer, TestQuantizedEqualIgnoresTokenAuthority)
{
	TestQuantizedEqualIgnoresTokenAuthority();
}

}
