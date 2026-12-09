// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Tests/Compute/PCGGPUTestCommon.h"

#include "PCGCommon.h"
#include "PCGContext.h"
#include "PCGGraph.h"
#include "PCGParamData.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGDataDescription.h"
#include "Compute/PCGDataUploadAdaptor.h"
#include "Compute/Data/PCGProxyForGPUData.h"
#include "Compute/Elements/PCGCustomHLSL.h"
#include "Compute/Packing/PCGDataCollectionPacking.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGPointData.h"
#include "Elements/PCGCreateAttribute.h"
#include "Elements/PCGGather.h"
#include "Metadata/PCGMetadataAttributeTpl.h"

#include "RenderGraphResources.h"
#include "Misc/ScopeExit.h"

namespace PCGStringTableTests
{
	template<typename T>
	bool PopulateAttribute(FAutomationTestBase& Test, UPCGMetadata* Metadata, const TArray<FString>& Values, const FString& DefaultValue, bool bDefaultOnly, bool bOverwrite)
	{
		FPCGMetadataAttribute<T>* Attribute = Metadata->CreateAttribute<T>("Value", T(*DefaultValue), false, false);
		Test.TestNotNull(TEXT("String-like attribute created"), Attribute);
		if (Attribute == nullptr)
		{
			return false;
		}

		for (const FString& Value : Values)
		{
			const PCGMetadataEntryKey EntryKey = Metadata->AddEntry();
			if (bOverwrite)
			{
				Attribute->SetValue(EntryKey, T(TEXT("/Game/Unused.Unused")));
			}

			if (!bDefaultOnly)
			{
				Attribute->SetValue(EntryKey, T(*Value));
			}
		}

		return true;
	}
}

IMPLEMENT_CUSTOM_COMPLEX_AUTOMATION_TEST(FPCGStringTableValueKeysTest, FPCGTestBaseClass,
	"Plugins.PCG.Compute.StringTable.ValueKeys", PCGTestsCommon::TestFlags)

void FPCGStringTableValueKeysTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Type : { TEXT("String"), TEXT("SoftObjectPath"), TEXT("SoftClassPath"), TEXT("Name") })
	{
		for (const TCHAR* Case : { TEXT("Repeated"), TEXT("Unique"), TEXT("DefaultOnly"), TEXT("Empty"), TEXT("InheritedSubset"), TEXT("Overwritten") })
		{
			for (const TCHAR* Representation : { TEXT("Param"), TEXT("Point"), TEXT("PointArray") })
			{
				if (FCString::Strcmp(Case, TEXT("InheritedSubset")) == 0 && FCString::Strcmp(Representation, TEXT("Param")) == 0)
				{
					continue;
				}

				const FString Name = FString::Printf(TEXT("%s.%s.%s"), Type, Case, Representation);
				OutBeautifiedNames.Add(Name);
				OutTestCommands.Add(Name);
			}
		}
	}
}

