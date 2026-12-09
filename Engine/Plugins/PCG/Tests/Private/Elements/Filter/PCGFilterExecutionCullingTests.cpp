// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// =============================================================================
// PCG Filter Execution Culling Tests
//
// Tests the optional dynamic output culling (bDisableEmptyOutputs) shared by every
// filter node derived from UPCGFilterDataBaseSettings:
//  - UPCGFilterByTagSettings        (Private/Elements/PCGFilterByTag.cpp)
//  - UPCGFilterByAttributeSettings  (Private/Elements/PCGFilterByAttribute.cpp)
//  - UPCGFilterByIndexSettings      (Private/Elements/PCGFilterByIndex.cpp)
//  - UPCGFilterByTypeSettings       (Private/Elements/PCGFilterByType.cpp)
//
// Each test builds an Injector -> Filter -> {InFilter exec node, OutFilter exec node} -> Output
// graph and asserts how many data each downstream exec node received (-1 means the node was culled
// and never executed). When bDisableEmptyOutputs is set, an output pin that receives no data is
// deactivated and its downstream subgraph is culled; otherwise the downstream node runs empty.
//
// Test summary:
//
// PCG::FilterExecutionCulling::Tags       - UPCGFilterByTagSettings, routed via SelectedTags / Operation.
// PCG::FilterExecutionCulling::Attribute  - UPCGFilterByAttributeSettings, routed via FilterByExistence attribute presence.
// PCG::FilterExecutionCulling::Index      - UPCGFilterByIndexSettings, routed via SelectedIndices / bInvertFilter.
// PCG::FilterExecutionCulling::Type       - UPCGFilterByTypeSettings, routed via TargetType match (needs bShowOutsideFilter).
//
// Every test exercises the same matrix, each with culling off (nothing culled) and on:
//  - InFilter OK + OutFilter OK : both pins receive data    -> nothing culled even when enabled
//  - InFilter OK + Output Empty : only the InFilter pin fed  -> OutFilter culled when enabled
//  - OutFilter OK + Input Empty : only the OutFilter pin fed -> InFilter culled when enabled
//  - Both Empty                 : no input data at all       -> both pins culled when enabled
// =============================================================================

#include "PCGTestsCommon.h"

#include "Elements/PCGFilterByAttribute.h"
#include "Elements/PCGFilterByIndex.h"
#include "Elements/PCGFilterByTag.h"
#include "Elements/PCGFilterByType.h"

#include <catch2/catch_test_macros.hpp>

#include "PCGGraph.h"
#include "PCGParamData.h"
#include "PCGSubgraph.h"
#include "TestHarness.h"
#include "Data/PCGPointArrayData.h"
#include "Metadata/PCGMetadata.h"

