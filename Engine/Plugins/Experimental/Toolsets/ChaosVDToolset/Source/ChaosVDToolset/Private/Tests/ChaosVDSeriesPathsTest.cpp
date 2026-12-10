// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Series/ChaosVDSeriesPaths.h"

namespace UE::ChaosVDToolset::Tests
{
	TSharedRef<FJsonObject> ParseJsonObject(const FString& Text)
	{
		TSharedPtr<FJsonObject> Object;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		FJsonSerializer::Deserialize(Reader, Object);
		return Object.IsValid() ? Object.ToSharedRef() : MakeShared<FJsonObject>();
	}

	TSharedPtr<FJsonValue> ParseJsonValue(const FString& Text)
	{
		return ParseJsonObject(FString::Printf(TEXT("{\"V\":%s}"), *Text))->TryGetField(TEXT("V"));
	}

	const Series::FPathLeaf* FindLeaf(const TArray<Series::FPathLeaf>& Leaves, const FString& Path)
	{
		return Leaves.FindByPredicate([&Path](const Series::FPathLeaf& Leaf) { return Leaf.Path == Path; });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDSeriesPathsFlattenTest,
	"ChaosVDToolset.Series.Paths.Flatten",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDSeriesPathsFlattenTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FJsonObject> Bag = ParseJsonObject(TEXT("{\"Scalars\":{\"Speed\":2.5},\"Bools\":{\"bFalling\":true},\"Vectors\":{\"Velocity\":{\"X\":0,\"Y\":0,\"Z\":-16.33}},\"Names\":{\"Mode\":\"Falling\"}}"));

	TArray<Series::FPathLeaf> Leaves;
	Series::FlattenPaths(TEXT("ExtraData.BagProbe.ChaosVDProbeValues"), Bag, Leaves);

	const Series::FPathLeaf* Speed = FindLeaf(Leaves, TEXT("ExtraData.BagProbe.ChaosVDProbeValues.Scalars.Speed"));
	TestTrue(TEXT("A number leaf is listed"), Speed != nullptr && Speed->Type == Series::EPathValueType::Number);

	const Series::FPathLeaf* Velocity = FindLeaf(Leaves, TEXT("ExtraData.BagProbe.ChaosVDProbeValues.Vectors.Velocity"));
	TestTrue(TEXT("An object node is listed"), Velocity != nullptr && Velocity->Type == Series::EPathValueType::Object);

	const Series::FPathLeaf* VelocityZ = FindLeaf(Leaves, TEXT("ExtraData.BagProbe.ChaosVDProbeValues.Vectors.Velocity.Z"));
	TestTrue(TEXT("A nested leaf is listed"), VelocityZ != nullptr && VelocityZ->Type == Series::EPathValueType::Number);

	const Series::FPathLeaf* Mode = FindLeaf(Leaves, TEXT("ExtraData.BagProbe.ChaosVDProbeValues.Names.Mode"));
	TestTrue(TEXT("A string leaf is listed"), Mode != nullptr && Mode->Type == Series::EPathValueType::String);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDSeriesPathsFindArrayIndexTest,
	"ChaosVDToolset.Series.Paths.FindArrayIndex",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDSeriesPathsFindArrayIndexTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	const TSharedRef<FJsonObject> Object = ParseJsonObject(TEXT("{\"A\":[{\"B\":3},{\"B\":4}]}"));

	const TSharedPtr<FJsonValue> Second = Series::FindPathValue(Object, TEXT("A[1].B"));
	TestTrue(TEXT("An array element resolves"), Second.IsValid());
	if (Second.IsValid())
	{
		TestEqual(TEXT("The second element's value"), Second->AsNumber(), 4.0);
	}

	TestFalse(TEXT("An index past the end resolves to nothing"), Series::FindPathValue(Object, TEXT("A[2].B")).IsValid());
	TestFalse(TEXT("A missing field resolves to nothing"), Series::FindPathValue(Object, TEXT("C")).IsValid());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDSeriesPathsValuesDifferTest,
	"ChaosVDToolset.Series.Paths.ValuesDiffer",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FChaosVDSeriesPathsValuesDifferTest::RunTest(const FString& Parameters)
{
	using namespace UE::ChaosVDToolset;
	using namespace UE::ChaosVDToolset::Tests;

	TestFalse(TEXT("Numbers within tolerance are equal"), Series::ValuesDiffer(ParseJsonValue(TEXT("1.0")), ParseJsonValue(TEXT("1.05")), 0.1));
	TestTrue(TEXT("Numbers beyond tolerance differ"), Series::ValuesDiffer(ParseJsonValue(TEXT("1.0")), ParseJsonValue(TEXT("1.05")), 0.01));
	TestTrue(TEXT("Objects compare leaf by leaf"), Series::ValuesDiffer(ParseJsonValue(TEXT("{\"X\":0}")), ParseJsonValue(TEXT("{\"X\":0.2}")), 0.1));
	TestTrue(TEXT("Strings compare by equality"), Series::ValuesDiffer(ParseJsonValue(TEXT("\"Walking\"")), ParseJsonValue(TEXT("\"Falling\"")), 0.0));
	TestTrue(TEXT("A missing value differs from a present one"), Series::ValuesDiffer(nullptr, ParseJsonValue(TEXT("1")), 0.0));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