bool FPCGStringTableValueKeysTest::RunTest(const FString& Parameters)
{
	TArray<FString> Parts;
	Parameters.ParseIntoArray(Parts, TEXT("."));
	if (Parts.Num() != 3)
	{
		AddError(TEXT("Expected type, case and representation"));
		return false;
	}

	const bool bInheritedSubset = Parts[1] == TEXT("InheritedSubset");
	const bool bDefaultOnly = Parts[1] == TEXT("DefaultOnly");
	const bool bOverwrite = Parts[1] == TEXT("Overwritten");
	const bool bUnique = Parts[1] == TEXT("Unique") || bInheritedSubset;
	const int32 EntryCount = Parts[1] == TEXT("Empty") ? 0 : (bInheritedSubset ? 2048 : (bUnique ? 128 : 1024));
	const FString DefaultValue(TEXT("/Game/Default.Default"));
	TArray<FString> Values;
	for (int32 Index = 0; Index < EntryCount; ++Index)
	{
		Values.Add(bDefaultOnly ? DefaultValue : (bUnique ? FString::Printf(TEXT("/Game/Value_%d.Value_%d"), Index, Index) :
			(Index % 17 == 0 ? FString() : (Index % 2 == 0 ? TEXT("/Game/Alpha.Alpha") : TEXT("/Game/Beta.Beta")))));
	}

	UPCGParamData* Parent = NewObject<UPCGParamData>();
	UPCGMetadata* Metadata = Parent->MutableMetadata();
	TestNotNull(TEXT("Parent metadata"), Metadata);
	if (Metadata == nullptr)
	{
		return false;
	}

	bool bPopulated = false;
	if (Parts[0] == TEXT("String"))
	{
		bPopulated = PCGStringTableTests::PopulateAttribute<FString>(*this, Metadata, Values, DefaultValue, bDefaultOnly, bOverwrite);
	}
	else if (Parts[0] == TEXT("SoftObjectPath"))
	{
		bPopulated = PCGStringTableTests::PopulateAttribute<FSoftObjectPath>(*this, Metadata, Values, DefaultValue, bDefaultOnly, bOverwrite);
	}
	else if (Parts[0] == TEXT("SoftClassPath"))
	{
		bPopulated = PCGStringTableTests::PopulateAttribute<FSoftClassPath>(*this, Metadata, Values, DefaultValue, bDefaultOnly, bOverwrite);
	}
	else if (Parts[0] == TEXT("Name"))
	{
		bPopulated = PCGStringTableTests::PopulateAttribute<FName>(*this, Metadata, Values, DefaultValue, bDefaultOnly, bOverwrite);
	}

	if (!bPopulated)
	{
		return false;
	}

	UPCGData* Input = Parent;
	TArray<FString> Expected = Values;
	if (Parts[2] != TEXT("Param"))
	{
		UPCGBasePointData* Points = Parts[2] == TEXT("Point") ? static_cast<UPCGBasePointData*>(NewObject<UPCGPointData>()) : NewObject<UPCGPointArrayData>();
		UPCGMetadata* ChildMetadata = Points->MutableMetadata();
		TestNotNull(TEXT("Child metadata"), ChildMetadata);
		if (ChildMetadata == nullptr)
		{
			return false;
		}

		// Filtering retains parent metadata even when only a few of its entries are referenced.
		ChildMetadata->Initialize(Metadata);
		const int32 PointCount = bInheritedSubset ? 16 : EntryCount;
		Points->SetNumPoints(PointCount);
		TPCGValueRange<int64> EntryKeys = Points->GetMetadataEntryValueRange();
		Expected.SetNum(PointCount);
		for (int32 Index = 0; Index < PointCount; ++Index)
		{
			const int32 ParentIndex = bInheritedSubset ? EntryCount - 1 - (Index % 2) : EntryCount - 1 - Index;
			EntryKeys[Index] = bDefaultOnly ? PCGInvalidEntryKey : ParentIndex;
			Expected[Index] = Values[ParentIndex];
		}

		Input = Points;
	}

	if (Parts[0] == TEXT("Name"))
	{
		for (FString& Value : Expected)
		{
			Value = FName(*Value).ToString();
		}
	}

	FPCGContext* Context = new FPCGContext;
	ON_SCOPE_EXIT { FPCGContext::Release(Context); };
	UPCGComputeGraph* Graph = NewObject<UPCGComputeGraph>();
	UPCGDataBinding* Binding = NewObject<UPCGDataBinding>();
	Binding->Initialize(Graph, Context);
	FPCGTaggedData& Tagged = Binding->GetInputDataCollectionMutable().TaggedData.Emplace_GetRef();
	Tagged.Data = Input;
	Tagged.Pin = PCGPinConstants::DefaultInputLabel;
	Binding->InitializeTables(Context);

	const TArray<FString>& StringTable = Binding->GetStringTable();
	if (!TestTrue(TEXT("String key zero remains the empty string"), !StringTable.IsEmpty() && StringTable[0].IsEmpty()))
	{
		return false;
	}

	TSharedPtr<FPCGDataCollectionDesc> CollectionDesc = FPCGDataCollectionDesc::MakeShared();
	FPCGDataDesc& Desc = CollectionDesc->GetDataDescriptionsMutable().Emplace_GetRef(Tagged, Binding);
	const FPCGKernelAttributeDesc* AttributeDesc = Desc.GetAttributeDescriptions().FindByPredicate([](const FPCGKernelAttributeDesc& Attribute)
	{
		return Attribute.GetAttributeKey().GetIdentifier().Name == FName("Value");
	});
	TestNotNull(TEXT("Description contains the string-like attribute"), AttributeDesc);
	if (AttributeDesc == nullptr)
	{
		return false;
	}

	TArray<uint32> Packed;
	PCGDataCollectionPackingHelpers::PackDataCollection(Binding->GetInputDataCollection(), CollectionDesc, Tagged.Pin, Binding, Packed);
	if (Expected.IsEmpty())
	{
		return TestEqual(TEXT("Empty data has zero elements"), Desc.ComputeTotalElementCount(), 0);
	}

	const int32 HeaderOffset = (PCGDataCollectionPackingConstants::DATA_COLLECTION_HEADER_SIZE_BYTES +
		PCGDataCollectionPackingConstants::DATA_HEADER_PREAMBLE_SIZE_BYTES + AttributeDesc->GetAttributeId() *
		PCGDataCollectionPackingConstants::ATTRIBUTE_HEADER_SIZE_BYTES + sizeof(uint32)) / sizeof(uint32);
	if (!TestTrue(TEXT("Packed attribute header is in bounds"), Packed.IsValidIndex(HeaderOffset)))
	{
		return false;
	}

	const uint32 Address = Packed[HeaderOffset] / sizeof(uint32);
	const int32 PackedCount = Desc.GetElementCountForAttribute(*AttributeDesc).X;
	if (!TestTrue(TEXT("Packed values are uniform or match the input element count"), PackedCount == 1 || PackedCount == Expected.Num()))
	{
		return false;
	}

	if (!TestTrue(TEXT("Packed attribute values are in bounds"), Address + PackedCount <= static_cast<uint32>(Packed.Num())))
	{
		return false;
	}

	for (int32 Index = 0; Index < Expected.Num(); ++Index)
	{
		const int32 StringKey = Packed[Address + (PackedCount == 1 ? 0 : Index)];
		if (!TestTrue(TEXT("Packed string key is valid"), StringTable.IsValidIndex(StringKey)))
		{
			return false;
		}

		TestEqual(TEXT("Packed key resolves to the original entry value"), StringTable[StringKey], Expected[Index]);
		TestTrue(TEXT("Description includes every referenced string key"), AttributeDesc->GetUniqueStringKeys().Contains(StringKey));
	}

	// Descriptions are conservative candidate sets, not a claim that every stored value is used.
	if (bInheritedSubset)
	{
		TSet<FString> UsedValues;
		UsedValues.Append(Expected);
		AddInfo(FString::Printf(TEXT("%d input points, %d used strings, %d candidate strings"), Expected.Num(), UsedValues.Num(), AttributeDesc->GetUniqueStringKeys().Num()));
	}

	return true;
}

