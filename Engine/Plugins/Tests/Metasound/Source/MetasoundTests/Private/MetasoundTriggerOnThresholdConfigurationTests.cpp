// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/Find.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundVertex.h"
#include "Misc/AutomationTest.h"
#include "StructUtils/InstancedStruct.h"

#if WITH_DEV_AUTOMATION_TESTS

// Pins produced by each Trigger On Threshold configuration, and retyping from a connected pin.
namespace MetasoundTriggerOnThresholdConfigurationTestsPrivate
{
	const FMetasoundFrontendClassName ClassName{ "UE", "Trigger On Threshold", "" };

	Metasound::Frontend::FNodeClassRegistryKey GetNodeKey()
	{
		return Metasound::Frontend::FNodeClassRegistryKey(EMetasoundFrontendClassType::External, ClassName, 1, 0);
	}

	FName FindInputType(const FMetasoundFrontendClassInterface& InInterface, const FName InVertexName)
	{
		const FMetasoundFrontendClassInput* Input = Algo::FindBy(InInterface.Inputs, InVertexName, &FMetasoundFrontendClassInput::Name);

		return Input ? Input->TypeName : FName();
	}

	bool TryGetRegistered(TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& OutConfiguration, FMetasoundFrontendClass& OutClass)
	{
		using namespace Metasound::Frontend;

		const INodeClassRegistry& Registry = INodeClassRegistry::GetChecked();
		OutConfiguration = Registry.CreateFrontendNodeConfiguration(GetNodeKey());
		return OutConfiguration.IsValid() && Registry.FindFrontendClassFromRegistered(GetNodeKey(), OutClass);
	}

	FMetasoundFrontendNode MakeNodePresenting(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendClassInterface& InInterface)
	{
		FMetasoundFrontendNode Node(InClass, TInstancedStruct<FMetaSoundFrontendNodeConfiguration>());
		Node.ClassInterfaceOverride = TInstancedStruct<FMetasoundFrontendClassInterface>::Make(InInterface);
		Node.Interface = FMetasoundFrontendNodeInterface(InInterface);
		return Node;
	}

	FMetasoundFrontendNode MakeCurrentNode(const TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& InConfiguration,
		const FMetasoundFrontendClass& InClass)
	{
		const TInstancedStruct<FMetasoundFrontendClassInterface> Presented = InConfiguration.Get().OverrideDefaultInterface(InClass);
		return MakeNodePresenting(InClass, Presented.IsValid() ? Presented.Get() : InClass.GetDefaultInterface());
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundTriggerOnThresholdRetypesFromInputTest,
	"Audio.Metasound.Nodes.TriggerOnThreshold.RetypesFromInputDataType",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundTriggerOnThresholdRetypesFromInputTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace MetasoundTriggerOnThresholdConfigurationTestsPrivate;

	struct FPairing { const TCHAR* InType; const TCHAR* ThresholdType; };
	constexpr FPairing Pairings[] =
	{
		{ TEXT("Float"), TEXT("Float") },
		{ TEXT("Int32"), TEXT("Int32") },
		{ TEXT("Audio"), TEXT("Float") },
	};

	for (const FPairing& Pairing : Pairings)
	{
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration;
		FMetasoundFrontendClass Class;
		if (!TestTrue(TEXT("Trigger On Threshold offers a configuration"), TryGetRegistered(Configuration, Class)))
		{
			return false;
		}

		const FMetasoundFrontendNode Node = MakeCurrentNode(Configuration, Class);

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const bool bRetyped = Configuration.GetMutable().TrySetVertexDataType(Class, Node, "In", EVertexDirection::Input,
			FName(Pairing.InType));
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		if (!TestTrue(FString::Printf(TEXT("Retypes to accept %s"), Pairing.InType), bRetyped))
		{
			continue;
		}

		const TInstancedStruct<FMetasoundFrontendClassInterface> Presented = Configuration.Get().OverrideDefaultInterface(Class);
		if (!TestTrue(FString::Printf(TEXT("%s presents an interface"), Pairing.InType), Presented.IsValid()))
		{
			continue;
		}

		const FMetasoundFrontendClassInterface& Interface = Presented.Get();
		TestEqual(FString::Printf(TEXT("%s In type"), Pairing.InType), FindInputType(Interface, "In"), FName(Pairing.InType));
		TestEqual(FString::Printf(TEXT("%s Threshold type"), Pairing.InType), FindInputType(Interface, "Threshold"), FName(Pairing.ThresholdType));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundTriggerOnThresholdRefusesUnsupportedInputTest,
	"Audio.Metasound.Nodes.TriggerOnThreshold.RefusesUnsupportedInputDataType",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundTriggerOnThresholdRefusesUnsupportedInputTest::RunTest(const FString&)
{
	using namespace Metasound;
	using namespace MetasoundTriggerOnThresholdConfigurationTestsPrivate;

	TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration;
	FMetasoundFrontendClass Class;
	if (!TestTrue(TEXT("Trigger On Threshold offers a configuration"), TryGetRegistered(Configuration, Class)))
	{
		return false;
	}

	const TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Original = Configuration;
	const FMetasoundFrontendNode Node = MakeCurrentNode(Configuration, Class);

	for (const FName DataType : { FName("Bool"), FName("Trigger"), FName() })
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const bool bRetyped = Configuration.GetMutable().TrySetVertexDataType(Class, Node, "In", EVertexDirection::Input, DataType);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		TestFalse(FString::Printf(TEXT("Refuses '%s'"), *DataType.ToString()), bRetyped);
	}

	TestTrue(TEXT("A refused retype leaves the configuration unchanged"), Configuration == Original);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
