// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "Interfaces/IPluginManager.h"
#include "MetasoundChannelAgnosticDataSchemas.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundPrimitives.h"

// Covers IDataTypeRegistry::FindDefaultConcreteDataType with the CAT data types, from the C++ root down through the schemas.

namespace Metasound::Test::DataTypeDefaultConcreteTests
{
	static const Frontend::IDataTypeRegistry& GetRegistry()
	{
		return Frontend::IDataTypeRegistry::Get();
	}

	static FName FindDefaultConcrete(FName InDataType)
	{
		PRAGMA_DISABLE_INTERNAL_WARNINGS
		const Frontend::IDataTypeRegistryEntry* Entry = GetRegistry().FindDefaultConcreteDataType(InDataType);
		return Entry ? Entry->GetDataTypeInfo().DataTypeName : NAME_None;
		PRAGMA_ENABLE_INTERNAL_WARNINGS
	}

	// The CAT data types only register when MetasoundExperimental is enabled.
	static bool AreCatDataTypesAvailable()
	{
		return IPluginManager::Get().FindEnabledPlugin(TEXT("MetasoundExperimental")).IsValid();
	}

	static bool IsAbstract(FName InDataType)
	{
		Frontend::FDataTypeRegistryInfo Info;
		return GetRegistry().GetDataTypeInfo(InDataType, Info) && Info.bIsAbstract;
	}

	static_assert(IsPolymorphicDescendant<FDiscreteChannelAgnosticType, FChannelAgnosticType>());
	static_assert(!IsPolymorphicDescendant<FChannelAgnosticType, FDiscreteChannelAgnosticType>());
	static_assert(!IsPolymorphicDescendant<float, FChannelAgnosticType>());
	static_assert(CheckPolymorphicDefaultConcreteType<FChannelAgnosticType>());
	static_assert(CheckPolymorphicDefaultConcreteType<float>());
	static_assert(!IsPolymorphicDescendant<FChannelAgnosticType, FChannelAgnosticType>(), "A data type is not its own descendant");
	static_assert(!IsPolymorphicDescendant<FChannelAgnosticType, void>(), "void ends the chain and is no data type's ancestor");
} // namespace Metasound::Test::DataTypeDefaultConcreteTests