/**
 * GPU test: FName attribute passes through an AttributeSetProcessor unchanged.
 *
 *   CreateAttributeSet (NameAttr=FName("TestName")) -> CustomHLSL (read NameAttr, write NameAttr) -> Gather
 *
 * FName uses CompressData=false (UsesValueKeys()=false), so AddInputDataStringsToTable takes the
 * slow path (iterates all N entries via ApplyOnAccessor). Verifies the FName survives the roundtrip.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStringTableFNamePassthroughTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StringTable.FNamePassthrough",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStringTableFNamePassthroughTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	// CreateAttributeSet: one element with Name attribute "NameAttr" = FName("TestName").
	UPCGCreateAttributeSetSettings* CreateAttrSettings = nullptr;
	UPCGNode* CreateAttrNode = Runner.Graph->AddNodeOfType<UPCGCreateAttributeSetSettings>(CreateAttrSettings);
	CreateAttrSettings->AttributeTypes.Type = EPCGMetadataTypes::Name;
	CreateAttrSettings->AttributeTypes.NameValue = FName(TEXT("TestName"));
	CreateAttrSettings->OutputTarget.SetAttributeName(FName(TEXT("NameAttr")));

	// CustomHLSL AttributeSetProcessor: read NameAttr and write it back unchanged.
	// FName is represented by the 'GetName'/'SetName' HLSL intrinsics (int key into the string table).
	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	HLSLSettings->SetKernelType(EPCGKernelType::AttributeSetProcessor);
	HLSLSettings->SetSourceText(
		TEXT("int NameVal = In_GetName(In_DataIndex, ElementIndex, 'NameAttr');\n")
		TEXT("Out_SetName(Out_DataIndex, ElementIndex, 'NameAttr', NameVal);\n")
	);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(CreateAttrNode, PCGPinConstants::DefaultOutputLabel, HLSLNode,   PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode,       PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGParamData* OutParams = Cast<UPCGParamData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is attribute set data"), OutParams))
		{
			return false;
		}

		const UPCGMetadata* Metadata = OutParams->ConstMetadata();
		if (!TestNotNull(TEXT("Output has metadata"), Metadata))
		{
			return false;
		}

		const FPCGMetadataAttribute<FName>* NameAttr = Metadata->GetConstTypedAttribute<FName>(FName(TEXT("NameAttr")));
		if (!TestNotNull(TEXT("Output has 'NameAttr' Name attribute"), NameAttr))
		{
			return false;
		}

		const FName ActualValue = NameAttr->GetValueFromItemKey(0);
		return TestEqual(
			*FString::Printf(TEXT("'NameAttr' passed through (expected 'TestName', got '%s')"), *ActualValue.ToString()),
			ActualValue, FName(TEXT("TestName")));
	});
}

/**
 * GPU test: FString attribute passes through two chained AttributeSetProcessor nodes unchanged.
 *
 *   CreateAttributeSet (StringAttr="ChainedValue") -> CustomHLSL1 (passthrough) -> CustomHLSL2 (passthrough) -> Gather
 *
 * When GPU proxy data from kernel 1 feeds kernel 2, SourceBufferToGraphStringKey must remap string
 * keys correctly. Verifies the string survives both hops.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStringTableChainedGPUKernelsTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StringTable.ChainedGPUKernelsStringPassthrough",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStringTableChainedGPUKernelsTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	// CreateAttributeSet: "ChainedValue" on StringAttr.
	UPCGCreateAttributeSetSettings* CreateAttrSettings = nullptr;
	UPCGNode* CreateAttrNode = Runner.Graph->AddNodeOfType<UPCGCreateAttributeSetSettings>(CreateAttrSettings);
	CreateAttrSettings->AttributeTypes.Type = EPCGMetadataTypes::String;
	CreateAttrSettings->AttributeTypes.StringValue = TEXT("ChainedValue");
	CreateAttrSettings->OutputTarget.SetAttributeName(FName(TEXT("StringAttr")));

	// First HLSL node: passthrough StringAttr.
	UPCGCustomHLSLSettings* HLSLSettings1 = nullptr;
	UPCGNode* HLSLNode1 = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings1);
	HLSLSettings1->SetKernelType(EPCGKernelType::AttributeSetProcessor);
	HLSLSettings1->SetSourceText(
		TEXT("int k = In_GetStringKey(In_DataIndex, ElementIndex, 'StringAttr');\n")
		TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'StringAttr', k);\n")
	);

	// Second HLSL node: passthrough StringAttr again.
	UPCGCustomHLSLSettings* HLSLSettings2 = nullptr;
	UPCGNode* HLSLNode2 = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings2);
	HLSLSettings2->SetKernelType(EPCGKernelType::AttributeSetProcessor);
	HLSLSettings2->SetSourceText(
		TEXT("int k = In_GetStringKey(In_DataIndex, ElementIndex, 'StringAttr');\n")
		TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'StringAttr', k);\n")
	);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(CreateAttrNode, PCGPinConstants::DefaultOutputLabel, HLSLNode1,  PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode1,      PCGPinConstants::DefaultOutputLabel, HLSLNode2,  PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode2,      PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGParamData* OutParams = Cast<UPCGParamData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is attribute set data"), OutParams))
		{
			return false;
		}

		const UPCGMetadata* Metadata = OutParams->ConstMetadata();
		if (!TestNotNull(TEXT("Output has metadata"), Metadata))
		{
			return false;
		}

		const FPCGMetadataAttribute<FString>* StringAttr = Metadata->GetConstTypedAttribute<FString>(FName(TEXT("StringAttr")));
		if (!TestNotNull(TEXT("Output has 'StringAttr' string attribute"), StringAttr))
		{
			return false;
		}

		const FString ActualValue = StringAttr->GetValueFromItemKey(0);
		return TestEqual(
			*FString::Printf(TEXT("'StringAttr' survived two HLSL hops (expected 'ChainedValue', got '%s')"), *ActualValue),
			ActualValue, FString(TEXT("ChainedValue")));
	});
}

/**
 * GPU test: Two distinct FString attributes on the same attribute set both survive the GPU roundtrip.
 *
 *   CreateAttributeSet(AttrA="Foo") -> AddAttribute(AttrB="Bar") -> CustomHLSL (passthrough both) -> Gather
 *
 * Tests that multiple string attributes from the same data item all land in the string table and their
 * keys round-trip independently.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStringTableMultipleStringAttributesTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StringTable.MultipleStringAttributesPassthrough",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStringTableMultipleStringAttributesTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	// CreateAttributeSet: AttrA = "Foo".
	UPCGCreateAttributeSetSettings* CreateAttrSettings = nullptr;
	UPCGNode* CreateAttrNode = Runner.Graph->AddNodeOfType<UPCGCreateAttributeSetSettings>(CreateAttrSettings);
	CreateAttrSettings->AttributeTypes.Type = EPCGMetadataTypes::String;
	CreateAttrSettings->AttributeTypes.StringValue = TEXT("Foo");
	CreateAttrSettings->OutputTarget.SetAttributeName(FName(TEXT("AttrA")));

	// AddAttribute: add AttrB = "Bar" to the same param data (constant, no source pin wired).
	UPCGAddAttributeSettings* AddAttrSettings = nullptr;
	UPCGNode* AddAttrNode = Runner.Graph->AddNodeOfType<UPCGAddAttributeSettings>(AddAttrSettings);
	AddAttrSettings->AttributeTypes.Type = EPCGMetadataTypes::String;
	AddAttrSettings->AttributeTypes.StringValue = TEXT("Bar");
	AddAttrSettings->OutputTarget.SetAttributeName(FName(TEXT("AttrB")));

	// CustomHLSL AttributeSetProcessor: passthrough both string attributes.
	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	HLSLSettings->SetKernelType(EPCGKernelType::AttributeSetProcessor);
	HLSLSettings->SetSourceText(
		TEXT("int ka = In_GetStringKey(In_DataIndex, ElementIndex, 'AttrA');\n")
		TEXT("int kb = In_GetStringKey(In_DataIndex, ElementIndex, 'AttrB');\n")
		TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'AttrA', ka);\n")
		TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'AttrB', kb);\n")
	);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* GatherNode = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);

	Runner.Graph->AddEdge(CreateAttrNode, PCGPinConstants::DefaultOutputLabel, AddAttrNode, PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(AddAttrNode,    PCGPinConstants::DefaultOutputLabel, HLSLNode,   PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode,       PCGPinConstants::DefaultOutputLabel, GatherNode, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	return PCGTestsCommon::ValidateSingleTaggedData(this, OutNodeData[0], [&](const FPCGTaggedData& TaggedData)
	{
		const UPCGParamData* OutParams = Cast<UPCGParamData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Readback data is attribute set data"), OutParams))
		{
			return false;
		}

		const UPCGMetadata* Metadata = OutParams->ConstMetadata();
		if (!TestNotNull(TEXT("Output has metadata"), Metadata))
		{
			return false;
		}

		const FPCGMetadataAttribute<FString>* AttrA = Metadata->GetConstTypedAttribute<FString>(FName(TEXT("AttrA")));
		if (!TestNotNull(TEXT("Output has 'AttrA' string attribute"), AttrA))
		{
			return false;
		}

		const FPCGMetadataAttribute<FString>* AttrB = Metadata->GetConstTypedAttribute<FString>(FName(TEXT("AttrB")));
		if (!TestNotNull(TEXT("Output has 'AttrB' string attribute"), AttrB))
		{
			return false;
		}

		bool bTestPassed = true;
		const FString ActualA = AttrA->GetValueFromItemKey(0);
		bTestPassed &= TestEqual(
			*FString::Printf(TEXT("'AttrA' preserved (expected 'Foo', got '%s')"), *ActualA),
			ActualA, FString(TEXT("Foo")));

		const FString ActualB = AttrB->GetValueFromItemKey(0);
		bTestPassed &= TestEqual(
			*FString::Printf(TEXT("'AttrB' preserved (expected 'Bar', got '%s')"), *ActualB),
			ActualB, FString(TEXT("Bar")));

		return bTestPassed;
	});
}

/**
 * GPU test: Multiple distinct FString values all survive the GPU roundtrip.
 *
 *   CreateAttributeSet("Val_0") --\
 *   CreateAttributeSet("Val_1") --+
 *                                  Gather -> CustomHLSL (passthrough) -> Gather
 *   CreateAttributeSet("Val_2") --+
 *   CreateAttributeSet("Val_3") --/
 *
 * Tests string table growth with K==N (all unique values). Exercises AddUnique for several distinct keys
 * and verifies none are lost or corrupted.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStringTableManyUniqueStringsTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StringTable.ManyUniqueStrings",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStringTableManyUniqueStringsTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	constexpr int32 NumUniqueStrings = 4;

	// Create N attribute sets each with a unique "Val" string.
	UPCGGatherSettings* GatherSettings1 = nullptr;
	UPCGNode* GatherNode1 = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings1);

	for (int32 i = 0; i < NumUniqueStrings; ++i)
	{
		UPCGCreateAttributeSetSettings* CreateAttrSettings = nullptr;
		UPCGNode* CreateAttrNode = Runner.Graph->AddNodeOfType<UPCGCreateAttributeSetSettings>(CreateAttrSettings);
		CreateAttrSettings->AttributeTypes.Type = EPCGMetadataTypes::String;
		CreateAttrSettings->AttributeTypes.StringValue = FString::Printf(TEXT("Val_%d"), i);
		CreateAttrSettings->OutputTarget.SetAttributeName(FName(TEXT("Val")));

		Runner.Graph->AddEdge(CreateAttrNode, PCGPinConstants::DefaultOutputLabel, GatherNode1, PCGPinConstants::DefaultInputLabel);
	}

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	HLSLSettings->SetKernelType(EPCGKernelType::AttributeSetProcessor);
	HLSLSettings->SetSourceText(
		TEXT("int k = In_GetStringKey(In_DataIndex, ElementIndex, 'Val');\n")
		TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'Val', k);\n")
	);

	UPCGGatherSettings* GatherSettings2 = nullptr;
	UPCGNode* GatherNode2 = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings2);

	Runner.Graph->AddEdge(GatherNode1, PCGPinConstants::DefaultOutputLabel, HLSLNode,    PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode,    PCGPinConstants::DefaultOutputLabel, GatherNode2, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode2 } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	const FPCGDataCollection& OutputCollection = OutNodeData[0];
	if (!TestEqual(TEXT("Output has exactly 4 data items"), OutputCollection.TaggedData.Num(), NumUniqueStrings))
	{
		return false;
	}

	// Collect all output string values and verify all unique values are present.
	TArray<FString> FoundStrings;
	for (const FPCGTaggedData& TaggedData : OutputCollection.TaggedData)
	{
		const UPCGParamData* OutParams = Cast<UPCGParamData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Output item is param data"), OutParams))
		{
			return false;
		}

		const FPCGMetadataAttribute<FString>* ValAttr =
			OutParams->ConstMetadata()->GetConstTypedAttribute<FString>(FName(TEXT("Val")));
		if (!TestNotNull(TEXT("Output item has 'Val' attribute"), ValAttr))
		{
			return false;
		}

		FoundStrings.AddUnique(ValAttr->GetValueFromItemKey(0));
	}

	bool bTestPassed = TestEqual(TEXT("All 4 output strings are unique"), FoundStrings.Num(), NumUniqueStrings);
	for (int32 i = 0; i < NumUniqueStrings; ++i)
	{
		const FString Expected = FString::Printf(TEXT("Val_%d"), i);
		bTestPassed &= TestTrue(*FString::Printf(TEXT("'%s' is in output"), *Expected), FoundStrings.Contains(Expected));
	}
	return bTestPassed;
}

/**
 * GPU test: Duplicate string values are deduplicated in the string table and all entries round-trip correctly.
 *
 *   CreateAttributeSet("Alpha") --\
 *   CreateAttributeSet("Alpha") --+
 *                                  Gather -> CustomHLSL (passthrough) -> Gather
 *   CreateAttributeSet("Beta")  --+
 *   CreateAttributeSet("Beta")  --/
 *
 * Tests the K<<N scenario: 4 data items map to K=2 unique string values. Exercises StringTable.AddUnique
 * deduplication and verifies every item reads back the correct value.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FPCGStringTableDuplicateStringCompressionTest,
	FPCGTestBaseClass,
	"Plugins.PCG.Compute.StringTable.DuplicateStringCompression",
	PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStringTableDuplicateStringCompressionTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;

	// 4 attribute sets: 2 x "Alpha", 2 x "Beta".
	const TArray<FString> InputValues = { TEXT("Alpha"), TEXT("Alpha"), TEXT("Beta"), TEXT("Beta") };

	UPCGGatherSettings* GatherSettings1 = nullptr;
	UPCGNode* GatherNode1 = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings1);

	for (const FString& Value : InputValues)
	{
		UPCGCreateAttributeSetSettings* CreateAttrSettings = nullptr;
		UPCGNode* CreateAttrNode = Runner.Graph->AddNodeOfType<UPCGCreateAttributeSetSettings>(CreateAttrSettings);
		CreateAttrSettings->AttributeTypes.Type = EPCGMetadataTypes::String;
		CreateAttrSettings->AttributeTypes.StringValue = Value;
		CreateAttrSettings->OutputTarget.SetAttributeName(FName(TEXT("Category")));

		Runner.Graph->AddEdge(CreateAttrNode, PCGPinConstants::DefaultOutputLabel, GatherNode1, PCGPinConstants::DefaultInputLabel);
	}

	UPCGCustomHLSLSettings* HLSLSettings = nullptr;
	UPCGNode* HLSLNode = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(HLSLSettings);
	HLSLSettings->SetKernelType(EPCGKernelType::AttributeSetProcessor);
	HLSLSettings->SetSourceText(
		TEXT("int k = In_GetStringKey(In_DataIndex, ElementIndex, 'Category');\n")
		TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'Category', k);\n")
	);

	UPCGGatherSettings* GatherSettings2 = nullptr;
	UPCGNode* GatherNode2 = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings2);

	Runner.Graph->AddEdge(GatherNode1, PCGPinConstants::DefaultOutputLabel, HLSLNode,    PCGPinConstants::DefaultInputLabel);
	Runner.Graph->AddEdge(HLSLNode,    PCGPinConstants::DefaultOutputLabel, GatherNode2, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> OutNodeData;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { GatherNode2 } }, /*OutNodeData=*/OutNodeData))
	{
		return false;
	}

	const FPCGDataCollection& OutputCollection = OutNodeData[0];
	if (!TestEqual(TEXT("Output has exactly 4 data items"), OutputCollection.TaggedData.Num(), 4))
	{
		return false;
	}

	// Count occurrences of each string in the output.
	int32 AlphaCount = 0;
	int32 BetaCount  = 0;
	for (const FPCGTaggedData& TaggedData : OutputCollection.TaggedData)
	{
		const UPCGParamData* OutParams = Cast<UPCGParamData>(TaggedData.Data);
		if (!TestNotNull(TEXT("Output item is param data"), OutParams))
		{
			return false;
		}

		const FPCGMetadataAttribute<FString>* CategoryAttr =
			OutParams->ConstMetadata()->GetConstTypedAttribute<FString>(FName(TEXT("Category")));
		if (!TestNotNull(TEXT("Output item has 'Category' attribute"), CategoryAttr))
		{
			return false;
		}

		const FString Value = CategoryAttr->GetValueFromItemKey(0);
		if (Value == TEXT("Alpha"))      { ++AlphaCount; }
		else if (Value == TEXT("Beta"))  { ++BetaCount;  }
		else
		{
			AddError(*FString::Printf(TEXT("Unexpected value '%s' in output"), *Value));
			return false;
		}
	}

	bool bTestPassed = TestEqual(TEXT("'Alpha' appears exactly 2 times"), AlphaCount, 2);
	bTestPassed     &= TestEqual(TEXT("'Beta' appears exactly 2 times"),  BetaCount,  2);
	return bTestPassed;
}

