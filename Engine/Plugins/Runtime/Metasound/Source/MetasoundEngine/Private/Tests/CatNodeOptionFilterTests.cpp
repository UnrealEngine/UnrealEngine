// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CatNodeConfigTestUtils.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundVertex.h"
#include "Misc/AutomationTest.h"
#include "StructUtils/InstancedStruct.h"
#include "TypeFamily/ChannelTypeFamily.h"

#if WITH_DEV_AUTOMATION_TESTS

// CAT Break and Make type their CAT vertex from a Format setting, so these cover the retype the editor's class
// filter performs to discover the formats its registered interface does not speak for.

namespace Metasound::CatNodeOptionFilter::Tests
{
	static const FName MonoFormat = "Cat:Mono1Dot0";
	static const FName AbstractAmbisonicsFormat = "Cat:Ambisonics";
	static const FName DefaultAmbisonicsFormat = "Cat:AmbisonicsOrder1";

	static const FMetasoundFrontendClassName BreakNodeClassName { "Experimental", "CatBreakOperator", "" };
	static const FMetasoundFrontendClassName MakeNodeClassName { "Experimental", "CatMakeOperator", "" };

	static const FName BreakFormatVertexName = "Input";
	static const FName MakeFormatVertexName = "Output";

	static TInstancedStruct<FMetaSoundFrontendNodeConfiguration> MakeBreakNodeConfiguration()
	{
		using namespace Metasound::Frontend;

		const FNodeClassRegistryKey BreakNodeKey(EMetasoundFrontendClassType::External, BreakNodeClassName, 1, 0);
		return INodeClassRegistry::GetChecked().CreateFrontendNodeConfiguration(BreakNodeKey);
	}

	using Metasound::Test::CatNodeConfig::MakeNodePresenting;