template <typename FilterSettingsClass>
class FPCGFilterExecutionCullingTest : public PCGTests::FPCGGraphExecutionTest
{
	const FString InFilterTag = TEXT("InFilter");
	const FString OutFilterTag = TEXT("OutFilter");
	
protected:
	void ExecuteAndValidate(const FPCGDataCollection& InputData, int32 ExpectedIn, int32 ExpectedOut, TFunctionRef<void(FilterSettingsClass*)> ConfigureFilterSettings)
	{
		UPCGGraph* Graph = NewObject<UPCGGraph>();
		
		// Create our injector node.
		PCGTests::UPCGInputForwardingSettings* Injector = nullptr;
		UPCGNode* InjectorNode = Graph->AddNodeOfType<PCGTests::UPCGInputForwardingSettings>(Injector);
		REQUIRE_NOT_EQUAL(Injector, nullptr);
		REQUIRE_NOT_EQUAL(InjectorNode, nullptr);
		
		Injector->InputData = InputData;
		
		// Create our filter and configure it
		FilterSettingsClass* FilterSettings = nullptr;
		UPCGNode* FilterNode = Graph->AddNodeOfType<FilterSettingsClass>(FilterSettings);
		REQUIRE_NOT_EQUAL(FilterSettings, nullptr);
		REQUIRE_NOT_EQUAL(FilterNode, nullptr);
		
		ConfigureFilterSettings(FilterSettings);
		
		// Create execution test nodes for both pins
		PCGTests::UPCGTestExecutionSettings* InFilterSettings = nullptr;
		PCGTests::UPCGTestExecutionSettings* OutFilterSettings = nullptr;
		UPCGNode* InFilterNode = Graph->AddNodeOfType<PCGTests::UPCGTestExecutionSettings>(InFilterSettings);
		UPCGNode* OutFilterNode = Graph->AddNodeOfType<PCGTests::UPCGTestExecutionSettings>(OutFilterSettings);
		
		REQUIRE_NOT_EQUAL(InFilterSettings, nullptr);
		REQUIRE_NOT_EQUAL(OutFilterSettings, nullptr);
		REQUIRE_NOT_EQUAL(InFilterNode, nullptr);
		REQUIRE_NOT_EQUAL(OutFilterNode, nullptr);
		
		InFilterSettings->TagToAppend = InFilterTag;
		OutFilterSettings->TagToAppend = OutFilterTag;
		
		// Finally connect the nodes
		Graph->AddEdge(InjectorNode, PCGPinConstants::DefaultOutputLabel, FilterNode, PCGPinConstants::DefaultInputLabel);
		Graph->AddEdge(FilterNode, PCGPinConstants::DefaultInFilterLabel, InFilterNode, PCGPinConstants::DefaultInputLabel);
		Graph->AddEdge(FilterNode, PCGPinConstants::DefaultOutFilterLabel, OutFilterNode, PCGPinConstants::DefaultInputLabel);
		Graph->AddEdge(InFilterNode, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
		Graph->AddEdge(OutFilterNode, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
		
		Execute(Graph);
		
		const FPCGDataCollection& OutputData = GetOutputData();
		
		const FPCGTaggedData* InTaggedData = OutputData.TaggedData.FindByPredicate([this](const FPCGTaggedData& Data) { return Data.Tags.Contains(InFilterTag); });
		const FPCGTaggedData* OutTaggedData = OutputData.TaggedData.FindByPredicate([this](const FPCGTaggedData& Data) { return Data.Tags.Contains(OutFilterTag); });
		
		if (InTaggedData)
		{
			CHECK_EQUAL(PCGTests::UPCGTestExecutionSettings::ExtractInputDataNumFromTags(*InTaggedData), ExpectedIn);
		}
		else
		{
			CHECK_EQUAL(ExpectedIn, -1);
		}
		
		if (OutTaggedData)
		{
			CHECK_EQUAL(PCGTests::UPCGTestExecutionSettings::ExtractInputDataNumFromTags(*OutTaggedData), ExpectedOut);
		}
		else
		{
			CHECK_EQUAL(ExpectedOut, -1);
		}
	}
};

// UPCGFilterByTagSettings: KeepTagged routes tagged data to InFilter; RemoveTagged flips it to OutFilter.
TEST_CASE_METHOD(FPCGFilterExecutionCullingTest<UPCGFilterByTagSettings>, "PCG::FilterExecutionCulling::Tags", "[PCG][FilterExecutionCulling]")
{
	static const FString Tag = TEXT("MyTag");
	
	FPCGDataCollection InputData;
	FPCGTaggedData& InputTaggedData = InputData.TaggedData.Emplace_GetRef();
	InputTaggedData.Data = NewObject<UPCGPointArrayData>();
	InputTaggedData.Pin = PCGPinConstants::DefaultOutputLabel;
	InputTaggedData.Tags.Add(Tag);
	
	SECTION("InFilter OK + OutFilter OK")
	{
		FPCGTaggedData& InputTaggedData2 = InputData.TaggedData.Emplace_GetRef();
		InputTaggedData2.Data = NewObject<UPCGPointArrayData>();
		InputTaggedData2.Pin = PCGPinConstants::DefaultOutputLabel;
		
		SECTION("NoCulling")
		{
			ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/1, [](UPCGFilterByTagSettings* Settings)
			{
				Settings->SelectedTags = Tag;
			});
		}
		
		SECTION("Culling")
		{
			ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/1, [](UPCGFilterByTagSettings* Settings)
			{
				Settings->SelectedTags = Tag;
				Settings->bDisableEmptyOutputs = true;
			});
		}
	}

