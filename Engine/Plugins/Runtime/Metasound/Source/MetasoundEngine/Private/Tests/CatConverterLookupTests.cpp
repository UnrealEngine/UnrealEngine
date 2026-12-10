// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CatNodeConfigTestUtils.h"
#include "MetasoundChannelAgnosticDataSchemas.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundVertex.h"
#include "Misc/AutomationTest.h"
#include "StructUtils/InstancedStruct.h"
#include "TypeFamily/ChannelTypeFamily.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace Metasound::CatConverterLookup::Tests
{
	static const FName CatFormat = "Cat";
	static const FName StereoFormat = "Cat:Stereo2Dot0";
	static const FName MonoFormat = "Cat:Mono1Dot0";
	static const FName SurroundFormat = "Cat:Surround7Dot1";
	static const FName AbstractAmbisonicsFormat = "Cat:Ambisonics";

	static const FMetasoundFrontendClassName CastNodeClassName { "Experimental", "CatCastingOperator", "" };

	static bool IsCatHierarchyRegistered()
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		return IsChildOfByName(StereoFormat, CatFormat);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

	static bool OffersCastNode(const FName InFromFormat, const FName InToFormat)
	{
		using namespace Metasound::Frontend;

		const TArray<FConverterNodeClassInfo> Converters = INodeClassRegistry::GetChecked().GetPossibleConverterNodes(InFromFormat, InToFormat);
		return Converters.ContainsByPredicate([](const FConverterNodeClassInfo& InConverter)
		{
			return InConverter.NodeKey.ClassName == CastNodeClassName;
		});
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatCastOfferedFromAConcreteFormat,
		"Audio.Metasound.Cat.ConverterLookup.FromConcreteFormat",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatCastOfferedFromAConcreteFormat::RunTest(const FString&)
	{
		if (!TestTrue(TEXT("CAT hierarchy is registered"), IsCatHierarchyRegistered()))
		{
			return false;
		}

		TestTrue(TEXT("Cast offered from a concrete format to the family root"), OffersCastNode(StereoFormat, CatFormat));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatCastOfferedBetweenConcreteFormats,
		"Audio.Metasound.Cat.ConverterLookup.BetweenConcreteFormats",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatCastOfferedBetweenConcreteFormats::RunTest(const FString&)
	{
		if (!TestTrue(TEXT("CAT hierarchy is registered"), IsCatHierarchyRegistered()))
		{
			return false;
		}

		TestTrue(TEXT("Cast offered between two concrete formats"), OffersCastNode(StereoFormat, MonoFormat));
		return true;
	}

	using Metasound::Test::CatNodeConfig::MakeNodePresenting;

	/** Kept distinct from Refused so a negative check cannot pass because the configuration was never
	 *  built - a version bump on the cast node would otherwise silently retire those assertions.
	 */
	enum class ENarrowOutcome : uint8
	{
		NoConfiguration,
		Refused,
		Narrowed
	};

	// Sets the cast node's output format on a default configuration from the registry.
	static ENarrowOutcome NarrowOnto(const FName InDataType)
	{
		using namespace Metasound::Frontend;

		const INodeClassRegistry& Registry = INodeClassRegistry::GetChecked();
		const FNodeClassRegistryKey CastNodeKey(EMetasoundFrontendClassType::External, CastNodeClassName, 1, 0);
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = Registry.CreateFrontendNodeConfiguration(CastNodeKey);
		FMetasoundFrontendClass RegisteredClass;
		if (!Configuration.IsValid() || !Registry.FindFrontendClassFromRegistered(CastNodeKey, RegisteredClass))
		{
			return ENarrowOutcome::NoConfiguration;
		}

		const FName CastOutputName = "Output";
		const TInstancedStruct<FMetasoundFrontendClassInterface> Presented = Configuration.Get().OverrideDefaultInterface(RegisteredClass);
		const FMetasoundFrontendClassInterface& CurrentInterface = Presented.IsValid() ? Presented.Get() : RegisteredClass.GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = MakeNodePresenting(RegisteredClass, CurrentInterface);
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const bool bNarrowed = Configuration.GetMutable().TrySetVertexDataType(RegisteredClass, CurrentNode,
			CastOutputName, EVertexDirection::Output, InDataType);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		return bNarrowed ? ENarrowOutcome::Narrowed : ENarrowOutcome::Refused;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatCastNarrowsOntoAConcreteFormat,
		"Audio.Metasound.Cat.ConverterLookup.NarrowsOntoConcreteFormat",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatCastNarrowsOntoAConcreteFormat::RunTest(const FString&)
	{
		if (!TestTrue(TEXT("CAT hierarchy is registered"), IsCatHierarchyRegistered()))
		{
			return false;
		}

		TestEqual(TEXT("Narrows onto a concrete format"), (int32)NarrowOnto(SurroundFormat), (int32)ENarrowOutcome::Narrowed);
		TestEqual(TEXT("Narrows onto another concrete format"), (int32)NarrowOnto(MonoFormat), (int32)ENarrowOutcome::Narrowed);

		// An abstract destination resolves to its concrete default. Refusing it would have offered
		// the conversion for an abstract intermediate pin and then connected nothing.
		TestEqual(TEXT("Resolves an abstract intermediate format"), (int32)NarrowOnto(AbstractAmbisonicsFormat), (int32)ENarrowOutcome::Narrowed);

		// The root resolves through Cat:Discrete to mono.
		TestEqual(TEXT("Resolves the family root"), (int32)NarrowOnto(CatFormat), (int32)ENarrowOutcome::Narrowed);
		TestEqual(TEXT("Refuses a type outside the family"), (int32)NarrowOnto("Int32"), (int32)ENarrowOutcome::Refused);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatCastNotOfferedOutsideTheFamily,
		"Audio.Metasound.Cat.ConverterLookup.OutsideTheFamily",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatCastNotOfferedOutsideTheFamily::RunTest(const FString&)
	{
		if (!TestTrue(TEXT("CAT hierarchy is registered"), IsCatHierarchyRegistered()))
		{
			return false;
		}

		TestFalse(TEXT("Cast not offered to a non-CAT type"), OffersCastNode(StereoFormat, "Int32"));
		TestFalse(TEXT("Cast not offered from a non-CAT type"), OffersCastNode("Int32", CatFormat));
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
