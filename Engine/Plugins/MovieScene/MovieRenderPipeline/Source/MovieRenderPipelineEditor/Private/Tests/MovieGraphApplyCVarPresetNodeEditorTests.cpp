// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "MovieGraphEditorTestUtilities.h"

#include "ConsoleVariablesAsset.h"
#include "Customizations/Graph/MovieGraphApplyCVarPresetNodeCustomization.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphUtilities.h"
#include "Graph/MovieEdGraph.h"
#include "Graph/MovieEdGraphNode.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphPin.h"
#include "Graph/Nodes/MovieGraphApplyCVarPresetNode.h"
#include "HAL/FileManager.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::MovieGraph::Private::Tests
{
namespace
{
constexpr EAutomationTestFlags CVarPresetEditorTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

FName GetPresetPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UMovieGraphApplyCVarPresetNode, ConsoleVariablePresetAsset);
}

FName GetDeprecatedPresetPropertyName()
{
	return FName(TEXT("ConsoleVariablePreset"));
}

void NotifyPropertyChanged(UMovieGraphApplyCVarPresetNode* InNode, const FName InPropertyName)
{
	FPropertyChangedEvent PropertyChangedEvent(FindFProperty<FProperty>(InNode->GetClass(), InPropertyName));
	InNode->PostEditChangeProperty(PropertyChangedEvent);
}

UConsoleVariablesAsset* CreateTestPreset(UObject* InOuter, const FName InName)
{
	UConsoleVariablesAsset* Preset = NewObject<UConsoleVariablesAsset>(InOuter, MakeUniqueObjectName(InOuter, UConsoleVariablesAsset::StaticClass(), InName), RF_Public);

	FConsoleVariablesEditorAssetSaveData SaveData;
	SaveData.CommandName = TEXT("MovieGraphTestCVarPresetEditor");
	SaveData.CommandValueAsString = TEXT("1");
	SaveData.CheckedState = ECheckBoxState::Checked;
	Preset->AddOrSetConsoleObjectSavedData(SaveData);

	return Preset;
}

/**
 * Gives the node the data it had when saved or copied before ConsoleVariablePreset was deprecated: the preset and override flag in the
 * deprecated properties, and an exposed entry for the deprecated property (which never had a pin).
 */
bool MakeLegacyPresetNode(UMovieGraphApplyCVarPresetNode* InNode, UConsoleVariablesAsset* InPreset)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	InNode->ConsoleVariablePreset = InPreset;
	InNode->bOverride_ConsoleVariablePreset = true;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	const FArrayProperty* ExposedPropertyInfoProperty = FindFProperty<FArrayProperty>(UMovieGraphNode::StaticClass(), TEXT("ExposedPropertyInfo"));
	TArray<FMovieGraphPropertyInfo>* ExposedPropertyInfo = ExposedPropertyInfoProperty
		? ExposedPropertyInfoProperty->ContainerPtrToValuePtr<TArray<FMovieGraphPropertyInfo>>(InNode)
		: nullptr;
	if (!ExposedPropertyInfo)
	{
		return false;
	}

	FMovieGraphPropertyInfo DeprecatedEntry;
	DeprecatedEntry.Name = GetDeprecatedPresetPropertyName();
	DeprecatedEntry.ValueType = EMovieGraphValueType::None;
	ExposedPropertyInfo->Add(DeprecatedEntry);
	InNode->UpdatePins();

	return true;
}

/**
 * Tests that the legacy data was moved to the new property, and that the stale exposed entry was removed without exposing the preset in its
 * place, so neither the runtime node nor its editor node gained a preset pin.
 */