	SECTION("InFilter OK + Output Empty No Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/0, [](UPCGFilterByTagSettings* Settings)
		{
			Settings->SelectedTags = Tag;
		});
	}
	
	SECTION("InFilter OK + Output Empty Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/-1, [](UPCGFilterByTagSettings* Settings)
		{
			Settings->SelectedTags = Tag;
			Settings->bDisableEmptyOutputs = true;
		});
	}
	
	SECTION("OutFilter OK + Input Empty No Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/0, /*ExpectedOut=*/1, [](UPCGFilterByTagSettings* Settings)
		{
			Settings->SelectedTags = Tag;
			Settings->Operation = EPCGFilterByTagOperation::RemoveTagged;
		});
	}
	
	SECTION("OutFilter OK + Input Empty Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/-1, /*ExpectedOut=*/1, [](UPCGFilterByTagSettings* Settings)
		{
			Settings->SelectedTags = Tag;
			Settings->Operation = EPCGFilterByTagOperation::RemoveTagged;
			Settings->bDisableEmptyOutputs = true;
		});
	}
	
	SECTION("Both Empty No Culling")
	{
		ExecuteAndValidate(FPCGDataCollection{}, /*ExpectedIn=*/0, /*ExpectedOut=*/0, [](UPCGFilterByTagSettings* Settings)
		{
			Settings->SelectedTags = Tag;
		});
	}
	
	SECTION("Both Empty Culling")
	{
		ExecuteAndValidate(FPCGDataCollection{}, /*ExpectedIn=*/-1, /*ExpectedOut=*/-1, [](UPCGFilterByTagSettings* Settings)
		{
			Settings->SelectedTags = Tag;
			Settings->bDisableEmptyOutputs = true;
		});
	}
}

// UPCGFilterByAttributeSettings: FilterByExistence (the default mode) routes data carrying the named attribute to InFilter, others to OutFilter.
TEST_CASE_METHOD(FPCGFilterExecutionCullingTest<UPCGFilterByAttributeSettings>, "PCG::FilterExecutionCulling::Attribute", "[PCG][FilterExecutionCulling]")
{
	static const FName Attribute = TEXT("MyAttribute");

	FPCGDataCollection InputData;
	FPCGTaggedData& InputTaggedData = InputData.TaggedData.Emplace_GetRef();
	UPCGPointArrayData* PointData = NewObject<UPCGPointArrayData>();
	PointData->MutableMetadata()->CreateAttribute<float>(Attribute, 0.0f, /*bAllowsInterpolation=*/true, /*bOverrideParent=*/false);
	InputTaggedData.Data = PointData;
	InputTaggedData.Pin = PCGPinConstants::DefaultOutputLabel;

	SECTION("InFilter OK + OutFilter OK")
	{
		// Second data has no attribute, so it lands on the OutFilter pin.
		FPCGTaggedData& InputTaggedData2 = InputData.TaggedData.Emplace_GetRef();
		InputTaggedData2.Data = NewObject<UPCGPointArrayData>();
		InputTaggedData2.Pin = PCGPinConstants::DefaultOutputLabel;

		SECTION("NoCulling")
		{
			ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/1, [](UPCGFilterByAttributeSettings* Settings)
			{
				Settings->Attribute = Attribute;
			});
		}

		SECTION("Culling")
		{
			ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/1, [](UPCGFilterByAttributeSettings* Settings)
			{
				Settings->Attribute = Attribute;
				Settings->bDisableEmptyOutputs = true;
			});
		}
	}

	SECTION("InFilter OK + Output Empty No Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/0, [](UPCGFilterByAttributeSettings* Settings)
		{
			Settings->Attribute = Attribute;
		});
	}

	SECTION("InFilter OK + Output Empty Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/-1, [](UPCGFilterByAttributeSettings* Settings)
		{
			Settings->Attribute = Attribute;
			Settings->bDisableEmptyOutputs = true;
		});
	}

	SECTION("OutFilter OK + Input Empty No Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/0, /*ExpectedOut=*/1, [](UPCGFilterByAttributeSettings* Settings)
		{
			Settings->Attribute = TEXT("MissingAttribute");
		});
	}

	SECTION("OutFilter OK + Input Empty Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/-1, /*ExpectedOut=*/1, [](UPCGFilterByAttributeSettings* Settings)
		{
			Settings->Attribute = TEXT("MissingAttribute");
			Settings->bDisableEmptyOutputs = true;
		});
	}

	SECTION("Both Empty No Culling")
	{
		ExecuteAndValidate(FPCGDataCollection{}, /*ExpectedIn=*/0, /*ExpectedOut=*/0, [](UPCGFilterByAttributeSettings* Settings)
		{
			Settings->Attribute = Attribute;
		});
	}

	SECTION("Both Empty Culling")
	{
		ExecuteAndValidate(FPCGDataCollection{}, /*ExpectedIn=*/-1, /*ExpectedOut=*/-1, [](UPCGFilterByAttributeSettings* Settings)
		{
			Settings->Attribute = Attribute;
			Settings->bDisableEmptyOutputs = true;
		});
	}
}

