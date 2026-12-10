// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundGenerator.h"
#include "MetasoundStandardNodesNames.h"
#include "Misc/AutomationTest.h"
#include "NodeTestGraphBuilder.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/Function.h"
#include "TypeFamily/ChannelTypeFamily.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

// Graph-building helpers for tests of the CAT nodes, which ship in MetasoundExperimental.
namespace Metasound::Test::CatNodeTest
{
	inline const FNodeClassName SineAudio { StandardNodes::Namespace, TEXT("Sine"), StandardNodes::AudioVariant };
	inline const FNodeClassName PointSource { TEXT("Experimental"), TEXT("CatPointSource"), NAME_None };
	inline const FNodeClassName CatCast { TEXT("Experimental"), TEXT("CatCastingOperator"), NAME_None };
	inline const FNodeClassName CatBreak { TEXT("Experimental"), TEXT("CatBreakOperator"), NAME_None };
	// The experimental node configs are private to their module, hence reflection.
	inline bool ConfigureNode(FAutomationTestBase& InTest, const Frontend::FNodeHandle& InNode, TFunctionRef<bool(const UScriptStruct&, void*)> InEdit)
	{
		using namespace Frontend;

		const FNodeClassRegistryKey Key { InNode->GetClassMetadata() };
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Config = INodeClassRegistry::Get()->CreateFrontendNodeConfiguration(Key);
		if (!Config.IsValid() || !InEdit(*Config.GetScriptStruct(), Config.GetMutableMemory()))
		{
			InTest.AddError(FString::Printf(TEXT("Could not configure %s."), *Key.ToString()));
			return false;
		}
		InNode->SetNodeConfiguration(MoveTemp(Config));
		return true;
	}

	inline bool SetName(const UScriptStruct& InStruct, void* InMemory, const TCHAR* InProperty, const FName InValue)
	{
		const FNameProperty* Property = FindFProperty<FNameProperty>(&InStruct, InProperty);
		if (Property)
		{
			Property->SetPropertyValue_InContainer(InMemory, InValue);
		}
		return Property != nullptr;
	}

	inline bool SetInt(const UScriptStruct& InStruct, void* InMemory, const TCHAR* InProperty, const int32 InValue)
	{
		const FIntProperty* Property = FindFProperty<FIntProperty>(&InStruct, InProperty);
		if (Property)
		{
			Property->SetPropertyValue_InContainer(InMemory, InValue);
		}
		return Property != nullptr;
	}

	inline bool SetEnum(const UScriptStruct& InStruct, void* InMemory, const TCHAR* InProperty, const TCHAR* InValueName)
	{
		const FEnumProperty* Property = FindFProperty<FEnumProperty>(&InStruct, InProperty);
		if (!Property)
		{
			return false;
		}
		const int64 Value = Property->GetEnum()->GetValueByNameString(InValueName);
		if (Value == INDEX_NONE)
		{
			return false;
		}
		Property->GetUnderlyingProperty()->SetIntPropertyValue(Property->ContainerPtrToValuePtr<void>(InMemory), Value);
		return true;
	}

	inline bool SetFloatInput(const Frontend::FNodeHandle& InNode, const FName InInput, const float InValue)
	{
		FMetasoundFrontendLiteral Literal;
		Literal.Set(InValue);
		const Frontend::FInputHandle Input = InNode->GetInputWithVertexName(InInput);
		if (!Input->IsValid())
		{
			return false;
		}
		Input->SetLiteral(Literal);
		return true;
	}

	// Point Source at a direction, configured for a format and method. Configured before connecting, since the format
	// decides the output pin's type.
	inline Frontend::FNodeHandle AddPointSource(FAutomationTestBase& InTest, const FNodeTestGraphBuilder& InBuilder, const FName InFormat, const float InAzimuth, const float InElevation, const int32 InAmbisonicOrder = 3)
	{
		const Frontend::FNodeHandle Node = InBuilder.AddNode(PointSource, 1);
		const bool bConfigured = Node->IsValid() && ConfigureNode(InTest, Node, [InFormat, InAmbisonicOrder](const UScriptStruct& InStruct, void* InMemory)
			{
				return SetName(InStruct, InMemory, TEXT("ToType"), InFormat)
					&& SetEnum(InStruct, InMemory, TEXT("Method"), TEXT("Ambisonic"))
					&& SetInt(InStruct, InMemory, TEXT("AmbisonicOrder"), InAmbisonicOrder);
			});
		if (!bConfigured || !SetFloatInput(Node, TEXT("Azimuth"), InAzimuth) || !SetFloatInput(Node, TEXT("Elevation"), InElevation))
		{
			InTest.AddError(TEXT("Could not set up Point Source."));
		}
		return Node;
	}

	// Break with one side-data output per channel, named Prefix + the pin name.
	inline bool AddBreakOutputs(FAutomationTestBase& InTest, FNodeTestGraphBuilder& InBuilder, const Frontend::FNodeHandle& InCatSource, const FName InFormat, const FString& InPrefix, TArray<FName>& OutOutputs)
	{
		const Audio::FChannelTypeFamily* Format = Audio::GetChannelRegistry().FindConcreteChannel(InFormat);
		const Frontend::FNodeHandle Break = InBuilder.AddNode(CatBreak, 1);
		if (!Format || !Break->IsValid()
			|| !ConfigureNode(InTest, Break, [InFormat](const UScriptStruct& InStruct, void* InMemory) { return SetName(InStruct, InMemory, TEXT("Format"), InFormat); })
			|| !FNodeTestGraphBuilder::ConnectNodes(InCatSource, TEXT("Output"), Break, TEXT("Input")))
		{
			InTest.AddError(FString::Printf(TEXT("Could not break %s."), *InFormat.ToString()));
			return false;
		}

		for (int32 Channel = 0; Channel < Format->NumChannels(); ++Channel)
		{
			const FName Pin = Format->GetChannelName(Channel)->Name;
			const FName Output(InPrefix + Pin.ToString());
			InBuilder.AddAndConnectDataReferenceOutput(Break, Pin, GetMetasoundDataTypeName<FAudioBuffer>(), Output, false);
			OutOutputs.Add(Output);
		}
		return true;
	}

	inline TArrayView<const float> ReadOutput(FMetasoundGenerator& InGenerator, const FName InOutput)
	{
		const TOptional<TDataReadReference<FAudioBuffer>> Buffer = InGenerator.GetOutputReadReference<FAudioBuffer>(InOutput);
		return Buffer.IsSet() ? (*Buffer)->GetView() : TArrayView<const float>();
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