// Mesh spawners can emit -1 for an unselected mesh. Preserve that sentinel when a downstream kernel remaps string keys.
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGStringTableInvalidKeyTest, FPCGTestBaseClass,
	"Plugins.PCG.Compute.StringTable.InvalidKey", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStringTableInvalidKeyTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;
	UPCGNode* Unused = PCGTestsCommon::AddCreateAttributeSetNode(Runner.Graph, FName("Unused"), FString(TEXT("Beta")));
	UPCGAddAttributeSettings* CategorySettings = nullptr;
	UPCGNode* Category = Runner.Graph->AddNodeOfType<UPCGAddAttributeSettings>(CategorySettings);
	CategorySettings->AttributeTypes.Type = EPCGMetadataTypes::String;
	CategorySettings->AttributeTypes.StringValue = TEXT("Alpha");
	CategorySettings->OutputTarget.SetAttributeName(FName("Category"));
	Runner.Graph->AddEdge(Unused, PCGPinConstants::DefaultOutputLabel, Category, PCGPinConstants::DefaultInputLabel);

	UPCGCustomHLSLSettings* ProducerSettings = nullptr;
	UPCGNode* Producer = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(ProducerSettings);
	ProducerSettings->SetKernelType(EPCGKernelType::PointGenerator);
	ProducerSettings->NumElements = 3;
	ProducerSettings->InputPins.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::Param);
	ProducerSettings->SetSourceText(
		TEXT("int Key = In_GetStringKey(0, 0, 'Category');\n")
		TEXT("if (ElementIndex == 0) { Key = -1; }\n")
		TEXT("else if (ElementIndex == 1) { Key = 0; }\n")
		TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'Category', Key);\n")
		TEXT("Out_SetDensity(Out_DataIndex, ElementIndex, Key);\n"));
	Runner.Graph->AddEdge(Category, PCGPinConstants::DefaultOutputLabel, Producer, PCGPinConstants::DefaultInputLabel);

	// Gather separates the GPU graphs without unpacking the producer's buffer.
	UPCGGatherSettings* BoundarySettings = nullptr;
	UPCGNode* Boundary = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(BoundarySettings);
	Runner.Graph->AddEdge(Producer, PCGPinConstants::DefaultOutputLabel, Boundary, PCGPinConstants::DefaultInputLabel);

	UPCGCustomHLSLSettings* ConsumerSettings = nullptr;
	UPCGNode* Consumer = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(ConsumerSettings);
	ConsumerSettings->SetKernelType(EPCGKernelType::PointGenerator);
	ConsumerSettings->NumElements = 3;
	ConsumerSettings->InputPins.Emplace(FName("Other"), EPCGDataType::Param);
	ConsumerSettings->InputPins.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point);
	ConsumerSettings->SetSourceText(
		TEXT("int Key = In_GetStringKey(0, ElementIndex, 'Category');\n")
		TEXT("Out_SetSeed(Out_DataIndex, ElementIndex, Key);\n")
		TEXT("Out_SetDensity(Out_DataIndex, ElementIndex, In_GetDensity(0, ElementIndex));\n")
		// Capture the returned key as an integer; keep the string attribute valid for CPU readback.
		TEXT("if (ElementIndex == 0) { Key = 0; }\n")
		TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'Category', Key);\n"));
	Consumer->UpdateAfterSettingsChangeDuringCreation();

	// Import Alpha first so the producer's key 2 needs remapping to key 1.
	UPCGNode* Other = PCGTestsCommon::AddCreateAttributeSetNode(Runner.Graph, FName("OtherCategory"), FString(TEXT("Alpha")));
	Runner.Graph->AddEdge(Other, PCGPinConstants::DefaultOutputLabel, Consumer, FName("Other"));
	Runner.Graph->AddEdge(Boundary, PCGPinConstants::DefaultOutputLabel, Consumer, PCGPinConstants::DefaultInputLabel);

	UPCGGatherSettings* OutputSettings = nullptr;
	UPCGNode* Output = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(OutputSettings);
	Runner.Graph->AddEdge(Consumer, PCGPinConstants::DefaultOutputLabel, Output, PCGPinConstants::DefaultInputLabel);

	TArray<FPCGDataCollection> Results;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { Output } }, Results))
	{
		return false;
	}

	if (!TestEqual(TEXT("One output collection"), Results.Num(), 1)
		|| !TestEqual(TEXT("One output data item"), Results[0].TaggedData.Num(), 1))
	{
		return false;
	}

	const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Results[0].TaggedData[0].Data);
	TestNotNull(TEXT("Output point data"), Points);
	if (Points == nullptr)
	{
		return false;
	}

	if (!TestEqual(TEXT("All three keys produced output"), Points->GetNumPoints(), 3))
	{
		return false;
	}

	TestEqual(TEXT("Invalid key remains -1"), Points->GetSeed(0), -1);
	TestEqual(TEXT("Empty string key remains zero"), Points->GetSeed(1), 0);
	TestEqual(TEXT("Producer stores the valid string at key 2"), Points->GetDensity(2), 2.0f);
	TestEqual(TEXT("Consumer remaps the valid string to key 1"), Points->GetSeed(2), 1);
	return !HasAnyErrors();
}