// UPCGFilterByIndexSettings: SelectedIndices "0" keeps the first data on InFilter; bInvertFilter flips it to OutFilter.
TEST_CASE_METHOD(FPCGFilterExecutionCullingTest<UPCGFilterByIndexSettings>, "PCG::FilterExecutionCulling::Index", "[PCG][FilterExecutionCulling]")
{
	FPCGDataCollection InputData;
	FPCGTaggedData& InputTaggedData = InputData.TaggedData.Emplace_GetRef();
	InputTaggedData.Data = NewObject<UPCGPointArrayData>();
	InputTaggedData.Pin = PCGPinConstants::DefaultOutputLabel;

	SECTION("InFilter OK + OutFilter OK")
	{
		// Second data sits at index 1, which is excluded and therefore lands on the OutFilter pin.
		FPCGTaggedData& InputTaggedData2 = InputData.TaggedData.Emplace_GetRef();
		InputTaggedData2.Data = NewObject<UPCGPointArrayData>();
		InputTaggedData2.Pin = PCGPinConstants::DefaultOutputLabel;

		SECTION("NoCulling")
		{
			ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/1, [](UPCGFilterByIndexSettings* Settings)
			{
				Settings->SelectedIndices = TEXT("0");
			});
		}

		SECTION("Culling")
		{
			ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/1, [](UPCGFilterByIndexSettings* Settings)
			{
				Settings->SelectedIndices = TEXT("0");
				Settings->bDisableEmptyOutputs = true;
			});
		}
	}

	SECTION("InFilter OK + Output Empty No Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/0, [](UPCGFilterByIndexSettings* Settings)
		{
			Settings->SelectedIndices = TEXT("0");
		});
	}

	SECTION("InFilter OK + Output Empty Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/-1, [](UPCGFilterByIndexSettings* Settings)
		{
			Settings->SelectedIndices = TEXT("0");
			Settings->bDisableEmptyOutputs = true;
		});
	}

	SECTION("OutFilter OK + Input Empty No Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/0, /*ExpectedOut=*/1, [](UPCGFilterByIndexSettings* Settings)
		{
			Settings->SelectedIndices = TEXT("0");
			Settings->bInvertFilter = true;
		});
	}

	SECTION("OutFilter OK + Input Empty Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/-1, /*ExpectedOut=*/1, [](UPCGFilterByIndexSettings* Settings)
		{
			Settings->SelectedIndices = TEXT("0");
			Settings->bInvertFilter = true;
			Settings->bDisableEmptyOutputs = true;
		});
	}

	SECTION("Both Empty No Culling")
	{
		ExecuteAndValidate(FPCGDataCollection{}, /*ExpectedIn=*/0, /*ExpectedOut=*/0, [](UPCGFilterByIndexSettings* Settings)
		{
			Settings->SelectedIndices = TEXT("0");
		});
	}

	SECTION("Both Empty Culling")
	{
		ExecuteAndValidate(FPCGDataCollection{}, /*ExpectedIn=*/-1, /*ExpectedOut=*/-1, [](UPCGFilterByIndexSettings* Settings)
		{
			Settings->SelectedIndices = TEXT("0");
			Settings->bDisableEmptyOutputs = true;
		});
	}
}