	static bool TrySetFormat(FMetaSoundFrontendNodeConfiguration& InOutConfiguration, const FMetasoundFrontendClass& InRegisteredClass,
		const FName InVertexName, const EVertexDirection InDirection, const FName InDataType)
	{
		const TInstancedStruct<FMetasoundFrontendClassInterface> Presented = InOutConfiguration.OverrideDefaultInterface(InRegisteredClass);
		const FMetasoundFrontendClassInterface& CurrentInterface = Presented.IsValid() ? Presented.Get() : InRegisteredClass.GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = MakeNodePresenting(InRegisteredClass, CurrentInterface);
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		return InOutConfiguration.TrySetVertexDataType(InRegisteredClass, CurrentNode, InVertexName, InDirection, InDataType);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

	static bool TryRetypeBreakInput(const FName InDataType, bool& bOutRetyped)
	{
		using namespace Metasound::Frontend;

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = MakeBreakNodeConfiguration();
		const FNodeClassRegistryKey BreakNodeKey(EMetasoundFrontendClassType::External, BreakNodeClassName, 1, 0);
		FMetasoundFrontendClass RegisteredClass;
		if (!Configuration.IsValid() || !INodeClassRegistry::GetChecked().FindFrontendClassFromRegistered(BreakNodeKey, RegisteredClass))
		{
			return false;
		}

		bOutRetyped = TrySetFormat(Configuration.GetMutable(), RegisteredClass, BreakFormatVertexName, EVertexDirection::Input, InDataType);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatBreakAcceptsAConcreteFormat,
		"Audio.Metasound.Cat.NodeOptionFilter.AcceptsConcreteFormat",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatBreakAcceptsAConcreteFormat::RunTest(const FString&)
	{
		bool bRetyped = false;
		if (!TestTrue(TEXT("CAT Break node offers a configuration"), TryRetypeBreakInput(MonoFormat, bRetyped)))
		{
			return false;
		}

		TestTrue(TEXT("CAT Break accepts a concrete format on its input"), bRetyped);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatBreakRefusesAnUnusableFormat,
		"Audio.Metasound.Cat.NodeOptionFilter.RefusesUnusableFormat",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatBreakRefusesAnUnusableFormat::RunTest(const FString&)
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const Audio::FChannelTypeFamily* Abstract = Audio::GetChannelRegistry().FindChannel(AbstractAmbisonicsFormat);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		if (!TestTrue(TEXT("The abstract format is registered and abstract"), Abstract && Abstract->IsAbstract()))
		{
			return false;
		}

		bool bRetyped = false;
		if (!TestTrue(TEXT("CAT Break node offers a configuration"), TryRetypeBreakInput(AbstractAmbisonicsFormat, bRetyped)))
		{
			return false;
		}

		TestFalse(TEXT("CAT Break refuses an abstract format"), bRetyped);

		TryRetypeBreakInput(NAME_None, bRetyped);
		TestFalse(TEXT("CAT Break refuses an unregistered format"), bRetyped);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatBreakRetypesItsInputVertex,
		"Audio.Metasound.Cat.NodeOptionFilter.RetypesInputVertex",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatBreakRetypesItsInputVertex::RunTest(const FString&)
	{
		using namespace Metasound::Frontend;

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = MakeBreakNodeConfiguration();
		if (!TestTrue(TEXT("CAT Break node offers a configuration"), Configuration.IsValid()))
		{
			return false;
		}

		const FNodeClassRegistryKey BreakNodeKey(EMetasoundFrontendClassType::External, BreakNodeClassName, 1, 0);
		FMetasoundFrontendClass RegisteredClass;
		if (!TestTrue(TEXT("CAT Break node is registered"),
			INodeClassRegistry::GetChecked().FindFrontendClassFromRegistered(BreakNodeKey, RegisteredClass)))
		{
			return false;
		}

		const bool bRetyped = TrySetFormat(Configuration.GetMutable(), RegisteredClass, BreakFormatVertexName, EVertexDirection::Input, MonoFormat);
		if (!TestTrue(TEXT("CAT Break accepts a concrete format"), bRetyped))
		{
			return false;
		}

		const TInstancedStruct<FMetasoundFrontendClassInterface> ConfiguredInterface = Configuration.Get().OverrideDefaultInterface(RegisteredClass);
		if (!TestTrue(TEXT("Retyped configuration produces an interface"), ConfiguredInterface.IsValid()))
		{
			return false;
		}

		if (!TestEqual(TEXT("Retyped Break declares one input"), ConfiguredInterface.Get().Inputs.Num(), 1))
		{
			return false;
		}

		TestEqual(TEXT("Retyped Break takes the requested format"), ConfiguredInterface.Get().Inputs[0].TypeName, MonoFormat);
		TestEqual(TEXT("Mono breaks into a single channel"), ConfiguredInterface.Get().Outputs.Num(), 1);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatMakeResolvesAnAbstractFormat,
		"Audio.Metasound.Cat.NodeOptionFilter.MakeResolvesAbstractFormat",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatMakeResolvesAnAbstractFormat::RunTest(const FString&)
	{
		using namespace Metasound::Frontend;

		const FNodeClassRegistryKey MakeNodeKey(EMetasoundFrontendClassType::External, MakeNodeClassName, 1, 0);
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = INodeClassRegistry::GetChecked().CreateFrontendNodeConfiguration(MakeNodeKey);
		if (!TestTrue(TEXT("CAT Make node offers a configuration"), Configuration.IsValid()))
		{
			return false;
		}

		FMetasoundFrontendClass RegisteredClass;
		if (!TestTrue(TEXT("CAT Make node is registered"),
			INodeClassRegistry::GetChecked().FindFrontendClassFromRegistered(MakeNodeKey, RegisteredClass)))
		{
			return false;
		}

		const bool bRetyped = TrySetFormat(Configuration.GetMutable(), RegisteredClass, MakeFormatVertexName, EVertexDirection::Output,
			AbstractAmbisonicsFormat);
		if (!TestTrue(TEXT("CAT Make accepts an abstract format on its output"), bRetyped))
		{
			return false;
		}

		const TInstancedStruct<FMetasoundFrontendClassInterface> ConfiguredInterface = Configuration.Get().OverrideDefaultInterface(RegisteredClass);
		if (!TestTrue(TEXT("Retyped configuration produces an interface"), ConfiguredInterface.IsValid()))
		{
			return false;
		}

		if (!TestEqual(TEXT("Retyped Make declares one output"), ConfiguredInterface.Get().Outputs.Num(), 1))
		{
			return false;
		}

		TestEqual(TEXT("Retyped Make outputs the default concrete child"), ConfiguredInterface.Get().Outputs[0].TypeName, DefaultAmbisonicsFormat);
		TestEqual(TEXT("First-order ambisonics makes from four channels"), ConfiguredInterface.Get().Inputs.Num(), 4);
		return true;
	}

	// The vertex name is the speaker ID, which never changes with culture; the pin shows the speaker list's display name.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatMakePinsShowSpeakerDisplayNames,
		"Audio.Metasound.Cat.NodeOptionFilter.MakePinsShowSpeakerDisplayNames",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatMakePinsShowSpeakerDisplayNames::RunTest(const FString&)
	{
		using namespace Metasound::Frontend;

		const FNodeClassRegistryKey MakeNodeKey(EMetasoundFrontendClassType::External, MakeNodeClassName, 1, 0);
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = INodeClassRegistry::GetChecked().CreateFrontendNodeConfiguration(MakeNodeKey);
		FMetasoundFrontendClass RegisteredClass;
		if (!TestTrue(TEXT("CAT Make node is registered with a configuration"), Configuration.IsValid()
			&& INodeClassRegistry::GetChecked().FindFrontendClassFromRegistered(MakeNodeKey, RegisteredClass)))
		{
			return false;
		}

		if (!TestTrue(TEXT("CAT Make takes Stereo2Dot0"),
			TrySetFormat(Configuration.GetMutable(), RegisteredClass, MakeFormatVertexName, EVertexDirection::Output, "Cat:Stereo2Dot0")))
		{
			return false;
		}

		const TInstancedStruct<FMetasoundFrontendClassInterface> Interface = Configuration.Get().OverrideDefaultInterface(RegisteredClass);
		if (!TestTrue(TEXT("Stereo Make has two inputs"), Interface.IsValid() && Interface.Get().Inputs.Num() == 2))
		{
			return false;
		}

		const FMetasoundFrontendClassInput& Left = Interface.Get().Inputs[0];
		const FMetasoundFrontendClassInput& Right = Interface.Get().Inputs[1];
		TestEqual(TEXT("The left pin is named by its speaker ID"), Left.Name, FName("FL"));
		TestEqual(TEXT("The right pin is named by its speaker ID"), Right.Name, FName("FR"));
#if WITH_EDITORONLY_DATA
		TestEqual(TEXT("The left pin shows the listed display name"), Left.Metadata.GetDisplayName().ToString(), FString(TEXT("Front Left")));
		TestEqual(TEXT("The right pin shows the listed display name"), Right.Metadata.GetDisplayName().ToString(), FString(TEXT("Front Right")));
#endif // WITH_EDITORONLY_DATA
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
