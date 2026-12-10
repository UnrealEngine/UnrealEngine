// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetaSoundPolyTestNode.h"
#include "MetasoundEnum.h"
#include "MetasoundEnumConverterNode.h"
#include "MetasoundEnumRegistrationMacro.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundPrimitives.h"

// Covers GetPossibleConverterNodes offering a converter registered against a polymorphic base to a pin
// carrying a concrete derived type, which is how the shared enum converters are registered.

#define LOCTEXT_NAMESPACE "MetasoundConverterNodeLookupTests"

namespace Metasound
{
	// Which enum this is does not matter, only that it derives from the abstract "Enum" base.
	enum class EEnumConverterLookupTest : int32
	{
		First = 1,
		Second = 2
	};

	DECLARE_METASOUND_ENUM(EEnumConverterLookupTest, EEnumConverterLookupTest::First, METASOUNDENGINETEST_API,
		FEnumConverterLookupTestType, FEnumConverterLookupTestTypeInfo, FEnumConverterLookupTestReadRef, FEnumConverterLookupTestWriteRef)

	DEFINE_METASOUND_ENUM_BEGIN(EEnumConverterLookupTest, FEnumConverterLookupTestType, "EnumConverterLookupTest")
		DEFINE_METASOUND_ENUM_ENTRY(EEnumConverterLookupTest::First,  "EnumConverterLookupTestFirst",  "First",  "EnumConverterLookupTestFirstTT",  "First"),
		DEFINE_METASOUND_ENUM_ENTRY(EEnumConverterLookupTest::Second, "EnumConverterLookupTestSecond", "Second", "EnumConverterLookupTestSecondTT", "Second")
	DEFINE_METASOUND_ENUM_END()
}

namespace Metasound::Test::ConverterLookup
{
	// RegisterConversionNode does not resolve the node class, so these need nothing behind them -
	// and a real node would be pulled into the automated node sweep.
	Frontend::FNodeClassRegistryKey MakeStandInNodeKey(const FName InName)
	{
		return Frontend::FNodeClassRegistryKey(
			EMetasoundFrontendClassType::External, FNodeClassName{ "Test", InName, "" }, 1, 0);
	}

	Frontend::FConverterNodeClassInfo MakeStandInConverter(const FName InName)
	{
		return Frontend::FConverterNodeClassInfo{ "In", "Out", MakeStandInNodeKey(InName) };
	}

	bool ContainsNodeClass(TArrayView<const Frontend::FConverterNodeClassInfo> InConverters, const FMetasoundFrontendClassName& InClassName)
	{
		return InConverters.ContainsByPredicate([&InClassName](const Frontend::FConverterNodeClassInfo& InConverter)
		{
			return InConverter.NodeKey.ClassName == InClassName;
		});
	}

	FName GetPolyTypeName(const EMetaSoundPolyTestType InType)
	{
		return Metasound::Test::PolyTestNode::GetDataTypeName(InType);
	}
}

