// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "MetaHumanCharacterEditorPipelineSpecification.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanWardrobeItem.h"
#include "Tests/MetaHumanCharacterTestEditorPipeline.h"
#include "Tests/MetaHumanCharacterTestPipeline.h"

#include "AssetRegistry/AssetData.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"

struct FNameLexicalNotLess
{
	bool operator()(const FName& A, const FName& B) const
	{
		return A.Compare(B) >= 0;
	}
};

namespace
{
struct FTestSpecPair
{
	UMetaHumanCharacterPipelineSpecification* RuntimeSpec = nullptr;
	UMetaHumanCharacterEditorPipelineSpecification* EditorSpec = nullptr;

	bool IsValid() const
	{
		return EditorSpec->IsValid(RuntimeSpec);
	}

	FMetaHumanCharacterPipelineSlot& AddSlot(FName SlotName)
	{
		EditorSpec->SlotEditorData.Add(SlotName);
		return RuntimeSpec->Slots.Add(SlotName);
	}

	FMetaHumanCharacterPipelineSlotEditorData& EditorData(FName SlotName)
	{
		return EditorSpec->SlotEditorData.FindChecked(SlotName);
	}
};

FTestSpecPair MakeSpecPair()
{
	return FTestSpecPair
	{
		.RuntimeSpec = NewObject<UMetaHumanCharacterPipelineSpecification>(),
		.EditorSpec = NewObject<UMetaHumanCharacterEditorPipelineSpecification>()
	};
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMetaHumanCharacterPipelineSpecificationTest, 
	"MetaHuman.Creator.Pipeline.Specification",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMetaHumanCharacterPipelineSpecificationTest::RunTest(const FString& InParams)
{
	// Test basic functionality of virtual slots and supported asset types
	{
		FTestSpecPair Pair = MakeSpecPair();

		{
			FMetaHumanCharacterPipelineSlot& Slot = Pair.AddSlot("VirtualA");
			// This slot can support a different type from A, as long as it inherits from one of 
			// A's supported types.
			Pair.EditorData("VirtualA").SupportedPrincipalAssetTypes.Add(USkeletalMesh::StaticClass());
			Slot.TargetSlot = "A";

			UTEST_TRUE("A slot with a target slot is virtual", Slot.IsVirtual());
		}

		UTEST_FALSE("The slot targeted by a virtual slot must exist", Pair.IsValid());

		{
			FMetaHumanCharacterPipelineSlot& Slot = Pair.AddSlot("A");
			Pair.EditorData("A").SupportedPrincipalAssetTypes.Add(USkinnedAsset::StaticClass());
			Pair.EditorData("A").SupportedPrincipalAssetTypes.Add(UStaticMesh::StaticClass());

			UTEST_FALSE("A slot without a target slot is real", Slot.IsVirtual());
		}
		
		UTEST_TRUE("A virtual slot can support a principal asset of a derived type of the target slot", Pair.IsValid());

		{
			FMetaHumanCharacterPipelineSlot& Slot = Pair.AddSlot("VirtualVirtualA");
			Pair.EditorData("VirtualVirtualA").SupportedPrincipalAssetTypes.Add(USkeletalMesh::StaticClass());
			Slot.TargetSlot = "VirtualA";

			UTEST_TRUE("A virtual slot can target a virtual slot", Pair.IsValid());

			Pair.EditorData("VirtualVirtualA").SupportedPrincipalAssetTypes.Reset();
			Pair.EditorData("VirtualVirtualA").SupportedPrincipalAssetTypes.Add(USkinnedAsset::StaticClass());

			UTEST_FALSE("A virtual slot may only support principal assets that are supported by the target slot, "
				"even if the underlying real slot could support other types", Pair.IsValid());
		}
	}

	// Test multiple selection rules
	{
		FTestSpecPair Pair = MakeSpecPair();

		{
			FMetaHumanCharacterPipelineSlot& SlotA = Pair.AddSlot("A");
			Pair.EditorData("A").SupportedPrincipalAssetTypes.Add(USkinnedAsset::StaticClass());
			SlotA.bAllowsMultipleSelection = false;
		}

		{
			FMetaHumanCharacterPipelineSlot& SlotVirtualA = Pair.AddSlot("VirtualA");
			Pair.EditorData("VirtualA").SupportedPrincipalAssetTypes.Add(USkinnedAsset::StaticClass());
			SlotVirtualA.TargetSlot = "A";
			SlotVirtualA.bAllowsMultipleSelection = false;

			UTEST_TRUE("A virtual slot may target a slot if neither of them allow multiple selection", Pair.IsValid());

			SlotVirtualA.bAllowsMultipleSelection = true;

			UTEST_FALSE("A virtual slot may not allow multiple selection if its target doesn't", Pair.IsValid());
			Pair.RuntimeSpec->Slots["A"].bAllowsMultipleSelection = true;

			UTEST_TRUE("A virtual slot may target a slot if both of them allow multiple selection", Pair.IsValid());
						
			SlotVirtualA.bAllowsMultipleSelection = false;

			UTEST_TRUE("A virtual slot that doesn't allow multiple selection may target a slot that does", Pair.IsValid());
		}
	}

	// Test cycle detection
	{
		FTestSpecPair Pair = MakeSpecPair();
		
		{
			FMetaHumanCharacterPipelineSlot& SlotA = Pair.AddSlot("A");
			Pair.EditorData("A").SupportedPrincipalAssetTypes.Add(USkinnedAsset::StaticClass());
			SlotA.TargetSlot = "A";

			UTEST_FALSE("A slot may not target itself", Pair.IsValid());
			SlotA.TargetSlot = NAME_None;
		}

		{
			FMetaHumanCharacterPipelineSlot& SlotVirtualA = Pair.AddSlot("VirtualA");
			Pair.EditorData("VirtualA").SupportedPrincipalAssetTypes.Add(USkinnedAsset::StaticClass());
			SlotVirtualA.TargetSlot = "A";
			Pair.RuntimeSpec->Slots["A"].TargetSlot = "VirtualA";

			UTEST_FALSE("A chain of virtual slots must terminate in a real slot", Pair.IsValid());
			Pair.RuntimeSpec->Slots["A"].TargetSlot = NAME_None;
		}

		{
			FMetaHumanCharacterPipelineSlot& SlotB = Pair.AddSlot("B");
			Pair.EditorData("B").SupportedPrincipalAssetTypes.Add(USkeletalMesh::StaticClass());
			SlotB.TargetSlot = "A";
		}

		UTEST_FALSE("Multiple virtual slots may not target the same real slot if it doesn't allow multiple selection", Pair.IsValid());
		Pair.RuntimeSpec->Slots["A"].bAllowsMultipleSelection = true;

		UTEST_TRUE("Multiple virtual slots may target the same real slot", Pair.IsValid());

		{
			FMetaHumanCharacterPipelineSlot& SlotC = Pair.AddSlot("C");
			Pair.EditorData("C").SupportedPrincipalAssetTypes.Add(USkeletalMesh::StaticClass());
			SlotC.TargetSlot = "B";
		}

		{
			FMetaHumanCharacterPipelineSlot& SlotD = Pair.AddSlot("D");
			Pair.EditorData("D").SupportedPrincipalAssetTypes.Add(USkeletalMesh::StaticClass());
			SlotD.TargetSlot = "C";
		}

		UTEST_TRUE("Longer virtual slot chains are allowed", Pair.IsValid());
		Pair.RuntimeSpec->Slots["A"].TargetSlot = "D";

		UTEST_FALSE("Cycles are detected in longer virtual slot chains", Pair.IsValid());
		Pair.RuntimeSpec->Slots["A"].TargetSlot = "C";

		UTEST_FALSE("Cycles are detected in part of a longer virtual slot chain", Pair.IsValid());
		
		Pair.RuntimeSpec->Slots.KeySort(FNameLexicalLess());

		UTEST_FALSE("Cycles are detected when slots are in ascending alphabetical order", Pair.IsValid());
		Pair.RuntimeSpec->Slots.KeySort(FNameLexicalNotLess());

		UTEST_FALSE("Cycles are detected when slots are in descending alphabetical order", Pair.IsValid());
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMetaHumanCharacterCollectionTest, 
	"MetaHuman.Creator.Collection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

bool FMetaHumanCharacterCollectionTest::RunTest(const FString& InParams)
{
	const FName SlotA("A");

	UMetaHumanCollection* Collection = NewObject<UMetaHumanCollection>();

	UMetaHumanCharacterPipelineSpecification* Spec = NewObject<UMetaHumanCharacterPipelineSpecification>();
	UMetaHumanCharacterEditorPipelineSpecification* EditorSpec = NewObject<UMetaHumanCharacterEditorPipelineSpecification>();
	{
		Spec->Slots.Add(SlotA);
		FMetaHumanCharacterPipelineSlotEditorData& SlotEditorData = EditorSpec->SlotEditorData.Add(SlotA);
		SlotEditorData.SupportedPrincipalAssetTypes.Add(USkeletalMesh::StaticClass());
	}
	
	UMetaHumanCharacterTestPipeline* Pipeline = NewObject<UMetaHumanCharacterTestPipeline>();
	Pipeline->SetSpecification(Spec);
	Collection->SetPipeline(Pipeline);

	UMetaHumanCharacterTestEditorPipeline* EditorPipeline = CastChecked<UMetaHumanCharacterTestEditorPipeline>(Pipeline->GetMutableEditorPipeline());
	EditorPipeline->SetSpecification(EditorSpec);

	const USkeletalMesh* Asset = NewObject<USkeletalMesh>();
	const FAssetData AssetData(Asset);

	UTEST_TRUE("Test pipeline accepts an asset of the correct type", Pipeline->GetEditorPipeline()->IsPrincipalAssetClassCompatibleWithSlot(SlotA, Asset->GetClass()));

	FMetaHumanPaletteItemKey AssetItemKey;
	UTEST_TRUE("An item may be added to a collection from its principal asset", Collection->TryAddItemFromPrincipalAsset(SlotA, Asset, AssetItemKey));
	FMetaHumanCharacterPaletteItem Item;
	UTEST_TRUE("An item that exists can be found from its key", Collection->TryFindItem(AssetItemKey, Item));
	UTEST_SAME_PTR("Test pipeline sets the principal asset correctly on a new item", Item.LoadPrincipalAssetSynchronous(), CastChecked<UObject>(Asset));
	UTEST_EQUAL("Test pipeline sets the slot name correctly on a new item", Item.SlotName, SlotA);

	UTEST_FALSE("The exact same item may not be added twice", Collection->TryAddItem(Item));

	const FName FirstGeneratedVariation = Collection->GenerateUniqueVariationName(Item.GetItemKey());
	UTEST_NOT_EQUAL("A variation change is suggested when adding the same item twice", FirstGeneratedVariation, Item.Variation);

	// Note that this doesn't modify the item already added to the collection, because TryAddItem
	// takes a copy of the item.
	Item.Variation = FirstGeneratedVariation;

	UTEST_TRUE("The same item may be added with a variation change", Collection->TryAddItem(Item));

	const FName SecondGeneratedVariation = Collection->GenerateUniqueVariationName(Item.GetItemKey());
	UTEST_NOT_EQUAL("The third matching item to be added is given a different variation from the original item", SecondGeneratedVariation, Item.Variation);
	UTEST_NOT_EQUAL("The third matching item to be added is given a different variation from the second item", SecondGeneratedVariation, FirstGeneratedVariation);

	Item.Variation = SecondGeneratedVariation;

	UTEST_TRUE("The third matching item may be added with a variation change", Collection->TryAddItem(Item));

	Collection->RemoveAllItemsForSlot(SlotA);
	UTEST_EQUAL("Removing all items for the only slot removes all items in the collection", Collection->GetItems().Num(), 0);

	Item.Variation = NAME_None;
	UTEST_TRUE("Add item with no variation", Collection->TryAddItem(Item));

	Item.Variation.SetNumber(1);
	UTEST_TRUE("Add item with variation number 1", Collection->TryAddItem(Item));

	Item.Variation.SetNumber(2);
	UTEST_TRUE("Add item with variation number 2", Collection->TryAddItem(Item));

	Item.Variation.SetNumber(MAX_int32);
	UTEST_TRUE("Add item with variation number MAX_int32", Collection->TryAddItem(Item));
	
	const FName MaxIntGeneratedVariation = Collection->GenerateUniqueVariationName(Item.GetItemKey());
	Item.Variation = MaxIntGeneratedVariation;
	UTEST_FALSE("The variation generator can successfully generate a unique item variation starting from MAX_int32", Collection->ContainsItem(Item.GetItemKey()));
	UTEST_TRUE("An item can be added to a collection that doesn't already contain it", Collection->TryAddItem(Item));

	return true;
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(
	FMetaHumanCollectionPostAssemblyParameterWritebackTest,
	"MetaHuman.Creator.Collection.PostAssemblyParameters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

void FMetaHumanCollectionPostAssemblyParameterWritebackTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	OutBeautifiedNames.Add(TEXT("ArrayPropertyWriteback"));
	OutTestCommands.Add(TEXT("ArrayProperty"));
	OutBeautifiedNames.Add(TEXT("DirectPropertyWriteback"));
	OutTestCommands.Add(TEXT("DirectProperty"));
	OutBeautifiedNames.Add(TEXT("CustomReferenceWriteback"));
	OutTestCommands.Add(TEXT("CustomReference"));
	OutBeautifiedNames.Add(TEXT("CustomValueWriteback"));
	OutTestCommands.Add(TEXT("CustomValue"));
}

bool FMetaHumanCollectionPostAssemblyParameterWritebackTest::RunTest(const FString& InParams)
{
	EMetaHumanAssemblyOutputMappingMethod MappingMethod;
	if (InParams == TEXT("ArrayProperty"))
	{
		MappingMethod = EMetaHumanAssemblyOutputMappingMethod::ArrayProperty;
	}
	else if (InParams == TEXT("DirectProperty"))
	{
		MappingMethod = EMetaHumanAssemblyOutputMappingMethod::DirectProperty;
	}
	else if (InParams == TEXT("CustomReference"))
	{
		MappingMethod = EMetaHumanAssemblyOutputMappingMethod::CustomReference;
	}
	else if (InParams == TEXT("CustomValue"))
	{
		MappingMethod = EMetaHumanAssemblyOutputMappingMethod::CustomValue;
	}
	else
	{
		AddError(FString::Printf(TEXT("Unsupported output mapping: %s"), *InParams));
		return false;
	}
	const bool bUsesArrayProperty = MappingMethod == EMetaHumanAssemblyOutputMappingMethod::ArrayProperty;
	const FName SlotName(TEXT("Item"));
	const FName ParameterA(TEXT("A"));
	const FName ParameterB(TEXT("B"));

	UMetaHumanCollection* Collection = NewObject<UMetaHumanCollection>();
	UMetaHumanCharacterTestPipeline* Pipeline = NewObject<UMetaHumanCharacterTestPipeline>(Collection);
	FTestSpecPair Specs = MakeSpecPair();
	Specs.RuntimeSpec->BuildOutputStruct = FMetaHumanCharacterTestBuildOutput::StaticStruct();
	Specs.RuntimeSpec->AssemblyOutputStruct = FMetaHumanCharacterTestAssemblyOutput::StaticStruct();
	FMetaHumanCharacterPipelineSlot& Slot = Specs.AddSlot(SlotName);
	Slot.BuildOutputStruct = FMetaHumanCharacterTestBuildOutput::StaticStruct();
	Slot.AssemblyOutputStruct = FMetaHumanCharacterTestItemAssemblyOutput::StaticStruct();
	Slot.AssemblyOutputMapping.Method = MappingMethod;
	if (bUsesArrayProperty)
	{
		Slot.AssemblyOutputMapping.PipelineOutputPropertyName = GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTestAssemblyOutput, Items);
	}
	else if (MappingMethod == EMetaHumanAssemblyOutputMappingMethod::DirectProperty)
	{
		Slot.AssemblyOutputMapping.PipelineOutputPropertyName = GET_MEMBER_NAME_CHECKED(FMetaHumanCharacterTestAssemblyOutput, DirectItem);
	}
	Specs.EditorData(SlotName).SupportedPrincipalAssetTypes.Add(USkeletalMesh::StaticClass());
	UTEST_TRUE("The test pipeline specification is valid", Specs.IsValid());
	Pipeline->SetSpecification(Specs.RuntimeSpec);
	Collection->SetPipeline(Pipeline);
	UMetaHumanCharacterTestEditorPipeline* EditorPipeline = CastChecked<UMetaHumanCharacterTestEditorPipeline>(Pipeline->GetMutableEditorPipeline());
	EditorPipeline->SetSpecification(Specs.EditorSpec);

	UMetaHumanWardrobeItem* WardrobeItem = NewObject<UMetaHumanWardrobeItem>(Collection);
	// Internal wardrobe items use their principal asset to form a non-null item key.
	WardrobeItem->PrincipalAsset = FSoftObjectPath(NewObject<USkeletalMesh>());
	UMetaHumanCharacterTestItemPipeline* ItemPipeline = NewObject<UMetaHumanCharacterTestItemPipeline>(WardrobeItem);
	WardrobeItem->SetPipeline(ItemPipeline);
	FMetaHumanCharacterPaletteItem Item;
	Item.WardrobeItem = WardrobeItem;
	Item.SlotName = SlotName;
	UTEST_TRUE("The test item is added to the collection", Collection->TryAddItem(Item));
	UTEST_FALSE("The test item has a non-null key", Item.GetItemKey().IsNull());
	const FMetaHumanPaletteItemPath ItemPath(Item.GetItemKey());
	const UMetaHumanItemPipeline* ResolvedItemPipeline = nullptr;
	UTEST_TRUE("The collection resolves the item pipeline", Collection->TryResolveItemPipeline(ItemPath, ResolvedItemPipeline));
	const UMetaHumanItemPipeline* ExpectedItemPipeline = ItemPipeline;
	UTEST_SAME_PTR("The resolved pipeline is the sparse-edit test pipeline", ResolvedItemPipeline, ExpectedItemPipeline);

	EMetaHumanBuildStatus BuildStatus = EMetaHumanBuildStatus::Failed;
	Collection->Build(FInstancedStruct(), UMetaHumanCollection::FOnBuildComplete::CreateLambda(
		[&BuildStatus](EMetaHumanBuildStatus Status)
		{
			BuildStatus = Status;
		}));
	UTEST_TRUE("The test collection build succeeds", BuildStatus == EMetaHumanBuildStatus::Succeeded);
	UTEST_TRUE("The dispatcher receives valid collection built data", Collection->GetBuiltData().IsValid());
	UTEST_TRUE("The built data contains the target item", Collection->GetBuiltData().PaletteBuiltData.ItemBuiltData.View().Contains(ItemPath));

	FInstancedStruct CollectionAssemblyOutput = FInstancedStruct::Make<FMetaHumanCharacterTestAssemblyOutput>();
	FInstancedPropertyBag InitialParameters;
	InitialParameters.AddProperties({
		{ ParameterA, EPropertyBagPropertyType::Float },
		{ ParameterB, EPropertyBagPropertyType::Float }
	});
	UTEST_TRUE("Initialize A", InitialParameters.SetValueFloat(ParameterA, 0.0f) == EPropertyBagResult::Success);
	UTEST_TRUE("Initialize B", InitialParameters.SetValueFloat(ParameterB, 0.0f) == EPropertyBagResult::Success);
	if (bUsesArrayProperty)
	{
		CollectionAssemblyOutput.GetMutable<FMetaHumanCharacterTestAssemblyOutput>().Items.AddDefaulted_GetRef().Parameters = InitialParameters;
	}
	else
	{
		CollectionAssemblyOutput.GetMutable<FMetaHumanCharacterTestAssemblyOutput>().DirectItem.Parameters = InitialParameters;
	}

	const auto GetStoredParameters = [&CollectionAssemblyOutput, bUsesArrayProperty]() -> const FInstancedPropertyBag&
	{
		const FMetaHumanCharacterTestAssemblyOutput& Output = CollectionAssemblyOutput.Get<FMetaHumanCharacterTestAssemblyOutput>();
		return bUsesArrayProperty ? Output.Items[0].Parameters : Output.DirectItem.Parameters;
	};

	FMetaHumanPostAssemblyParameterOutputCollection PostAssemblyParameters;
	FMetaHumanPostAssemblyParameterOutput& ParameterOutput = PostAssemblyParameters.Edit().Add(ItemPath);
	ParameterOutput.Parameters = InitialParameters;
	ParameterOutput.PipelineAssemblyOutputArrayIndex = bUsesArrayProperty ? 0 : INDEX_NONE;

	FInstancedPropertyBag ModifiedA;
	ModifiedA.AddProperty(ParameterA, EPropertyBagPropertyType::Float);
	UTEST_TRUE("Set the first sparse edit", ModifiedA.SetValueFloat(ParameterA, 1.0f) == EPropertyBagResult::Success);
	Pipeline->SetPostAssemblyParameters(Collection, PostAssemblyParameters.View(), ItemPath, ModifiedA, CollectionAssemblyOutput);

	// Read the stored collection property, not the temporary FInstancedStruct dispatched to the item.
	{
		const FInstancedPropertyBag& StoredParameters = GetStoredParameters();
		const auto StoredA = StoredParameters.GetValueFloat(ParameterA);
		const auto StoredB = StoredParameters.GetValueFloat(ParameterB);
		UTEST_TRUE("Both stored parameters exist after editing A", StoredA.IsValid() && StoredB.IsValid());
		TestEqual(TEXT("The first edit persists A in collection output"), StoredA.GetValue(), 1.0f);
		TestEqual(TEXT("The first edit leaves B unchanged"), StoredB.GetValue(), 0.0f);
	}

	FInstancedPropertyBag ModifiedB;
	ModifiedB.AddProperty(ParameterB, EPropertyBagPropertyType::Float);
	UTEST_TRUE("Set the second sparse edit", ModifiedB.SetValueFloat(ParameterB, 2.0f) == EPropertyBagResult::Success);
	Pipeline->SetPostAssemblyParameters(Collection, PostAssemblyParameters.View(), ItemPath, ModifiedB, CollectionAssemblyOutput);

	{
		const FInstancedPropertyBag& StoredParameters = GetStoredParameters();
		const auto StoredA = StoredParameters.GetValueFloat(ParameterA);
		const auto StoredB = StoredParameters.GetValueFloat(ParameterB);
		UTEST_TRUE("Both stored parameters exist after editing B", StoredA.IsValid() && StoredB.IsValid());
		TestEqual(TEXT("The second sparse edit preserves the previous A edit"), StoredA.GetValue(), 1.0f);
		TestEqual(TEXT("The second edit persists B in collection output"), StoredB.GetValue(), 2.0f);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
