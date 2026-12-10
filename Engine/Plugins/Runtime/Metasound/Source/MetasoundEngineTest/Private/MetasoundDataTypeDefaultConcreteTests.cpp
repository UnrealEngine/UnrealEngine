// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundChannelAgnosticDataSchemas.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundPrimitives.h"
#include "TypeFamily/ChannelTypeFamily.h"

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
		PRAGMA_ENABLE_INTERNAL_WARNINGS
		return Entry ? Entry->GetDataTypeInfo().DataTypeName : FName();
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

		ASSERT_THAT(IsTrue(IsAbstract("Cat:Ambisonics"), TEXT("Cat:Ambisonics is registered and abstract")));
		ASSERT_THAT(AreEqual(FName("Cat:AmbisonicsOrder1"), FindDefaultConcrete("Cat:Ambisonics")));
	}

	TEST_METHOD(AbstractDataTypeResolvesThroughAnAbstractDefaultChild)
	{
		using namespace Metasound::Test::DataTypeDefaultConcreteTests;

		ASSERT_THAT(IsTrue(IsAbstract("Cat:Soundfield") && IsAbstract("Cat:Ambisonics"), TEXT("Both levels are registered and abstract")));
		ASSERT_THAT(AreEqual(FName("Cat:AmbisonicsOrder1"), FindDefaultConcrete("Cat:Soundfield")));
	}

	// The C++ root's default is Cat:Discrete, whose default is the Cat:Mono1Dot0 schema.
	TEST_METHOD(RootDataTypeResolvesToMono)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DataTypeDefaultConcreteTests;

		const FName RootDataType = GetMetasoundDataTypeName<FChannelAgnosticType>();
		ASSERT_THAT(IsTrue(IsAbstract(RootDataType) && IsAbstract("Cat:Discrete"), TEXT("The root and Cat:Discrete are abstract")));
		ASSERT_THAT(AreEqual(FName("Cat:Mono1Dot0"), FindDefaultConcrete(RootDataType)));
		ASSERT_THAT(AreEqual(FName("Cat:Mono1Dot0"), FindDefaultConcrete("Cat:Discrete")));
		ASSERT_THAT(AreEqual(FName("Cat:AmbisonicsOrder1"), FindDefaultConcrete("Cat:Soundfield")));
	}

	// Every abstract data type resolves, and to a concrete descendant. A default chain that ends at nothing, such as a pruned
	// schema still named as a default, would otherwise only show up as an assert on the first abstract-typed vertex.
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
			if (Default.IsNone())
			{
				Problems.Add(FString::Printf(TEXT("%s resolves to nothing (its default is '%s')"),
					*InInfo.DataTypeName.ToString(), *InInfo.DefaultConcreteDataTypeName.ToString()));
				return;
			}

			PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			const bool bIsDescendant = IsCastable(Default, InInfo.DataTypeName);
			PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
			if (IsAbstract(Default) || !bIsDescendant)
			{
				Problems.Add(FString::Printf(TEXT("%s resolves to '%s'"), *InInfo.DataTypeName.ToString(), *Default.ToString()));
			}
		});
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Join(Problems, TEXT("; "))));
	}

	// The channel registry keeps its own default chain, and FindConcreteChannelChecked asserts when it ends at nothing.
	TEST_METHOD(EveryAbstractChannelFormatHasAConcreteDefault)
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const Audio::IChannelTypeRegistry& Registry = Audio::GetChannelRegistry();
		ASSERT_THAT(IsTrue(Registry.FindChannel("Cat:Discrete") != nullptr, TEXT("The CAT formats are registered")));
		TArray<FString> Problems;
		for (const TSharedRef<const Audio::FChannelTypeFamily>& Format : Registry.GetAllChannelFormats())
		{
			if (Format->IsAbstract() && !Registry.FindConcreteChannel(Format->GetName()))
			{
				TArray<FString> Chain;
				for (const Audio::FChannelTypeFamily* Link = &Format.Get(); Link; Link = Link->GetDefaultChild())
				{
					Chain.Add(Link->GetName().ToString());
				}
				Problems.Add(FString::Join(Chain, TEXT(" -> ")) + TEXT(" -> (none)"));
			}
		}
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Join(Problems, TEXT("; "))));
	}

	TEST_METHOD(DefaultConcreteDataTypeNameReachesTheRegistry)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DataTypeDefaultConcreteTests;

		ASSERT_THAT(IsTrue(GetPolymorphicDefaultConcreteDataTypeName<float>().IsNone()));

		Frontend::FDataTypeRegistryInfo AmbisonicsInfo;
		ASSERT_THAT(IsTrue(GetRegistry().GetDataTypeInfo("Cat:Ambisonics", AmbisonicsInfo)));
		ASSERT_THAT(AreEqual(FName("Cat:AmbisonicsOrder1"), AmbisonicsInfo.DefaultConcreteDataTypeName, TEXT("From the schema")));

		Frontend::FDataTypeRegistryInfo ConcreteInfo;
		ASSERT_THAT(IsTrue(GetRegistry().GetDataTypeInfo("Cat:Stereo2Dot0", ConcreteInfo)));
		ASSERT_THAT(IsTrue(ConcreteInfo.DefaultConcreteDataTypeName.IsNone(), TEXT("A concrete schema names no default")));

		Frontend::FDataTypeRegistryInfo RootInfo;
		ASSERT_THAT(IsTrue(GetRegistry().GetDataTypeInfo(GetMetasoundDataTypeName<FChannelAgnosticType>(), RootInfo)));
		ASSERT_THAT(AreEqual(FName("Cat:Discrete"), RootInfo.DefaultConcreteDataTypeName, TEXT("From a C++ default")));

		Frontend::FDataTypeRegistryInfo DiscreteInfo;
		ASSERT_THAT(IsTrue(GetRegistry().GetDataTypeInfo("Cat:Discrete", DiscreteInfo)));
		ASSERT_THAT(AreEqual(FName("Cat:Mono1Dot0"), DiscreteInfo.DefaultConcreteDataTypeName, TEXT("From a default by name")));

	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