// UPCGFilterByTypeSettings: a Point input matches TargetType=Point (InFilter) and mismatches TargetType=Param (OutFilter).
// bShowOutsideFilter must be enabled, otherwise the OutFilter pin does not exist and cannot be wired up.
TEST_CASE_METHOD(FPCGFilterExecutionCullingTest<UPCGFilterByTypeSettings>, "PCG::FilterExecutionCulling::Type", "[PCG][FilterExecutionCulling]")
{
	FPCGDataCollection InputData;
	FPCGTaggedData& InputTaggedData = InputData.TaggedData.Emplace_GetRef();
	InputTaggedData.Data = NewObject<UPCGPointArrayData>();
	InputTaggedData.Pin = PCGPinConstants::DefaultOutputLabel;

	SECTION("InFilter OK + OutFilter OK")
	{
		// Param data mismatches TargetType=Point, so it lands on the OutFilter pin.
		FPCGTaggedData& InputTaggedData2 = InputData.TaggedData.Emplace_GetRef();
		InputTaggedData2.Data = NewObject<UPCGParamData>();
		InputTaggedData2.Pin = PCGPinConstants::DefaultOutputLabel;

		SECTION("NoCulling")
		{
			ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/1, [](UPCGFilterByTypeSettings* Settings)
			{
				Settings->TargetType = EPCGDataType::Point;
				Settings->bShowOutsideFilter = true;
			});
		}

		SECTION("Culling")
		{
			ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/1, [](UPCGFilterByTypeSettings* Settings)
			{
				Settings->TargetType = EPCGDataType::Point;
				Settings->bShowOutsideFilter = true;
				Settings->bDisableEmptyOutputs = true;
			});
		}
	}

	SECTION("InFilter OK + Output Empty No Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/0, [](UPCGFilterByTypeSettings* Settings)
		{
			Settings->TargetType = EPCGDataType::Point;
			Settings->bShowOutsideFilter = true;
		});
	}

	SECTION("InFilter OK + Output Empty Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/1, /*ExpectedOut=*/-1, [](UPCGFilterByTypeSettings* Settings)
		{
			Settings->TargetType = EPCGDataType::Point;
			Settings->bShowOutsideFilter = true;
			Settings->bDisableEmptyOutputs = true;
		});
	}

	SECTION("OutFilter OK + Input Empty No Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/0, /*ExpectedOut=*/1, [](UPCGFilterByTypeSettings* Settings)
		{
			Settings->TargetType = EPCGDataType::Param;
			Settings->bShowOutsideFilter = true;
		});
	}

	SECTION("OutFilter OK + Input Empty Culling")
	{
		ExecuteAndValidate(InputData, /*ExpectedIn=*/-1, /*ExpectedOut=*/1, [](UPCGFilterByTypeSettings* Settings)
		{
			Settings->TargetType = EPCGDataType::Param;
			Settings->bShowOutsideFilter = true;
			Settings->bDisableEmptyOutputs = true;
		});
	}

	SECTION("Both Empty No Culling")
	{
		ExecuteAndValidate(FPCGDataCollection{}, /*ExpectedIn=*/0, /*ExpectedOut=*/0, [](UPCGFilterByTypeSettings* Settings)
		{
			Settings->TargetType = EPCGDataType::Point;
			Settings->bShowOutsideFilter = true;
		});
	}

	SECTION("Both Empty Culling")
	{
		ExecuteAndValidate(FPCGDataCollection{}, /*ExpectedIn=*/-1, /*ExpectedOut=*/-1, [](UPCGFilterByTypeSettings* Settings)
		{
			Settings->TargetType = EPCGDataType::Point;
			Settings->bShowOutsideFilter = true;
			Settings->bDisableEmptyOutputs = true;
		});
	}
}