// CPU-to-GPU data descriptions must populate UniqueStringKeys for FName attributes just as string-table collection does.
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGStringTableNameDescriptionTest, FPCGTestBaseClass,
	"Plugins.PCG.Compute.StringTable.NameDescription", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

bool FPCGStringTableNameDescriptionTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;
	UPCGNode* Category = PCGTestsCommon::AddCreateAttributeSetNode(Runner.Graph, FName("Category"), FName("Oak"));

	UPCGCustomHLSLSettings* Settings = nullptr;
	UPCGNode* Passthrough = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(Settings);
	Settings->SetKernelType(EPCGKernelType::AttributeSetProcessor);
	Settings->SetSourceText(TEXT("Out_SetName(Out_DataIndex, ElementIndex, 'Category', In_GetName(In_DataIndex, ElementIndex, 'Category'));"));
	Runner.Graph->AddEdge(Category, PCGPinConstants::DefaultOutputLabel, Passthrough, PCGPinConstants::DefaultInputLabel);

	UPCGGatherSettings* GatherSettings = nullptr;
	UPCGNode* Output = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(GatherSettings);
	Runner.Graph->AddEdge(Passthrough, PCGPinConstants::DefaultOutputLabel, Output, PCGPinConstants::DefaultInputLabel);

	// Inspect the GPU description before CPU readback can reconstruct metadata from the actual values.
	TArray<FPCGDataCollection> Results;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { Output }, .bReadbackGPUData = false }, Results))
	{
		return false;
	}

	if (!TestEqual(TEXT("One output collection"), Results.Num(), 1)
		|| !TestEqual(TEXT("One output data item"), Results[0].TaggedData.Num(), 1))
	{
		return false;
	}

	const UPCGProxyForGPUData* Proxy = Cast<UPCGProxyForGPUData>(Results[0].TaggedData[0].Data);
	TestNotNull(TEXT("Output retains its GPU description"), Proxy);
	if (Proxy == nullptr)
	{
		return false;
	}

	const TSharedPtr<const FPCGProxyForGPUDataCollection> GPUInfo = Proxy->GetGPUInfo();
	TestTrue(TEXT("GPU collection available"), GPUInfo.IsValid());
	if (!GPUInfo.IsValid())
	{
		return false;
	}

	FPCGDataDesc Description;
	if (!TestTrue(TEXT("GPU description available"), Proxy->GetDescription(Description)))
	{
		return false;
	}

	const FPCGKernelAttributeDesc* CategoryDesc = Description.GetAttributeDescriptions().FindByPredicate([](const FPCGKernelAttributeDesc& Attribute)
	{
		return Attribute.GetAttributeKey().GetIdentifier() == FPCGAttributeIdentifier(FName("Category"));
	});
	TestNotNull(TEXT("Category description available"), CategoryDesc);
	if (CategoryDesc == nullptr)
	{
		return false;
	}

	const int32 OakKey = GPUInfo->GetStringTable().IndexOfByKey(TEXT("Oak"));
	TestTrue(TEXT("Input FName is in the graph string table"), OakKey != INDEX_NONE);
	TestTrue(TEXT("Description includes the FName string key"), CategoryDesc->GetUniqueStringKeys().Contains(OakKey));

	// Exercise the upload adaptor with a reused GPU buffer, both with unchanged keys and with a new string preceding them.
	for (bool bReorderKeys : { false, true })
	{
		FPCGContext* Context = new FPCGContext;
		ON_SCOPE_EXIT { FPCGContext::Release(Context); };

		UPCGComputeGraph* ConsumerGraph = NewObject<UPCGComputeGraph>();
		UPCGDataBinding* Binding = NewObject<UPCGDataBinding>();
		Binding->Initialize(ConsumerGraph, Context);
		FPCGDataCollection& Inputs = Binding->GetInputDataCollectionMutable();
		if (bReorderKeys)
		{
			UPCGParamData* Other = NewObject<UPCGParamData>();
			Other->Metadata->CreateAttribute<FString>(FName("Other"), TEXT("Pine"), false, false);
			Other->Metadata->AddEntry();
			FPCGTaggedData& OtherInput = Inputs.TaggedData.Emplace_GetRef();
			OtherInput.Data = Other;
			OtherInput.Pin = FName("Other");
		}

		FPCGTaggedData& SourceInput = Inputs.TaggedData.Add_GetRef(Results[0].TaggedData[0]);
		SourceInput.Pin = PCGPinConstants::DefaultInputLabel;
		Binding->InitializeTables(Context);
		TestEqual(TEXT("Consumer Oak key"), Binding->GetStringTable().IndexOfByKey(TEXT("Oak")), OakKey + (bReorderKeys ? 1 : 0));

		// The target description is only consumed when packing CPU data, which this test excludes.
		TSharedPtr<FPCGDataCollectionDesc> ConsumerDesc = FPCGDataCollectionDesc::MakeShared();
		TSharedRef<FPCGDataUploadAdaptor> Adaptor = MakeShared<FPCGDataUploadAdaptor>(Binding, ConsumerDesc, PCGPinConstants::DefaultInputLabel);
		if (!TestFalse(TEXT("Source buffer is reused without CPU packing"), Adaptor->IsUploadingFromCPU()))
		{
			return false;
		}

		if (!TestTrue(TEXT("Reused input prepared"), Adaptor->PrepareData_GameThread(nullptr, nullptr)))
		{
			return false;
		}

		TestEqual(bReorderKeys ? TEXT("Changed keys retain remapping") : TEXT("Unchanged keys disable remapping"), Adaptor->UsesStringKeyRemap(), bReorderKeys);
	}
	return !HasAnyErrors();
}