TEST_CLASS_WITH_TAGS(
	MetasoundConverterNodeLookupTests,
	"Audio.Metasound.Frontend.ConverterNodeLookup",
	"[MustPass]")
{
	// Torn down unconditionally: an entry left behind leaks into the editor's insert menu for the rest
	// of the session.
	TArray<TPair<Metasound::Frontend::FConverterNodeClassRegistryKey, Metasound::Frontend::FNodeClassRegistryKey>> StandInRegistrations;

	void RegisterStandIn(const FName InFromDataType, const FName InToDataType, const FName InNodeName)
	{
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::ConverterLookup;

		const FConverterNodeClassRegistryKey Key { InFromDataType, InToDataType };
		const FConverterNodeClassInfo Converter = MakeStandInConverter(InNodeName);
		INodeClassRegistry::GetChecked().RegisterConversionNode(Key, Converter);
		StandInRegistrations.Emplace(Key, Converter.NodeKey);
	}

	AFTER_EACH()
	{
		using namespace Metasound::Frontend;

		for (const TPair<FConverterNodeClassRegistryKey, FNodeClassRegistryKey>& Registration : StandInRegistrations)
		{
			INodeClassRegistry::GetChecked().UnregisterConversionNode(Registration.Key, Registration.Value);
		}
		StandInRegistrations.Empty();
	}

	TEST_METHOD(SharedEnumConvertersAreReachableFromAConcreteEnum)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::ConverterLookup;

		INodeClassRegistry& Registry = INodeClassRegistry::GetChecked();
		const FName EnumType = GetMetasoundDataTypeName<FEnumConverterLookupTestType>();
		const FName Int32Type = GetMetasoundDataTypeName<int32>();
		const FName StringType = GetMetasoundDataTypeName<FString>();

		ASSERT_THAT(IsTrue(
			ContainsNodeClass(Registry.GetPossibleConverterNodes(EnumType, Int32Type), EnumConversion::GetEnumToIntNodeClassKey().ClassName),
			TEXT("Enum To Int offered for a concrete enum output")));

		ASSERT_THAT(IsTrue(
			ContainsNodeClass(Registry.GetPossibleConverterNodes(EnumType, StringType), EnumConversion::GetEnumToStringNodeClassKey().ClassName),
			TEXT("Enum To String offered for a concrete enum output")));

		ASSERT_THAT(IsTrue(
			ContainsNodeClass(Registry.GetPossibleConverterNodes(Int32Type, GetMetasoundDataTypeName<FEnumBase>()), EnumConversion::GetIntToEnumNodeClassKey().ClassName),
			TEXT("Enum From Int offered for an abstract enum input")));

		ASSERT_THAT(IsTrue(
			ContainsNodeClass(Registry.GetPossibleConverterNodes(Int32Type, EnumType), EnumConversion::GetIntToEnumNodeClassKey().ClassName),
			TEXT("Enum From Int offered for a concrete enum input")));
	}

	TEST_METHOD(BaseRegisteredConverterIsReachableFromADerivedOutput)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::ConverterLookup;

		const FName Int32Type = GetMetasoundDataTypeName<int32>();
		RegisterStandIn(GetPolyTypeName(EMetaSoundPolyTestType::Base), Int32Type, "ConverterLookupBase");

		const TArray<FConverterNodeClassInfo> Converters = INodeClassRegistry::GetChecked().GetPossibleConverterNodes(
			GetPolyTypeName(EMetaSoundPolyTestType::DerivedA), Int32Type);

		ASSERT_THAT(IsTrue(
			ContainsNodeClass(Converters, MakeStandInNodeKey("ConverterLookupBase").ClassName),
			TEXT("Base-registered converter offered for a derived output pin")));
	}

	// The editor inserts the front of the list.
	TEST_METHOD(ExactRegistrationIsPreferredOverABaseRegistration)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::ConverterLookup;

		const FName Int32Type = GetMetasoundDataTypeName<int32>();
		const FName DerivedAType = GetPolyTypeName(EMetaSoundPolyTestType::DerivedA);

		RegisterStandIn(GetPolyTypeName(EMetaSoundPolyTestType::Base), Int32Type, "ConverterLookupBase");
		RegisterStandIn(DerivedAType, Int32Type, "ConverterLookupExact");

		const TArray<FConverterNodeClassInfo> Converters = INodeClassRegistry::GetChecked().GetPossibleConverterNodes(DerivedAType, Int32Type);

		ASSERT_THAT(AreEqual(Converters.Num(), 2));
		ASSERT_THAT(AreEqual(Converters[0].NodeKey.ClassName, MakeStandInNodeKey("ConverterLookupExact").ClassName));
		ASSERT_THAT(AreEqual(Converters[1].NodeKey.ClassName, MakeStandInNodeKey("ConverterLookupBase").ClassName));
	}

	TEST_METHOD(UnrelatedTypesFindNoConverter)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::ConverterLookup;

		const FName Int32Type = GetMetasoundDataTypeName<int32>();
		RegisterStandIn(GetPolyTypeName(EMetaSoundPolyTestType::Base), Int32Type, "ConverterLookupBase");

		const TArray<FConverterNodeClassInfo> Converters = INodeClassRegistry::GetChecked().GetPossibleConverterNodes(
			GetMetasoundDataTypeName<FString>(), Int32Type);

		ASSERT_THAT(IsTrue(
			!ContainsNodeClass(Converters, MakeStandInNodeKey("ConverterLookupBase").ClassName),
			TEXT("Base-registered converter not offered from a type outside the hierarchy")));
	}

	TEST_METHOD(DestinationTypeIsWidened)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::ConverterLookup;

		const FName BaseType = GetPolyTypeName(EMetaSoundPolyTestType::Base);
		RegisterStandIn(GetMetasoundDataTypeName<int32>(), BaseType, "ConverterLookupBase");

		const TArray<FConverterNodeClassInfo> Converters = INodeClassRegistry::GetChecked().GetPossibleConverterNodes(
			GetMetasoundDataTypeName<int32>(), GetPolyTypeName(EMetaSoundPolyTestType::DerivedA));

		ASSERT_THAT(IsTrue(
			ContainsNodeClass(Converters, MakeStandInNodeKey("ConverterLookupBase").ClassName),
			TEXT("Converter producing the base offered for a derived destination pin")));
	}

	TEST_METHOD(ExactDestinationIsPreferredOverAWidenedOne)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::ConverterLookup;

		const FName Int32Type = GetMetasoundDataTypeName<int32>();
		const FName BaseType = GetPolyTypeName(EMetaSoundPolyTestType::Base);
		const FName DerivedType = GetPolyTypeName(EMetaSoundPolyTestType::DerivedA);

		RegisterStandIn(Int32Type, BaseType, "ConverterLookupBase");
		RegisterStandIn(Int32Type, DerivedType, "ConverterLookupExactDestination");

		const TArray<FConverterNodeClassInfo> Converters =
			INodeClassRegistry::GetChecked().GetPossibleConverterNodes(Int32Type, DerivedType);

		ASSERT_THAT(IsTrue(!Converters.IsEmpty(), TEXT("Converters found")));
		ASSERT_THAT(AreEqual(
			Converters[0].NodeKey.ClassName,
			MakeStandInNodeKey("ConverterLookupExactDestination").ClassName));
	}

	// The walk must still match the type itself, and stop at a root rather than chase its void base.
	TEST_METHOD(NonPolymorphicTypesStillMatchOnTheirOwnKey)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::ConverterLookup;

		const FName Int32Type = GetMetasoundDataTypeName<int32>();
		const FName StringType = GetMetasoundDataTypeName<FString>();
		RegisterStandIn(StringType, Int32Type, "ConverterLookupExact");

		const TArray<FConverterNodeClassInfo> Converters = INodeClassRegistry::GetChecked().GetPossibleConverterNodes(StringType, Int32Type);

		ASSERT_THAT(IsTrue(
			ContainsNodeClass(Converters, MakeStandInNodeKey("ConverterLookupExact").ClassName),
			TEXT("Exact registration still found for a type with no polymorphic base")));
	}
};

#undef LOCTEXT_NAMESPACE

#endif // WITH_DEV_AUTOMATION_TESTS