TEST_CLASS(MetasoundDataTypeDefaultConcreteTests, "Audio.Metasound.DataTypeRegistry.DefaultConcreteDataType")
{
	BEFORE_EACH()
	{
		Metasound::EnsureChannelAgnosticDataSchemasLoaded();
	}

	TEST_METHOD(ConcreteDataTypeIsItsOwnDefault)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DataTypeDefaultConcreteTests;

		const FName FloatDataType = GetMetasoundDataTypeName<float>();
		ASSERT_THAT(AreEqual(FloatDataType, FindDefaultConcrete(FloatDataType), TEXT("A data type that is not polymorphic")));
		if (!AreCatDataTypesAvailable())
		{
			return;
		}
		ASSERT_THAT(AreEqual(FName("Cat:Stereo2Dot0"), FindDefaultConcrete("Cat:Stereo2Dot0"), TEXT("A concrete polymorphic data type")));
	}

	TEST_METHOD(UnregisteredDataTypeHasNoDefault)
	{
		using namespace Metasound::Test::DataTypeDefaultConcreteTests;

		ASSERT_THAT(IsTrue(FindDefaultConcrete("Test:DataTypeDefaultConcreteNotRegistered").IsNone()));
		ASSERT_THAT(IsTrue(FindDefaultConcrete(NAME_None).IsNone()));
	}

	TEST_METHOD(AbstractDataTypeResolvesToItsDefaultChild)
	{
		using namespace Metasound::Test::DataTypeDefaultConcreteTests;

		if (!AreCatDataTypesAvailable())
		{
			return;
		}

		ASSERT_THAT(IsTrue(IsAbstract("Cat:Stereo"), TEXT("Cat:Stereo is registered and abstract")));
		ASSERT_THAT(AreEqual(FName("Cat:Stereo2Dot0"), FindDefaultConcrete("Cat:Stereo")));
	}

	TEST_METHOD(AbstractDataTypeResolvesThroughAnAbstractDefaultChild)
	{
		using namespace Metasound::Test::DataTypeDefaultConcreteTests;

		if (!AreCatDataTypesAvailable())
		{
			return;
		}

		ASSERT_THAT(IsTrue(IsAbstract("Cat:Surround") && IsAbstract("Cat:Surround7"), TEXT("Both levels are registered and abstract")));
		ASSERT_THAT(AreEqual(FName("Cat:Surround7Dot1"), FindDefaultConcrete("Cat:Surround")));
	}

	// The C++ root's default is Cat:Discrete, whose default is the Cat:Mono schema.
	TEST_METHOD(RootDataTypeResolvesToMono)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DataTypeDefaultConcreteTests;

		if (!AreCatDataTypesAvailable())
		{
			return;
		}

		const FName RootDataType = GetMetasoundDataTypeName<FChannelAgnosticType>();
		ASSERT_THAT(IsTrue(IsAbstract(RootDataType) && IsAbstract("Cat:Discrete"), TEXT("The root and Cat:Discrete are abstract")));
		ASSERT_THAT(AreEqual(FName("Cat:Mono1Dot0"), FindDefaultConcrete(RootDataType)));
		ASSERT_THAT(AreEqual(FName("Cat:Mono1Dot0"), FindDefaultConcrete("Cat:Discrete")));
		ASSERT_THAT(AreEqual(FName("Cat:AmbisonicsOrder1"), FindDefaultConcrete("Cat:Soundfield")));
	}

	// A default that resolves is a concrete descendant of the abstract data type.
	TEST_METHOD(EveryDefaultIsAConcreteDescendant)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DataTypeDefaultConcreteTests;

		TArray<FString> Problems;
		GetRegistry().IterateDataTypeInfo([&Problems](const Frontend::FDataTypeRegistryInfo& InInfo)
		{
			if (!InInfo.bIsPolymorphic || !InInfo.bIsAbstract)
			{
				return;
			}

			const FName Default = FindDefaultConcrete(InInfo.DataTypeName);
			PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			const bool bIsDescendant = !Default.IsNone() && IsCastable(Default, InInfo.DataTypeName);
			PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
			if (!Default.IsNone() && (IsAbstract(Default) || !bIsDescendant))
			{
				Problems.Add(FString::Printf(TEXT("%s resolves to '%s'"), *InInfo.DataTypeName.ToString(), *Default.ToString()));
			}
		});
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Join(Problems, TEXT("; "))));
	}

	TEST_METHOD(DefaultConcreteDataTypeNameReachesTheRegistry)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DataTypeDefaultConcreteTests;

		ASSERT_THAT(IsTrue(GetPolymorphicDefaultConcreteDataTypeName<float>().IsNone()));

		if (!AreCatDataTypesAvailable())
		{
			return;
		}

		Frontend::FDataTypeRegistryInfo StereoInfo;
		ASSERT_THAT(IsTrue(GetRegistry().GetDataTypeInfo("Cat:Stereo", StereoInfo)));
		ASSERT_THAT(AreEqual(FName("Cat:Stereo2Dot0"), StereoInfo.DefaultConcreteDataTypeName, TEXT("From the schema")));

		Frontend::FDataTypeRegistryInfo ConcreteInfo;
		ASSERT_THAT(IsTrue(GetRegistry().GetDataTypeInfo("Cat:Stereo2Dot0", ConcreteInfo)));
		ASSERT_THAT(IsTrue(ConcreteInfo.DefaultConcreteDataTypeName.IsNone(), TEXT("A concrete schema names no default")));

		Frontend::FDataTypeRegistryInfo RootInfo;
		ASSERT_THAT(IsTrue(GetRegistry().GetDataTypeInfo(GetMetasoundDataTypeName<FChannelAgnosticType>(), RootInfo)));
		ASSERT_THAT(AreEqual(FName("Cat:Discrete"), RootInfo.DefaultConcreteDataTypeName, TEXT("From a C++ default")));

		Frontend::FDataTypeRegistryInfo DiscreteInfo;
		ASSERT_THAT(IsTrue(GetRegistry().GetDataTypeInfo("Cat:Discrete", DiscreteInfo)));
		ASSERT_THAT(AreEqual(FName("Cat:Mono"), DiscreteInfo.DefaultConcreteDataTypeName, TEXT("From a default by name")));

	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
