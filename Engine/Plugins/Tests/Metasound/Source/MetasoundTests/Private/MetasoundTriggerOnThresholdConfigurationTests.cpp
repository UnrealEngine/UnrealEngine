// Copyright Epic Games, Inc. All Rights Reserved.

#include "Algo/Find.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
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
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMetasoundTriggerOnThresholdRetypesFromInputTest,
	"Audio.Metasound.Nodes.TriggerOnThreshold.RetypesFromInputDataType",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMetasoundTriggerOnThresholdRetypesFromInputTest::RunTest(const FString&)
{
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
		FMetasoundFrontendClassInterface Interface;

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const bool bRetyped = FMetaSoundFrontendDocumentBuilder::TryGetClassInterfaceWithConcreteInputType(GetNodeKey(), Pairing.InType, Interface);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		if (!TestTrue(FString::Printf(TEXT("Retypes to accept %s"), Pairing.InType), bRetyped))
		{
			continue;
		}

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
	using namespace Metasound::Frontend;
	using namespace MetasoundTriggerOnThresholdConfigurationTestsPrivate;

	TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = INodeClassRegistry::GetChecked().CreateFrontendNodeConfiguration(GetNodeKey());
	if (!TestTrue(TEXT("Trigger On Threshold offers a configuration"), Configuration.IsValid()))
	{
		return false;
	}

	const TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Original = Configuration;

	for (const FName DataType : { FName("Bool"), FName("Trigger"), FName() })
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const bool bRetyped = Configuration.GetMutable().TrySetConcreteInputDataType(DataType);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		TestFalse(FString::Printf(TEXT("Refuses '%s'"), *DataType.ToString()), bRetyped);
	}

	TestTrue(TEXT("A refused retype leaves the configuration unchanged"), Configuration == Original);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