void TestMigratedPresetNode(FAutomationTestBase& InTest, const FString& InWhat, const UMovieGraphApplyCVarPresetNode* InNode, const UConsoleVariablesAsset* InExpectedPreset)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	InTest.TestTrue(FString::Printf(TEXT("%s: the preset moved to ConsoleVariablePresetAsset"), *InWhat), InNode->ConsoleVariablePresetAsset == InExpectedPreset);
	InTest.TestTrue(FString::Printf(TEXT("%s: the override flag moved"), *InWhat), InNode->bOverride_ConsoleVariablePresetAsset == 1);
	InTest.TestNull(FString::Printf(TEXT("%s: the deprecated preset was cleared"), *InWhat), InNode->ConsoleVariablePreset.GetObject());
	InTest.TestTrue(FString::Printf(TEXT("%s: the deprecated override flag was cleared"), *InWhat), InNode->bOverride_ConsoleVariablePreset == 0);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	const TArray<FMovieGraphPropertyInfo> ExposedProperties = InNode->GetExposedProperties();
	const bool bHasDeprecatedEntry = ExposedProperties.ContainsByPredicate([](const FMovieGraphPropertyInfo& Info)
	{
		return Info.Name == GetDeprecatedPresetPropertyName();
	});
	const bool bIsPresetExposed = ExposedProperties.ContainsByPredicate([](const FMovieGraphPropertyInfo& Info)
	{
		return Info.Name == GetPresetPropertyName();
	});
	InTest.TestFalse(FString::Printf(TEXT("%s: the stale exposed entry is gone"), *InWhat), bHasDeprecatedEntry);
	InTest.TestFalse(FString::Printf(TEXT("%s: the preset isn't exposed"), *InWhat), bIsPresetExposed);
	InTest.TestNull(FString::Printf(TEXT("%s: the runtime node has no preset pin"), *InWhat), InNode->GetInputPin(GetPresetPropertyName()));

	const UEdGraphNode* EditorNode = InNode->GraphNode;
	InTest.TestTrue(FString::Printf(TEXT("%s: the editor node has no preset pin"), *InWhat), EditorNode && !EditorNode->FindPin(GetPresetPropertyName(), EGPD_Input));
}

/** Finds the details row (searching recursively) generated by InGenerator with the given name. */
TSharedPtr<IDetailTreeNode> FindDetailsRowByName(const IPropertyRowGenerator& InGenerator, const FName InNodeName)
{
	TArray<TSharedRef<IDetailTreeNode>> NodesToVisit = InGenerator.GetRootTreeNodes();
	while (!NodesToVisit.IsEmpty())
	{
		const TSharedRef<IDetailTreeNode> Node = NodesToVisit.Pop();
		if ((Node->GetNodeType() != EDetailNodeType::Category) && (Node->GetNodeName() == InNodeName))
		{
			return Node;
		}

		constexpr bool bIgnoreVisibility = true;
		TArray<TSharedRef<IDetailTreeNode>> Children;
		Node->GetChildren(Children, bIgnoreVisibility);
		NodesToVisit.Append(Children);
	}

	return nullptr;
}

/** Finds the first text block in the widget hierarchy. */
TSharedPtr<STextBlock> FindTextBlock(const TSharedPtr<SWidget>& InWidget)
{
	if (!InWidget.IsValid())
	{
		return nullptr;
	}

	if (InWidget->GetType() == TEXT("STextBlock"))
	{
		return StaticCastSharedPtr<STextBlock>(InWidget);
	}

	FChildren* Children = InWidget->GetChildren();
	for (int32 ChildIndex = 0; Children && (ChildIndex < Children->Num()); ++ChildIndex)
	{
		if (TSharedPtr<STextBlock> TextBlock = FindTextBlock(Children->GetChildAt(ChildIndex)))
		{
			return TextBlock;
		}
	}

	return nullptr;
}

TArray<UMovieGraphApplyCVarPresetNode*> GetPresetNodes(const UMovieGraphConfig* InGraph)
{
	TArray<UMovieGraphApplyCVarPresetNode*> PresetNodes;
	for (const TObjectPtr<UMovieGraphNode>& Node : InGraph->GetNodes())
	{
		if (UMovieGraphApplyCVarPresetNode* PresetNode = Cast<UMovieGraphApplyCVarPresetNode>(Node))
		{
			PresetNodes.Add(PresetNode);
		}
	}

	return PresetNodes;
}
}