// Force a source key of 2 to become 1 in the consumer, then compare bulk copying with explicit typed writes.
IMPLEMENT_CUSTOM_COMPLEX_AUTOMATION_TEST(FPCGStringTableBulkCopyRemapTest, FPCGTestBaseClass,
	"Plugins.PCG.Compute.StringTable.BulkCopyRemap", PCGTestsCommon::TestFlags | EAutomationTestFlags::NonNullRHI)

void FPCGStringTableBulkCopyRemapTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	OutTestCommands = { TEXT("BulkCopy"), TEXT("ExplicitAccessors"), TEXT("SameGraphCopy"), TEXT("Identity") };
	OutBeautifiedNames = OutTestCommands;
}

bool FPCGStringTableBulkCopyRemapTest::RunTest(const FString& Parameters)
{
	FPCGGPUGraphTestRunner Runner;
	UPCGNode* Unused = PCGTestsCommon::AddCreateAttributeSetNode(Runner.Graph, FName("Unused"), FString(TEXT("Beta")));
	UPCGAddAttributeSettings* CategorySettings = nullptr;
	UPCGNode* Category = Runner.Graph->AddNodeOfType<UPCGAddAttributeSettings>(CategorySettings);
	CategorySettings->AttributeTypes.Type = EPCGMetadataTypes::String;
	CategorySettings->AttributeTypes.StringValue = TEXT("Alpha");
	CategorySettings->OutputTarget.SetAttributeName(FName("Category"));
	Runner.Graph->AddEdge(Unused, PCGPinConstants::DefaultOutputLabel, Category, PCGPinConstants::DefaultInputLabel);

	UPCGAddAttributeSettings* LabelSettings = nullptr;
	UPCGNode* Label = Runner.Graph->AddNodeOfType<UPCGAddAttributeSettings>(LabelSettings);
	LabelSettings->AttributeTypes.Type = EPCGMetadataTypes::Name;
	LabelSettings->AttributeTypes.NameValue = FName("Alpha");
	LabelSettings->OutputTarget.SetAttributeName(FName("Label"));
	Runner.Graph->AddEdge(Category, PCGPinConstants::DefaultOutputLabel, Label, PCGPinConstants::DefaultInputLabel);

	UPCGCustomHLSLSettings* ProducerSettings = nullptr;
	UPCGNode* Producer = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(ProducerSettings);
	ProducerSettings->SetKernelType(EPCGKernelType::PointGenerator);
	ProducerSettings->NumElements = 1;
	ProducerSettings->InputPins.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::Param);
	ProducerSettings->SetSourceText(
		TEXT("int Key = In_GetStringKey(0, 0, 'Category');\n")
		TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'Category', Key);\n")
		TEXT("Out_SetName(Out_DataIndex, ElementIndex, 'Label', In_GetName(0, 0, 'Label'));\n")
		TEXT("Out_SetInt(Out_DataIndex, ElementIndex, 'Payload', 2);\n")
		TEXT("Out_SetDensity(Out_DataIndex, ElementIndex, Key);\n"));
	Runner.Graph->AddEdge(Label, PCGPinConstants::DefaultOutputLabel, Producer, PCGPinConstants::DefaultInputLabel);

	UPCGGatherSettings* BoundarySettings = nullptr;
	UPCGNode* Boundary = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(BoundarySettings);
	Runner.Graph->AddEdge(Producer, PCGPinConstants::DefaultOutputLabel, Boundary, PCGPinConstants::DefaultInputLabel);

	UPCGCustomHLSLSettings* ConsumerSettings = nullptr;
	UPCGNode* Consumer = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(ConsumerSettings);
	ConsumerSettings->SetKernelType(EPCGKernelType::PointGenerator);
	ConsumerSettings->NumElements = 1;
	ConsumerSettings->InputPins.Emplace(FName("Other"), EPCGDataType::Param);
	ConsumerSettings->InputPins.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point);
	ConsumerSettings->SetPerPinAttributeCreationSettings(true);
	FString ConsumerSource = TEXT("Out_CopyElementFrom_In(Out_DataIndex, ElementIndex, 0, ElementIndex);\n")
		TEXT("Out_SetSeed(Out_DataIndex, ElementIndex, In_GetStringKey(0, ElementIndex, 'Category'));\n");
	if (Parameters == TEXT("ExplicitAccessors"))
	{
		ConsumerSource += TEXT("Out_SetStringKey(Out_DataIndex, ElementIndex, 'Category', In_GetStringKey(0, ElementIndex, 'Category'));\n")
			TEXT("Out_SetName(Out_DataIndex, ElementIndex, 'Label', In_GetName(0, ElementIndex, 'Label'));\n");
	}

	ConsumerSettings->SetSourceText(ConsumerSource);

	// Add authored keys after SetSourceText, which updates their cached selectors.
	TArray<FPCGKernelAttributeKey>& OutputKeys = ConsumerSettings->OutputPins[0].PropertiesGPU.CreatedKernelAttributeKeys;
	OutputKeys.Emplace(FName("Category"), EPCGKernelAttributeType::StringKey);
	OutputKeys.Emplace(FName("Label"), EPCGKernelAttributeType::Name);
	OutputKeys.Emplace(FName("Payload"), EPCGKernelAttributeType::Int);
	Consumer->UpdateAfterSettingsChangeDuringCreation();
	UPCGNode* Other = PCGTestsCommon::AddCreateAttributeSetNode(Runner.Graph, FName("OtherCategory"),
		FString(Parameters == TEXT("Identity") ? TEXT("Beta") : TEXT("Alpha")));
	Runner.Graph->AddEdge(Other, PCGPinConstants::DefaultOutputLabel, Consumer, FName("Other"));
	Runner.Graph->AddEdge(Boundary, PCGPinConstants::DefaultOutputLabel, Consumer, PCGPinConstants::DefaultInputLabel);

	UPCGGatherSettings* OutputSettings = nullptr;
	UPCGNode* Output = Runner.Graph->AddNodeOfType<UPCGGatherSettings>(OutputSettings);
	if (Parameters == TEXT("SameGraphCopy"))
	{
		// This input is already in the consumer graph's key space, so a second copy must not remap it again.
		UPCGCustomHLSLSettings* CopySettings = nullptr;
		UPCGNode* Copy = Runner.Graph->AddNodeOfType<UPCGCustomHLSLSettings>(CopySettings);
		CopySettings->SetKernelType(EPCGKernelType::PointProcessor);
		CopySettings->SetSourceText(TEXT(""));
		Runner.Graph->AddEdge(Consumer, PCGPinConstants::DefaultOutputLabel, Copy, PCGPinConstants::DefaultInputLabel);
		Runner.Graph->AddEdge(Copy, PCGPinConstants::DefaultOutputLabel, Output, PCGPinConstants::DefaultInputLabel);
	}
	else
	{
		Runner.Graph->AddEdge(Consumer, PCGPinConstants::DefaultOutputLabel, Output, PCGPinConstants::DefaultInputLabel);
	}

	TArray<FPCGDataCollection> Results;
	if (!Runner.Execute({ .Test = this, .CollectOutputDataForNodes = { Output } }, Results))
	{
		return false;
	}

	if (!TestEqual(TEXT("One output collection"), Results.Num(), 1)
		|| !TestEqual(TEXT("One output data item"), Results[0].TaggedData.Num(), 1))
	{
		return false;
	}

	const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Results[0].TaggedData[0].Data);
	TestNotNull(TEXT("Output point data"), Points);
	if (Points == nullptr)
	{
		return false;
	}

	if (!TestEqual(TEXT("One output point"), Points->GetNumPoints(), 1))
	{
		return false;
	}

	TestEqual(TEXT("Producer stored Alpha at key 2"), Points->GetDensity(0), 2.0f);
	TestEqual(TEXT("Consumer Alpha key"), Points->GetSeed(0), Parameters == TEXT("Identity") ? 2 : 1);
	const UPCGMetadata* Metadata = Points->ConstMetadata();
	TestNotNull(TEXT("Output metadata"), Metadata);
	if (Metadata == nullptr)
	{
		return false;
	}

	const FPCGMetadataAttribute<FString>* CategoryAttribute = Metadata->GetConstTypedAttribute<FString>(FName("Category"));
	const FPCGMetadataAttribute<FName>* LabelAttribute = Metadata->GetConstTypedAttribute<FName>(FName("Label"));
	const FPCGMetadataAttribute<int32>* PayloadAttribute = Metadata->GetConstTypedAttribute<int32>(FName("Payload"));
	TestNotNull(TEXT("String attribute"), CategoryAttribute);
	TestNotNull(TEXT("Name attribute"), LabelAttribute);
	TestNotNull(TEXT("Integer attribute"), PayloadAttribute);
	if (CategoryAttribute == nullptr || LabelAttribute == nullptr || PayloadAttribute == nullptr)
	{
		return false;
	}

	const int64 Entry = Points->GetConstMetadataEntryValueRange()[0];
	TestEqual(TEXT("Copied string retains Alpha"), CategoryAttribute->GetValueFromItemKey(Entry), FString(TEXT("Alpha")));
	TestEqual(TEXT("Copied name retains Alpha"), LabelAttribute->GetValueFromItemKey(Entry), FName("Alpha"));
	TestEqual(TEXT("Integer with the same bits is unchanged"), PayloadAttribute->GetValueFromItemKey(Entry), 2);
	return !HasAnyErrors();
}

#endif // WITH_EDITOR