/**
* 1) Save a graph whose Apply Console Variable Preset node has data from before the deprecation (including an exposed entry for the deprecated
*    property, which never had a pin), alongside an up-to-date node whose preset is exposed
* 2) Load a copy, and verify the legacy data was migrated and the stale entry removed, without the legacy node gaining a preset pin
* 3) Verify opening the graph doesn't recreate the pins of the up-to-date node
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCVarPresetMigrateOnLoadTest, "VirtualProduction.MovieGraph.CVarPreset.MigrateOnLoad", CVarPresetEditorTestFlags);
bool FMovieGraphCVarPresetMigrateOnLoadTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	// Each run gets its own mount, so leftovers from earlier runs are never discovered
	const FString MountRoot = TEXT("/MovieGraphApplyCVarPresetNodeTests/");
	const FString MountContentDir = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("MovieGraphApplyCVarPresetNodeTests"), FGuid::NewGuid().ToString(EGuidFormats::Digits)) + TEXT("/");
	FPackageName::RegisterMountPoint(MountRoot, MountContentDir);
	ON_SCOPE_EXIT
	{
		FPackageName::UnRegisterMountPoint(MountRoot, MountContentDir);
	};

	// Unique package names too, since packages from an earlier run may not have been garbage collected yet
	const FString AssetName = FString::Printf(TEXT("LegacyCVarPresetGraph_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const FString PackageName = MountRoot + AssetName;
	const FString CopyPackageName = MountRoot + AssetName + TEXT("_Copy");
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	const FString CopyFilename = FPackageName::LongPackageNameToFilename(CopyPackageName, FPackageName::GetAssetPackageExtension());

	UPackage* Package = CreatePackage(*PackageName);
	UMovieGraphConfig* Graph = NewObject<UMovieGraphConfig>(Package, *AssetName, RF_Public | RF_Standalone | RF_Transactional);
	UPackage* CopyPackage = nullptr;
	ON_SCOPE_EXIT
	{
		for (UPackage* PackageToRelease : { Package, CopyPackage })
		{
			if (PackageToRelease)
			{
				ResetLoaders(PackageToRelease);
				ForEachObjectWithPackage(PackageToRelease, [](UObject* Object) { Object->ClearFlags(RF_Standalone); return true; });
			}
		}
		IFileManager::Get().Delete(*Filename);
		IFileManager::Get().Delete(*CopyFilename);
		IFileManager::Get().DeleteDirectory(*MountContentDir, false, true);
	};

	UConsoleVariablesAsset* Preset = CreateTestPreset(Package, TEXT("LegacyPreset"));
	UMovieGraphApplyCVarPresetNode* LegacyNode = Graph->ConstructRuntimeNode<UMovieGraphApplyCVarPresetNode>();
	UMovieGraphApplyCVarPresetNode* CurrentNode = Graph->ConstructRuntimeNode<UMovieGraphApplyCVarPresetNode>();
	if (!LegacyNode || !CurrentNode || !TestTrue(TEXT("The legacy node is set up"), MakeLegacyPresetNode(LegacyNode, Preset)))
	{
		return false;
	}

	CurrentNode->ConsoleVariablePresetAsset = Preset;
	CurrentNode->PromotePropertyToPin(GetPresetPropertyName());

	UMoviePipelineEdGraph::GetOrCreateEditorGraph(Graph);
	const UEdGraphNode* LegacyEditorNode = LegacyNode->GraphNode;
	if (!TestNotNull(TEXT("The legacy node has an editor node"), LegacyEditorNode))
	{
		return false;
	}

	TestNull(TEXT("Before saving, the legacy editor node has no preset pin"), LegacyEditorNode->FindPin(GetPresetPropertyName(), EGPD_Input));

	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	if (!TestTrue(TEXT("The package is saved"), UPackage::SavePackage(Package, Graph, *Filename, SaveArgs)))
	{
		return false;
	}

	// Load a copy, so the objects already in memory aren't returned
	if (!TestTrue(TEXT("The package is copied"), IFileManager::Get().Copy(*CopyFilename, *Filename) == COPY_OK))
	{
		return false;
	}

	CopyPackage = LoadPackage(nullptr, *CopyPackageName, LOAD_None);
	UMovieGraphConfig* LoadedGraph = CopyPackage ? FindObject<UMovieGraphConfig>(CopyPackage, *AssetName) : nullptr;
	const UConsoleVariablesAsset* LoadedPreset = CopyPackage ? FindObject<UConsoleVariablesAsset>(CopyPackage, *Preset->GetName()) : nullptr;
	if (!TestNotNull(TEXT("The graph is loaded"), LoadedGraph) || !TestNotNull(TEXT("The preset is loaded"), LoadedPreset) || !TestTrue(TEXT("The loaded graph is a different object"), LoadedGraph != Graph))
	{
		return false;
	}

	UMovieGraphApplyCVarPresetNode* LoadedLegacyNode = nullptr;
	UMovieGraphApplyCVarPresetNode* LoadedCurrentNode = nullptr;
	for (UMovieGraphApplyCVarPresetNode* LoadedNode : GetPresetNodes(LoadedGraph))
	{
		if (LoadedNode->GetGuid() == LegacyNode->GetGuid())
		{
			LoadedLegacyNode = LoadedNode;
		}
		else if (LoadedNode->GetGuid() == CurrentNode->GetGuid())
		{
			LoadedCurrentNode = LoadedNode;
		}
	}

	if (!TestNotNull(TEXT("The legacy node is loaded"), LoadedLegacyNode) || !TestNotNull(TEXT("The up-to-date node is loaded"), LoadedCurrentNode)
		|| !TestNotNull(TEXT("The up-to-date node's editor node is loaded"), LoadedCurrentNode->GraphNode.Get()))
	{
		return false;
	}

	const TArray<UEdGraphPin*> CurrentEditorPinsBeforeOpening = LoadedCurrentNode->GraphNode->Pins;

	UMoviePipelineEdGraph::GetOrCreateEditorGraph(LoadedGraph);
	TestMigratedPresetNode(*this, TEXT("Loaded"), LoadedLegacyNode, LoadedPreset);
	TestTrue(TEXT("Opening the graph keeps the up-to-date node's editor pins"), LoadedCurrentNode->GraphNode->Pins == CurrentEditorPinsBeforeOpening);
	TestTrue(TEXT("The up-to-date node keeps its preset"), LoadedCurrentNode->ConsoleVariablePresetAsset == LoadedPreset);

	return true;
}

/**
* 1) Copy a node with data from before the deprecation, then paste it (as the graph editor does)
* 2) Verify the pasted node's data was migrated and the stale entry removed, without the pasted node gaining a preset pin
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCVarPresetMigrateOnPasteTest, "VirtualProduction.MovieGraph.CVarPreset.MigrateOnPaste", CVarPresetEditorTestFlags);
bool FMovieGraphCVarPresetMigrateOnPasteTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("CVarPresetPasteTestGraph");
	UMovieGraphApplyCVarPresetNode* SourceNode = Graph ? Graph->ConstructRuntimeNode<UMovieGraphApplyCVarPresetNode>() : nullptr;
	UConsoleVariablesAsset* Preset = CreateTestPreset(GetTransientPackage(), TEXT("PastedLegacyPreset"));
	if (!SourceNode || !TestTrue(TEXT("The legacy node is set up"), MakeLegacyPresetNode(SourceNode, Preset)))
	{
		return false;
	}

	UMoviePipelineEdGraph* EditorGraph = UMoviePipelineEdGraph::GetOrCreateEditorGraph(Graph);
	UMoviePipelineEdGraphNodeBase* SourceEditorNode = Cast<UMoviePipelineEdGraphNodeBase>(SourceNode->GraphNode);
	if (!TestNotNull(TEXT("The legacy node has an editor node"), SourceEditorNode))
	{
		return false;
	}

	// Copy the way SMoviePipelineGraphPanel::CopySelectedNodes() does
	SourceEditorNode->PrepareForCopying();
	FString ExportedText;
	FEdGraphUtilities::ExportNodesToText({ SourceEditorNode }, ExportedText);
	SourceEditorNode->PostCopy();

	// Paste the way SMoviePipelineGraphPanel::PasteNodesHere() does
	TSet<UEdGraphNode*> PastedNodes;
	FEdGraphUtilities::ImportNodesFromText(EditorGraph, ExportedText, PastedNodes);
	if (!TestEqual(TEXT("One node is pasted"), PastedNodes.Num(), 1))
	{
		return false;
	}

	UMoviePipelineEdGraphNodeBase* PastedEditorNode = Cast<UMoviePipelineEdGraphNodeBase>(*PastedNodes.CreateConstIterator());
	UMovieGraphApplyCVarPresetNode* PastedNode = PastedEditorNode ? Cast<UMovieGraphApplyCVarPresetNode>(PastedEditorNode->GetRuntimeNode()) : nullptr;
	if (!TestNotNull(TEXT("The pasted node is an Apply Console Variable Preset node"), PastedNode))
	{
		return false;
	}

	PastedEditorNode->CreateNewGuid();
	Graph->AddNode(PastedNode);
	PastedEditorNode->PostPaste();

	TestMigratedPresetNode(*this, TEXT("Pasted"), PastedNode, Preset);
	TestNotEqual(TEXT("The pasted node has its own GUID"), PastedNode->GetGuid(), SourceNode->GetGuid());
	TestEqual(TEXT("The graph has both nodes"), GetPresetNodes(Graph).Num(), 2);

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	TestTrue(TEXT("Copying doesn't change the source node"), SourceNode->ConsoleVariablePreset.GetObject() == Preset);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	return true;
}
/**
* 1) Show a node with a preset in the details panel, with the node's customization
* 2) Verify the preset row is built from ConsoleVariablePresetAsset (labeled Console Variable Preset), with a row for the preset's cvar, and
*    that the deprecated property has no row
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCVarPresetDetailsCustomizationTest, "VirtualProduction.MovieGraph.CVarPreset.DetailsCustomization", CVarPresetEditorTestFlags);
bool FMovieGraphCVarPresetDetailsCustomizationTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("CVarPresetDetailsTestGraph");
	UMovieGraphApplyCVarPresetNode* Node = Graph ? Graph->ConstructRuntimeNode<UMovieGraphApplyCVarPresetNode>() : nullptr;
	if (!TestNotNull(TEXT("The node is created"), Node))
	{
		return false;
	}

	Node->ConsoleVariablePresetAsset = CreateTestPreset(GetTransientPackage(), TEXT("DetailsPreset"));
	Node->bOverride_ConsoleVariablePresetAsset = true;

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	const TSharedRef<IPropertyRowGenerator> Generator = PropertyEditorModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
	Generator->RegisterInstancedCustomPropertyLayout(UMovieGraphApplyCVarPresetNode::StaticClass(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FMovieGraphApplyCVarPresetNodeCustomization::MakeInstance));
	Generator->SetObjects({ Node });

	// The customization replaces the preset's property row with a group named after the property
	const TSharedPtr<IDetailTreeNode> PresetRow = FindDetailsRowByName(*Generator, GetPresetPropertyName());
	if (!TestNotNull(TEXT("The preset row exists"), PresetRow.Get()))
	{
		return false;
	}

	const TSharedPtr<STextBlock> PresetLabel = FindTextBlock(PresetRow->CreateNodeWidgets().NameWidget);
	// The label is the property's display name, or its name when the editor shows raw property names
	const FProperty* PresetProperty = FindFProperty<FProperty>(UMovieGraphApplyCVarPresetNode::StaticClass(), GetPresetPropertyName());
	const bool bIsLabeledWithPresetProperty = PresetLabel.IsValid() && PresetProperty
		&& (PresetLabel->GetText().EqualTo(PresetProperty->GetDisplayNameText()) || (PresetLabel->GetText().ToString() == PresetProperty->GetName()));
	TestTrue(TEXT("The preset row is labeled with the preset property's name"), bIsLabeledWithPresetProperty);
	TestNull(TEXT("The deprecated preset has no row"), FindDetailsRowByName(*Generator, GetDeprecatedPresetPropertyName()).Get());

	constexpr bool bIgnoreVisibility = true;
	TArray<TSharedRef<IDetailTreeNode>> CVarRows;
	PresetRow->GetChildren(CVarRows, bIgnoreVisibility);
	TestEqual(TEXT("The preset row has a row for the preset's cvar"), CVarRows.Num(), 1);

	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCVarPresetDeprecatedEditorClearTest, "VirtualProduction.MovieGraph.CVarPreset.DeprecatedEditorClear", CVarPresetEditorTestFlags);
bool FMovieGraphCVarPresetDeprecatedEditorClearTest::RunTest(const FString& Parameters)
{
	SetupTest(this);
	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("CVarPresetEditorClearTestGraph");
	UMovieGraphApplyCVarPresetNode* Node = Graph->ConstructRuntimeNode<UMovieGraphApplyCVarPresetNode>();
	UConsoleVariablesAsset* Preset = CreateTestPreset(GetTransientPackage(), TEXT("EditorClearPreset"));

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Node->ConsoleVariablePreset = Preset;
	Node->bOverride_ConsoleVariablePreset = true;
	Node->PostEditImport();
	Node->UpdateDynamicProperties();
	TestTrue(TEXT("The preset was migrated"), Node->ConsoleVariablePresetAsset == Preset);
	TestEqual(TEXT("The migrated preset has a cvar and its override flag"), Node->GetDynamicPropertyDescriptions().Num(), 2);

	// set_editor_property writes the reflected field and calls PostEditChangeProperty, including when the assigned value is None.
	Node->ConsoleVariablePreset = nullptr;
	NotifyPropertyChanged(Node, GetDeprecatedPresetPropertyName());
	TestNull(TEXT("Clearing the deprecated property clears the migrated preset"), Node->ConsoleVariablePresetAsset.Get());
	TestNull(TEXT("Clearing the deprecated property leaves no effective preset"), Node->GetPresetAsset());
	TestTrue(TEXT("Clearing the preset preserves its override flag"), Node->bOverride_ConsoleVariablePresetAsset == 1);
	TestEqual(TEXT("Clearing the preset removes its dynamic properties"), Node->GetDynamicPropertyDescriptions().Num(), 0);
	TestEqual(TEXT("The dynamic property bag was refreshed"), Node->GetMutableDynamicProperties_Unsafe()->GetNumPropertiesInBag(), 0);

	Node->ConsoleVariablePreset = Preset;
	NotifyPropertyChanged(Node, GetDeprecatedPresetPropertyName());
	TestTrue(TEXT("The deprecated property can assign a preset again"), Node->ConsoleVariablePresetAsset == Preset);
	TestNull(TEXT("The deprecated preset was cleared after reassignment"), Node->ConsoleVariablePreset.GetObject());
	TestEqual(TEXT("Reassigning the preset rebuilds the dynamic properties"), Node->GetMutableDynamicProperties_Unsafe()->GetNumPropertiesInBag(), 2);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCVarPresetDeprecatedEditorOverrideTest, "VirtualProduction.MovieGraph.CVarPreset.DeprecatedEditorOverride", CVarPresetEditorTestFlags);
bool FMovieGraphCVarPresetDeprecatedEditorOverrideTest::RunTest(const FString& Parameters)
{
	SetupTest(this);
	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("CVarPresetEditorOverrideTestGraph");
	UMovieGraphApplyCVarPresetNode* Node = Graph->ConstructRuntimeNode<UMovieGraphApplyCVarPresetNode>();
	UConsoleVariablesAsset* Preset = CreateTestPreset(GetTransientPackage(), TEXT("EditorOverridePreset"));
	const FName DeprecatedOverrideName("bOverride_ConsoleVariablePreset");

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Node->ConsoleVariablePreset = Preset;
	Node->bOverride_ConsoleVariablePreset = true;
	Node->PostEditImport();
	TestTrue(TEXT("The override flag was migrated"), Node->bOverride_ConsoleVariablePresetAsset == 1);

	Node->bOverride_ConsoleVariablePreset = false;
	NotifyPropertyChanged(Node, DeprecatedOverrideName);
	TestTrue(TEXT("Assigning false disables the migrated override flag"), Node->bOverride_ConsoleVariablePresetAsset == 0);
	TestTrue(TEXT("Changing the flag keeps the migrated preset"), Node->ConsoleVariablePresetAsset == Preset);

	Node->ConsoleVariablePreset = Preset;
	NotifyPropertyChanged(Node, GetDeprecatedPresetPropertyName());
	TestTrue(TEXT("Assigning a preset keeps the disabled override flag"), Node->bOverride_ConsoleVariablePresetAsset == 0);

	Node->bOverride_ConsoleVariablePreset = true;
	NotifyPropertyChanged(Node, DeprecatedOverrideName);
	TestTrue(TEXT("Assigning true enables the migrated override flag"), Node->bOverride_ConsoleVariablePresetAsset == 1);
	TestTrue(TEXT("The deprecated override flag was cleared"), Node->bOverride_ConsoleVariablePreset == 0);

	Node->bOverride_ConsoleVariablePreset = false;
	NotifyPropertyChanged(Node, DeprecatedOverrideName);
	TestTrue(TEXT("The override flag can be disabled again"), Node->bOverride_ConsoleVariablePresetAsset == 0);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	return true;
}
} // namespace UE::MovieGraph::Private::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
