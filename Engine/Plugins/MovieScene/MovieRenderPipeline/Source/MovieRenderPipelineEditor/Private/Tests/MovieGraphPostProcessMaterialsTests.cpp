// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "MovieGraphEditorTestUtilities.h"

#include "Customizations/Graph/MovieGraphNodeCustomization.h"
#include "Customizations/Graph/MovieGraphPostProcessPassCustomization.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphImageOperators.h"
#include "Graph/MovieGraphPin.h"
#include "Graph/MovieGraphTraversalContext.h"
#include "Graph/Nodes/MovieGraphBranchNode.h"
#include "Graph/Nodes/MovieGraphDeferredPassNode.h"
#include "Graph/Nodes/MovieGraphPathTracerPassNode.h"
#include "Graph/Nodes/MovieGraphVariableNode.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "MovieJobVariableAssignmentContainer.h"
#include "MoviePipelineDeferredPasses.h"
#include "MoviePipelineQueue.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "StructUtils/StructView.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SWidget.h"

// Kept in its own namespace so these helpers cannot collide with same-named helpers in other test files in unity builds
namespace UE::MovieGraph::Private::Tests::PostProcessMaterials
{
namespace
{
constexpr EAutomationTestFlags PostProcessMaterialsTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

const TCHAR* DefaultMaterialPath = TEXT("/Engine/EngineMaterials/DefaultMaterial.DefaultMaterial");
const TCHAR* WorldGridMaterialPath = TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial");

// The pin names are saved in graphs, so they are spelled out here rather than built with the helper under test
FName GetEnabledPinName(const TCHAR* InPassName)
{
	return FName(FString::Printf(TEXT("PostProcessMaterial_%s_bEnabled"), InPassName));
}

FName GetMaterialPinName(const TCHAR* InPassName)
{
	return FName(FString::Printf(TEXT("PostProcessMaterial_%s_Material"), InPassName));
}

FName GetPassesPinName()
{
	return FName(TEXT("AdditionalPostProcessMaterials"));
}

/**
 * A graph with a chain of renderer nodes in its Globals branch (Nodes[0] is connected to the Outputs node; each later node is connected to the
 * node before it, so it is further upstream), plus a job and a shot that use the graph.
 */
template <typename NodeType>
struct TRendererGraph
{
	UMovieGraphConfig* Graph = nullptr;
	TArray<NodeType*> Nodes;
	UMoviePipelineExecutorJob* Job = nullptr;
	UMoviePipelineExecutorShot* Shot = nullptr;

	bool IsValid() const
	{
		return Graph && Job && Shot && !Nodes.Contains(nullptr);
	}

	FMovieGraphTraversalContext MakeContext() const
	{
		FMovieGraphTraversalContext Context;
		Context.RootGraph = Graph;
		Context.Job = Job;
		Context.Shot = Shot;
		Context.ShotCount = 1;
		return Context;
	}
};

using FDeferredGraph = TRendererGraph<UMovieGraphDeferredRenderPassNode>;

/** Adds a chain of InNumNodes renderer nodes to the branch of InGraph that is connected to the Outputs node's pin named InBranchPinName. */
template <typename NodeType>
TArray<NodeType*> AddRendererNodes(UMovieGraphConfig* InGraph, const FName InBranchPinName, const int32 InNumNodes)
{
	TArray<NodeType*> Nodes;

	UMovieGraphNode* DownstreamNode = InGraph->GetOutputNode();
	FName DownstreamPinName = InBranchPinName;
	for (int32 Index = 0; Index < InNumNodes; ++Index)
	{
		NodeType* RendererNode = InGraph->ConstructRuntimeNode<NodeType>();
		if (RendererNode)
		{
			InGraph->AddLabeledEdge(RendererNode, NAME_None, DownstreamNode, DownstreamPinName);
			DownstreamNode = RendererNode;
			DownstreamPinName = NAME_None;
		}

		Nodes.Add(RendererNode);
	}

	return Nodes;
}

template <typename NodeType>
TRendererGraph<NodeType> MakeRendererGraph(const FName InGraphName, const int32 InNumNodes)
{
	TRendererGraph<NodeType> Result;
	Result.Graph = CreateNewMovieGraphConfig(InGraphName);
	if (!Result.Graph)
	{
		return Result;
	}

	Result.Nodes = AddRendererNodes<NodeType>(Result.Graph, UMovieGraphNode::GlobalsPinName, InNumNodes);

	Result.Job = NewObject<UMoviePipelineExecutorJob>(GetTransientPackage());
	Result.Shot = NewObject<UMoviePipelineExecutorShot>(Result.Job);
	Result.Job->ShotInfo.Add(Result.Shot);
	Result.Job->SetGraphPreset(Result.Graph);

	return Result;
}

/** Makes a pass. */
FMoviePipelinePostProcessPass MakePass(const FString& InName, const TCHAR* InMaterialPath, const bool bInIsEnabled)
{
	FMoviePipelinePostProcessPass Pass;
	Pass.Name = InName;
	Pass.Material = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(InMaterialPath));
	Pass.bEnabled = bInIsEnabled;
	return Pass;
}

/** Makes an enabled pass whose material is an object, which can be one that is not an asset. */
FMoviePipelinePostProcessPass MakeObjectPass(const FString& InName, UMaterialInterface* InMaterial)
{
	FMoviePipelinePostProcessPass Pass;
	Pass.Name = InName;
	Pass.Material = InMaterial;
	Pass.bEnabled = true;
	return Pass;
}

/** Gets the name that a pass is expected to have: its Name, or the name of its material if it has no Name. */
FString GetExpectedPassName(const FMoviePipelinePostProcessPass& InPass)
{
	return InPass.Name.IsEmpty() ? FPackageName::ObjectPathToObjectName(InPass.Material.ToSoftObjectPath().ToString()) : InPass.Name;
}

/** Materials that are not assets: two that have the same name in different objects, and one with another name in the first object. */
struct FNestedMaterials
{
	FNestedMaterials()
	{
		UMaterialInterface* ParentMaterial = LoadObject<UMaterialInterface>(nullptr, DefaultMaterialPath);
		UObject* FirstOuter = NewObject<UMoviePipelineExecutorJob>(GetTransientPackage());
		UObject* SecondOuter = NewObject<UMoviePipelineExecutorJob>(GetTransientPackage());
		FirstLeft.Reset(UMaterialInstanceDynamic::Create(ParentMaterial, FirstOuter, "Left"));
		SecondLeft.Reset(UMaterialInstanceDynamic::Create(ParentMaterial, SecondOuter, "Left"));
		FirstRight.Reset(UMaterialInstanceDynamic::Create(ParentMaterial, FirstOuter, "Right"));
	}

	bool IsValid() const
	{
		return FirstLeft.IsValid() && SecondLeft.IsValid() && FirstRight.IsValid();
	}

	TStrongObjectPtr<UMaterialInterface> FirstLeft;
	TStrongObjectPtr<UMaterialInterface> SecondLeft;
	TStrongObjectPtr<UMaterialInterface> FirstRight;
};

/**
 * Counts the attempts to load a package whose name has some text, for as long as it exists. An attempt is counted even if the
 * package doesn't exist.
 */
class FPackageLoadCounter
{
public:
	explicit FPackageLoadCounter(const FString& InPackageNamePart)
		: PackageNamePart(InPackageNamePart)
	{
		Handle = FCoreDelegates::OnSyncLoadPackage.AddLambda([this](const FString& InPackageName)
		{
			if (InPackageName.Contains(PackageNamePart))
			{
				++NumLoads;
			}
		});
	}

	~FPackageLoadCounter()
	{
		FCoreDelegates::OnSyncLoadPackage.Remove(Handle);
	}

	UE_NONCOPYABLE(FPackageLoadCounter)

	int32 GetNumLoads() const
	{
		return NumLoads;
	}

private:
	FString PackageNamePart;
	FDelegateHandle Handle;
	int32 NumLoads = 0;
};

/** Overrides Additional Post Process Materials on InNode. */
template <typename NodeType>
void SetPasses(NodeType* InNode, TArray<FMoviePipelinePostProcessPass> InPasses)
{
	InNode->bOverride_AdditionalPostProcessMaterials = true;
	InNode->AdditionalPostProcessMaterials = MoveTemp(InPasses);
}

/** Overrides Replace Post Process Materials on InNode. */
template <typename NodeType>
void SetReplace(NodeType* InNode, const bool bInReplace)
{
	InNode->bOverride_bReplacePostProcessMaterials = true;
	InNode->bReplacePostProcessMaterials = bInReplace;
}

// The pin name is saved in graphs, so it is spelled out here
FName GetReplacePinName()
{
	return FName(TEXT("bReplacePostProcessMaterials"));
}

UMovieGraphVariable* AddBoolVariable(UMovieGraphConfig* InGraph, const FName InName, const bool bInDefaultValue)
{
	UMovieGraphVariable* Variable = InGraph->AddVariable(InName);
	if (Variable)
	{
		Variable->SetValueType(EMovieGraphValueType::Bool);
		Variable->SetValueBool(bInDefaultValue);
	}

	return Variable;
}

UMovieGraphVariable* AddMaterialVariable(UMovieGraphConfig* InGraph, const FName InName, const FString& InDefaultMaterialPath)
{
	UMovieGraphVariable* Variable = InGraph->AddVariable(InName);
	if (Variable)
	{
		Variable->SetValueType(EMovieGraphValueType::SoftObject, UMaterialInterface::StaticClass());
		Variable->SetValueSerializedString(InDefaultMaterialPath);
	}

	return Variable;
}

/** Adds a variable that holds one pass, which is the type of the pin for Additional Post Process Materials. */
UMovieGraphVariable* AddPassVariable(UMovieGraphConfig* InGraph, const FName InName, const FMoviePipelinePostProcessPass& InDefaultValue)
{
	UMovieGraphVariable* Variable = InGraph->AddVariable(InName);
	if (Variable)
	{
		Variable->SetValueType(EMovieGraphValueType::Struct, FMoviePipelinePostProcessPass::StaticStruct());
		Variable->SetValueStruct(FConstStructView::Make(InDefaultValue));
	}

	return Variable;
}

/** Exposes InPinName on InNode as a pin and connects a new variable node for InVariable to it. Returns the variable node. */
UMovieGraphVariableNode* WireVariableToPin(UMovieGraphConfig* InGraph, UMovieGraphVariable* InVariable, UMovieGraphNode* InNode, const FName InPinName)
{
	InNode->PromotePropertyToPin(InPinName);

	UMovieGraphVariableNode* VariableNode = InGraph->ConstructRuntimeNode<UMovieGraphVariableNode>();
	VariableNode->SetVariable(InVariable);
	InGraph->AddLabeledEdge(VariableNode, FName(InVariable->GetMemberName()), InNode, InPinName);

	return VariableNode;
}

bool IsExposed(const UMovieGraphNode* InNode, const FName InPropertyName)
{
	return InNode->GetExposedProperties().ContainsByPredicate([InPropertyName](const FMovieGraphPropertyInfo& Info) { return Info.Name == InPropertyName; });
}

bool IsPinConnected(const UMovieGraphNode* InNode, const FName InPinName)
{
	const UMovieGraphPin* Pin = InNode->GetInputPin(InPinName);
	return Pin && Pin->IsConnected();
}

/**
 * Makes the property changes that the details panel makes when Additional Post Process Materials is changed. InChangedPropertyName is the
 * property of the pass that is changed, or NAME_None if the array itself is changed (eg, an entry is removed).
 */
void ChangePassesLikeDetailsPanel(
	UMovieGraphDeferredRenderPassNode* InNode,
	const FName InChangedPropertyName,
	const EPropertyChangeType::Type InChangeType,
	TFunctionRef<void(TArray<FMoviePipelinePostProcessPass>& InOutPasses)> InChange)
{
	FProperty* PassesProperty = FindFProperty<FProperty>(UMovieGraphDeferredRenderPassNode::StaticClass(), GET_MEMBER_NAME_CHECKED(UMovieGraphDeferredRenderPassNode, AdditionalPostProcessMaterials));
	FProperty* ChangedProperty = InChangedPropertyName.IsNone()
		? PassesProperty
		: FindFProperty<FProperty>(FMoviePipelinePostProcessPass::StaticStruct(), InChangedPropertyName);

	InNode->PreEditChange(ChangedProperty);
	InChange(InNode->AdditionalPostProcessMaterials);

	FPropertyChangedEvent ChangedEvent(ChangedProperty, InChangeType);
	ChangedEvent.SetActiveMemberProperty(PassesProperty);
	InNode->PostEditChangeProperty(ChangedEvent);
}

/** Collects InNode and the details rows below it, whether or not they are expanded. */
void CollectDetailTreeNodes(const TSharedRef<IDetailTreeNode>& InNode, TArray<TSharedRef<IDetailTreeNode>>& OutNodes)
{
	OutNodes.Add(InNode);

	TArray<TSharedRef<IDetailTreeNode>> Children;
	constexpr bool bIgnoreVisibility = true;
	InNode->GetChildren(Children, bIgnoreVisibility);
	for (const TSharedRef<IDetailTreeNode>& Child : Children)
	{
		CollectDetailTreeNodes(Child, OutNodes);
	}
}

/** Finds the details row for a property of the entry at InEntryIndex of Additional Post Process Materials, in the rows that InRowGenerator made. */
TSharedPtr<IDetailTreeNode> FindPassPropertyRow(const TSharedRef<IPropertyRowGenerator>& InRowGenerator, const int32 InEntryIndex, const FName InPropertyName)
{
	TArray<TSharedRef<IDetailTreeNode>> Nodes;
	for (const TSharedRef<IDetailTreeNode>& RootNode : InRowGenerator->GetRootTreeNodes())
	{
		CollectDetailTreeNodes(RootNode, Nodes);
	}

	for (const TSharedRef<IDetailTreeNode>& Node : Nodes)
	{
		const TSharedPtr<IPropertyHandle> PropertyHandle = Node->CreatePropertyHandle();
		const FProperty* Property = PropertyHandle.IsValid() ? PropertyHandle->GetProperty() : nullptr;
		if (!Property || (Property->GetFName() != InPropertyName) || (Property->GetOwnerStruct() != FMoviePipelinePostProcessPass::StaticStruct()))
		{
			continue;
		}

		const TSharedPtr<IPropertyHandle> PassHandle = PropertyHandle->GetParentHandle();
		if (PassHandle.IsValid() && (PassHandle->GetIndexInArray() == InEntryIndex))
		{
			return Node;
		}
	}

	return nullptr;
}

/**
 * Makes the widget for the value column of a details row, with its current enabled state and size. A widget only reads its attributes
 * when the widget that contains it is laid out, which doesn't happen on its own for a widget that isn't in a window.
 */
TSharedPtr<SWidget> MakeRowValueWidget(const TSharedRef<IDetailTreeNode>& InRow)
{
	const TSharedPtr<SWidget> ValueWidget = InRow->CreateNodeWidgets().ValueWidget;
	if (ValueWidget.IsValid())
	{
		const TSharedRef<SBox> Container = SNew(SBox)
			[
				ValueWidget.ToSharedRef()
			];
		Container->SlatePrepass(1.f);
	}

	return ValueWidget;
}

/** Returns true if the value column of a details row is enabled. The details panel disables it along with the row. */
bool IsRowValueEnabled(const TSharedRef<IDetailTreeNode>& InRow)
{
	const TSharedPtr<SWidget> ValueWidget = MakeRowValueWidget(InRow);
	return ValueWidget.IsValid() && ValueWidget->IsEnabled();
}

/** Returns true if the value column of a details row shows anything. A value that is hidden takes up no space. */
bool IsRowValueShown(const TSharedRef<IDetailTreeNode>& InRow)
{
	const TSharedPtr<SWidget> ValueWidget = MakeRowValueWidget(InRow);
	return ValueWidget.IsValid() && (ValueWidget->GetDesiredSize().Y > 0.f);
}

/** Makes a row generator that uses the same customizations as the graph editor's details panel does for a renderer node and its passes. */
TSharedRef<IPropertyRowGenerator> MakeNodeRowGenerator(UMovieGraphNode* InNode)
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	const TSharedRef<IPropertyRowGenerator> RowGenerator = PropertyEditorModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
	RowGenerator->RegisterInstancedCustomPropertyLayout(UMovieGraphNode::StaticClass(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FMovieGraphNodeCustomization::MakeInstance));
	RowGenerator->RegisterInstancedCustomPropertyTypeLayout(FMoviePipelinePostProcessPass::StaticStruct()->GetFName(),
		FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FMovieGraphPostProcessPassCustomization::MakeInstance));
	RowGenerator->SetObjects(TArray<UObject*>({ InNode }));

	return RowGenerator;
}

/**
 * Returns true if InWidget, or a widget inside it, is an image that is shown. The size of a widget can't be used to tell, because a
 * widget that is hidden keeps the size it had when it was last shown.
 */
bool HasShownImage(const TSharedRef<SWidget>& InWidget)
{
	if (!InWidget->GetVisibility().IsVisible())
	{
		return false;
	}

	static const FName ImageType(TEXT("SImage"));
	if (InWidget->GetType() == ImageType)
	{
		return true;
	}

	FChildren* Children = InWidget->GetAllChildren();
	for (int32 Index = 0; Children && (Index < Children->Num()); ++Index)
	{
		if (HasShownImage(Children->GetChildAt(Index)))
		{
			return true;
		}
	}

	return false;
}

/**
 * Returns true if the name column of a details row shows the icon for a connected pin, which is the only image that the row of a pass
 * property has there. The row is laid out first, because that is when a widget updates whether it is shown.
 */
bool IsRowConnectionIconShown(const TSharedRef<IDetailTreeNode>& InRow)
{
	const TSharedPtr<SWidget> NameWidget = InRow->CreateNodeWidgets().NameWidget;
	if (!NameWidget.IsValid())
	{
		return false;
	}

	const TSharedRef<SBox> Container = SNew(SBox)
		[
			NameWidget.ToSharedRef()
		];
	Container->SlatePrepass(1.f);

	return HasShownImage(NameWidget.ToSharedRef());
}

/** Flattens a graph and reads the evaluated post-process material passes of a renderer node type in one of its branches. */
template <typename NodeType>
struct TRendererEvaluation
{
	TRendererEvaluation(FAutomationTestBase& InTest, UMovieGraphConfig* InGraph, const FMovieGraphTraversalContext& InContext, const FName InBranchName = UMovieGraphNode::GlobalsPinName)
		: Test(InTest)
	{
		FString FlattenError;
		EvaluatedConfig = InGraph->CreateFlattenedGraph(InContext, FlattenError);
		if (!EvaluatedConfig)
		{
			Test.AddError(FString::Printf(TEXT("Unable to flatten the graph: %s"), *FlattenError));
			return;
		}

		constexpr bool bIncludeCDOs = false;
		constexpr bool bExactMatch = true;
		EvaluatedNode = Cast<NodeType>(EvaluatedConfig->GetSettingForBranch(NodeType::StaticClass(), InBranchName, bIncludeCDOs, bExactMatch));
		if (!EvaluatedNode)
		{
			Test.AddError(FString::Printf(TEXT("The evaluated graph has no %s in branch '%s'"), *NodeType::StaticClass()->GetName(), *InBranchName.ToString()));
		}
	}

	const FMoviePipelinePostProcessPass* FindPass(const FString& InPassName) const
	{
		return EvaluatedNode
			? EvaluatedNode->AdditionalPostProcessMaterials.FindByPredicate([&InPassName](const FMoviePipelinePostProcessPass& Pass) { return Pass.Name == InPassName; })
			: nullptr;
	}

	/** Tests that the evaluated node has a pass named InPassName, with the expected enabled state and material. */
	void TestPass(const FString& InWhat, const FString& InPassName, const bool bInExpectedEnabled, const FString& InExpectedMaterialPath) const
	{
		const FMoviePipelinePostProcessPass* Pass = FindPass(InPassName);
		if (!Test.TestNotNull(FString::Printf(TEXT("%s: pass '%s' exists"), *InWhat, *InPassName), Pass))
		{
			return;
		}

		Test.TestEqual(FString::Printf(TEXT("%s: pass '%s' is enabled"), *InWhat, *InPassName), Pass->bEnabled, bInExpectedEnabled);
		Test.TestEqual(FString::Printf(TEXT("%s: pass '%s' material"), *InWhat, *InPassName), Pass->Material.ToSoftObjectPath().ToString(), InExpectedMaterialPath);
	}

	/** Tests the names of the evaluated passes (see GetExpectedPassName()), in order. */
	void TestPassNames(const FString& InWhat, const TArray<FString>& InExpectedNames) const
	{
		TArray<FString> Names;
		if (EvaluatedNode)
		{
			for (const FMoviePipelinePostProcessPass& Pass : EvaluatedNode->AdditionalPostProcessMaterials)
			{
				Names.Add(GetExpectedPassName(Pass));
			}
		}

		// The names are compared one by one and with their case. Joined names can't tell a list of no names from one name that is empty.
		bool bHasExpectedNames = Names.Num() == InExpectedNames.Num();
		for (int32 Index = 0; bHasExpectedNames && (Index < Names.Num()); ++Index)
		{
			bHasExpectedNames = Names[Index].Equals(InExpectedNames[Index], ESearchCase::CaseSensitive);
		}

		Test.TestTrue(FString::Printf(TEXT("%s: the passes are [%s] (expected [%s])"), *InWhat, *FString::Join(Names, TEXT(", ")), *FString::Join(InExpectedNames, TEXT(", "))),
			bHasExpectedNames);
	}

	FAutomationTestBase& Test;
	UMovieGraphEvaluatedConfig* EvaluatedConfig = nullptr;
	const NodeType* EvaluatedNode = nullptr;
};

using FDeferredEvaluation = TRendererEvaluation<UMovieGraphDeferredRenderPassNode>;

/**
 * Tests that the name of a pass is resolved once when the tokens of a renderer node are resolved: for a node that collected no entries
 * (its own passes are resolved), and for a flattened node that collected the entries of a source node.
 */
template <typename NodeType>
void TestPassNameResolvedOnce(FAutomationTestBase& InTest)
{
	InTest.PushContext(NodeType::StaticClass()->GetName());

	// The pass is one that the test sets, so that the count does not depend on the passes that a node has by default
	const FString PassName = TEXT("resolved_once");
	int32 NumResolutions = 0;
	TFunction<void(FString&)> CountResolutions = [&PassName, &NumResolutions](FString& InName)
	{
		if (InName.Equals(PassName, ESearchCase::CaseSensitive))
		{
			++NumResolutions;
		}
	};

	NodeType* Node = NewObject<NodeType>();
	SetPasses(Node, { MakePass(PassName, DefaultMaterialPath, true) });
	Node->ResolveTokenContainingProperties(CountResolutions, {});
	InTest.TestEqual(TEXT("The name of a pass of a node that collected no entries is resolved once"), NumResolutions, 1);

	NumResolutions = 0;
	NodeType* SourceNode = NewObject<NodeType>();
	NodeType* FlattenedNode = NewObject<NodeType>();
	SetPasses(SourceNode, { MakePass(PassName, DefaultMaterialPath, true) });
	SourceNode->ApplyExposedSubObjectPropertiesForFlattening(FlattenedNode, {});
	FlattenedNode->PostFlatten();
	FlattenedNode->ResolveTokenContainingProperties(CountResolutions, {});
	InTest.TestEqual(TEXT("The name of a collected pass is resolved once"), NumResolutions, 1);

	InTest.PopContext();
}

/** Runs the checks for adding passes that are shared by the renderer node types that have post-process material passes. */
template <typename NodeType>
void TestAdd(FAutomationTestBase& InTest, const FName InGraphName)
{
	const TRendererGraph<NodeType> Fixture = MakeRendererGraph<NodeType>(InGraphName, 2);
	if (!Fixture.IsValid())
	{
		InTest.AddError(TEXT("Unable to create the graph."));
		return;
	}

	// The upstream node defines the passes, and the downstream node has passes of its own
	SetPasses(Fixture.Nodes[1], { MakePass(TEXT("first"), DefaultMaterialPath, true), MakePass(TEXT("second"), WorldGridMaterialPath, true), MakePass(TEXT("third"), DefaultMaterialPath, false) });
	SetPasses(Fixture.Nodes[0], {
		MakePass(TEXT("Third"), WorldGridMaterialPath, true),
		MakePass(TEXT("added"), WorldGridMaterialPath, true),
		MakePass(TEXT("first"), WorldGridMaterialPath, false),
		MakePass(TEXT("not added"), WorldGridMaterialPath, false) });

	// A node that does not change the setting replaces the upstream passes with its own, as it did before nodes could add passes
	TRendererEvaluation<NodeType>(InTest, Fixture.Graph, Fixture.MakeContext()).TestPassNames(
		TEXT("Downstream node replaces by default"), { TEXT("Third"), TEXT("added"), TEXT("first"), TEXT("not added") });

	SetReplace(Fixture.Nodes[0], false);

	const TRendererEvaluation<NodeType> Evaluation(InTest, Fixture.Graph, Fixture.MakeContext());
	Evaluation.TestPassNames(TEXT("Downstream node adds"), { TEXT("first"), TEXT("second"), TEXT("Third"), TEXT("added") });
	Evaluation.TestPass(TEXT("A pass that is not enabled adds nothing"), TEXT("first"), true, DefaultMaterialPath);
	Evaluation.TestPass(TEXT("Upstream pass"), TEXT("second"), true, WorldGridMaterialPath);
	Evaluation.TestPass(TEXT("Pass with the name of an upstream pass (in another case)"), TEXT("Third"), true, WorldGridMaterialPath);
	Evaluation.TestPass(TEXT("Added pass"), TEXT("added"), true, WorldGridMaterialPath);

	// The source nodes are not changed by evaluation
	InTest.TestEqual(TEXT("The node that defines the passes still has three"), Fixture.Nodes[1]->AdditionalPostProcessMaterials.Num(), 3);
	InTest.TestEqual(TEXT("The node that adds passes still has four"), Fixture.Nodes[0]->AdditionalPostProcessMaterials.Num(), 4);
}
}

/**
* 1) Flatten a graph with one Deferred Renderer node that does not set Additional Post Process Materials, and verify it evaluates to its
*    default passes
* 2) Set passes on the node, and verify they evaluate as they are (a pass that is not enabled and two passes with one name are kept),
*    whether or not Replace Post Process Materials is on
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsSingleNodeTest, "VirtualProduction.MovieGraph.PostProcessMaterials.SingleNode", PostProcessMaterialsTestFlags);
bool FMovieGraphPostProcessMaterialsSingleNodeTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FDeferredGraph Fixture = MakeRendererGraph<UMovieGraphDeferredRenderPassNode>("PostProcessMaterialsSingleNodeTest", 1);
	if (!Fixture.IsValid())
	{
		AddError(TEXT("Unable to create the graph."));
		return false;
	}

	UMovieGraphDeferredRenderPassNode* Node = Fixture.Nodes[0];
	TestTrue(TEXT("A new node replaces the passes from other nodes"), Node->bReplacePostProcessMaterials);
	TestFalse(TEXT("A new node does not override the setting"), Node->bOverride_bReplacePostProcessMaterials);

	{
		const FDeferredEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
		Evaluation.TestPassNames(TEXT("Passes not set"), { TEXT("depth"), TEXT("motion") });
		if (TestTrue(TEXT("A new node has passes by default"), Node->AdditionalPostProcessMaterials.IsValidIndex(0)))
		{
			Evaluation.TestPass(TEXT("Passes not set"), TEXT("depth"), false, Node->AdditionalPostProcessMaterials[0].Material.ToSoftObjectPath().ToString());
		}
	}

	SetPasses(Node, { MakePass(TEXT("first"), DefaultMaterialPath, true), MakePass(TEXT("second"), WorldGridMaterialPath, false), MakePass(TEXT("first"), WorldGridMaterialPath, true) });
	for (const bool bReplace : { true, false })
	{
		SetReplace(Node, bReplace);

		const FString What = bReplace ? TEXT("Lone node that replaces") : TEXT("Lone node that adds");
		const FDeferredEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
		Evaluation.TestPassNames(What, { TEXT("first"), TEXT("second"), TEXT("first") });
		Evaluation.TestPass(What, TEXT("second"), false, WorldGridMaterialPath);
	}

	return true;
}

/**
* 1) Set passes on an upstream Deferred Renderer node and on a downstream one, and verify the downstream passes replace the upstream ones
*    by default
* 2) Turn off Replace Post Process Materials on the downstream node, and verify its passes are added to the upstream ones: a pass takes
*    the place of an upstream pass that has its name, and a pass that is not enabled adds nothing
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsAddTest, "VirtualProduction.MovieGraph.PostProcessMaterials.Add", PostProcessMaterialsTestFlags);
bool FMovieGraphPostProcessMaterialsAddTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	TestAdd<UMovieGraphDeferredRenderPassNode>(*this, "PostProcessMaterialsAddTest");

	return true;
}

/**
* 1) Run the Add checks with Path Traced Renderer nodes
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsPathTracerTest, "VirtualProduction.MovieGraph.PostProcessMaterials.PathTracer", PostProcessMaterialsTestFlags);
bool FMovieGraphPostProcessMaterialsPathTracerTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	TestAdd<UMovieGraphPathTracerRenderPassNode>(*this, "PostProcessMaterialsPathTracerTest");

	return true;
}

/**
* 1) Verify Replace Post Process Materials is on by default, has an override and is an advanced property, on both renderer node types
* 2) Set passes on three Deferred Renderer nodes in a chain, and verify only the passes of the downstream node are used (as they were
*    before nodes could add passes)
* 3) Turn the setting off on the downstream node, then on the middle node as well, and verify each then adds its passes to the ones from
*    the nodes upstream of it
* 4) Verify the setting is not used unless it is overridden, that a node that sets no passes replaces nothing, and that a node can replace
*    the passes with none
* 5) Verify a variable connected to the pin of the setting is used in place of the node's own value
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsReplaceTest, "VirtualProduction.MovieGraph.PostProcessMaterials.Replace", PostProcessMaterialsTestFlags);
bool FMovieGraphPostProcessMaterialsReplaceTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FDeferredGraph Fixture = MakeRendererGraph<UMovieGraphDeferredRenderPassNode>("PostProcessMaterialsReplaceTest", 3);
	if (!Fixture.IsValid())
	{
		AddError(TEXT("Unable to create the graph."));
		return false;
	}

	UMovieGraphDeferredRenderPassNode* DownstreamNode = Fixture.Nodes[0];
	UMovieGraphDeferredRenderPassNode* MiddleNode = Fixture.Nodes[1];
	UMovieGraphDeferredRenderPassNode* UpstreamNode = Fixture.Nodes[2];

	for (UClass* NodeClass : { UMovieGraphDeferredRenderPassNode::StaticClass(), UMovieGraphPathTracerRenderPassNode::StaticClass() })
	{
		const FBoolProperty* ReplaceProperty = FindFProperty<FBoolProperty>(NodeClass, GetReplacePinName());
		if (!TestNotNull(FString::Printf(TEXT("%s: has the setting"), *NodeClass->GetName()), ReplaceProperty))
		{
			continue;
		}

		// Without an override, the setting has no override toggle in the details panel and can't be exposed as a pin
		TestNotNull(FString::Printf(TEXT("%s: the setting has an override"), *NodeClass->GetName()), UMovieGraphConfig::FindOverridePropertyForRealProperty(NodeClass, ReplaceProperty));
		TestTrue(FString::Printf(TEXT("%s: the setting is on by default"), *NodeClass->GetName()), ReplaceProperty->GetPropertyValue_InContainer(NodeClass->GetDefaultObject()));
		TestTrue(FString::Printf(TEXT("%s: the setting is an advanced property"), *NodeClass->GetName()), ReplaceProperty->HasAnyPropertyFlags(CPF_AdvancedDisplay));
	}

	SetPasses(UpstreamNode, { MakePass(TEXT("upstream"), DefaultMaterialPath, true) });
	SetPasses(MiddleNode, { MakePass(TEXT("middle"), WorldGridMaterialPath, true), MakePass(TEXT("middle off"), WorldGridMaterialPath, false) });
	SetPasses(DownstreamNode, { MakePass(TEXT("downstream"), DefaultMaterialPath, true) });
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("No node changes the setting"), { TEXT("downstream") });

	SetReplace(DownstreamNode, false);
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Downstream node adds to the middle node, which replaces"), { TEXT("middle"), TEXT("middle off"), TEXT("downstream") });

	SetReplace(MiddleNode, false);
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Downstream and middle nodes add"), { TEXT("upstream"), TEXT("middle"), TEXT("downstream") });

	// The setting is not used unless it is overridden, like the other properties of a node
	MiddleNode->bOverride_bReplacePostProcessMaterials = false;
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Middle node's setting is off but not overridden"), { TEXT("middle"), TEXT("middle off"), TEXT("downstream") });

	// A node only replaces the passes from other nodes with its own, so one that sets no passes has nothing to replace them with
	MiddleNode->bOverride_AdditionalPostProcessMaterials = false;
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Middle node replaces but sets no passes"), { TEXT("upstream"), TEXT("downstream") });
	MiddleNode->bOverride_AdditionalPostProcessMaterials = true;

	// A node that replaces the passes with none leaves none, as overriding the passes with an empty array always did
	SetReplace(DownstreamNode, true);
	SetPasses(DownstreamNode, {});
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Downstream node replaces with no passes"), {});

	// A value supplied to the pin of the setting is used in place of the node's own value, whether or not the setting is overridden
	UMovieGraphVariable* ReplaceVariable = AddBoolVariable(Fixture.Graph, "ReplacePasses", false);
	if (!ReplaceVariable)
	{
		AddError(TEXT("Unable to create the variable."));
		return false;
	}

	SetPasses(DownstreamNode, { MakePass(TEXT("downstream"), DefaultMaterialPath, true) });
	DownstreamNode->bOverride_bReplacePostProcessMaterials = false;
	WireVariableToPin(Fixture.Graph, ReplaceVariable, DownstreamNode, GetReplacePinName());
	TestTrue(TEXT("The setting is exposed as a pin"), IsPinConnected(DownstreamNode, GetReplacePinName()));
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Variable makes the downstream node add"), { TEXT("middle"), TEXT("middle off"), TEXT("downstream") });

	SetReplace(DownstreamNode, false);
	ReplaceVariable->SetValueBool(true);
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Variable makes the downstream node replace"), { TEXT("downstream") });

	return true;
}

/**
* 1) Add a pass with one name on two Deferred Renderer nodes, and verify the downstream pass takes the place of the upstream pass (and of
*    any other pass with the name) where the first one was
* 2) Verify the passes of each node are added to the ones from the nodes upstream of it, and that a node with no passes changes nothing
* 3) Verify a pass with no name is named by its material
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsOrderTest, "VirtualProduction.MovieGraph.PostProcessMaterials.Order", PostProcessMaterialsTestFlags);
bool FMovieGraphPostProcessMaterialsOrderTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FDeferredGraph Fixture = MakeRendererGraph<UMovieGraphDeferredRenderPassNode>("PostProcessMaterialsOrderTest", 3);
	if (!Fixture.IsValid())
	{
		AddError(TEXT("Unable to create the graph."));
		return false;
	}

	UMovieGraphDeferredRenderPassNode* DownstreamNode = Fixture.Nodes[0];
	UMovieGraphDeferredRenderPassNode* MiddleNode = Fixture.Nodes[1];
	UMovieGraphDeferredRenderPassNode* UpstreamNode = Fixture.Nodes[2];
	SetReplace(DownstreamNode, false);
	SetReplace(MiddleNode, false);

	SetPasses(UpstreamNode, { MakePass(TEXT("x"), DefaultMaterialPath, true), MakePass(TEXT("y"), DefaultMaterialPath, true), MakePass(TEXT("x"), DefaultMaterialPath, true) });
	SetPasses(DownstreamNode, { MakePass(TEXT("x"), WorldGridMaterialPath, true) });
	{
		const FDeferredEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
		Evaluation.TestPassNames(TEXT("Downstream pass with the name of upstream passes"), { TEXT("x"), TEXT("y") });
		Evaluation.TestPass(TEXT("Downstream pass with the name of upstream passes"), TEXT("x"), true, WorldGridMaterialPath);
	}

	SetPasses(MiddleNode, { MakePass(TEXT("z"), DefaultMaterialPath, true), MakePass(TEXT("Y"), WorldGridMaterialPath, true) });
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Middle node adds before the downstream node"), { TEXT("x"), TEXT("Y"), TEXT("z") });

	SetPasses(DownstreamNode, {});
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Downstream node has no passes"), { TEXT("x"), TEXT("Y"), TEXT("x"), TEXT("z") });

	// A pass with no name is named by its material
	SetPasses(UpstreamNode, { MakePass(FString(), DefaultMaterialPath, true), MakePass(TEXT("y"), DefaultMaterialPath, true) });
	SetPasses(MiddleNode, { MakePass(FString(), DefaultMaterialPath, true) });
	MiddleNode->AdditionalPostProcessMaterials[0].bHighPrecisionOutput = true;
	{
		const FDeferredEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
		Evaluation.TestPassNames(TEXT("Pass with no name"), { TEXT("DefaultMaterial"), TEXT("y") });

		const FMoviePipelinePostProcessPass* UnnamedPass = Evaluation.FindPass(FString());
		TestTrue(TEXT("Pass with no name is the downstream one"), UnnamedPass && UnnamedPass->bHighPrecisionOutput);
	}

	// The entries of one node don't take each other's place. They all stay, as they do on a node that replaces the upstream passes.
	SetPasses(UpstreamNode, { MakePass(TEXT("x"), DefaultMaterialPath, true), MakePass(TEXT("y"), DefaultMaterialPath, true) });
	SetPasses(MiddleNode, {
		MakePass(TEXT("x"), WorldGridMaterialPath, true),
		MakePass(TEXT("X"), DefaultMaterialPath, true),
		MakePass(TEXT("w"), DefaultMaterialPath, true),
		MakePass(TEXT("w"), WorldGridMaterialPath, true) });
	{
		const FDeferredEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
		Evaluation.TestPassNames(TEXT("Entries of one node that have one name"), { TEXT("x"), TEXT("y"), TEXT("X"), TEXT("w"), TEXT("w") });
		Evaluation.TestPass(TEXT("The first entry takes the place of the upstream pass"), TEXT("x"), true, WorldGridMaterialPath);
	}

	// A pass of a node downstream of that node takes the place of all of them
	SetPasses(DownstreamNode, { MakePass(TEXT("W"), DefaultMaterialPath, true) });
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Downstream pass with the name of two passes of one node"), { TEXT("x"), TEXT("y"), TEXT("X"), TEXT("W") });

	return true;
}

/**
* 1) Set passes on a Deferred Renderer node in the Globals branch, and add a pass to them in a render layer branch
* 2) Verify the layer has the Globals passes and its own, and that the Globals branch and a second layer are not affected
* 3) Set passes in the second layer without changing Replace Post Process Materials, and verify it has none of the Globals passes
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsLayerBranchTest, "VirtualProduction.MovieGraph.PostProcessMaterials.LayerBranch", PostProcessMaterialsTestFlags);
bool FMovieGraphPostProcessMaterialsLayerBranchTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FDeferredGraph Fixture = MakeRendererGraph<UMovieGraphDeferredRenderPassNode>("PostProcessMaterialsLayerBranchTest", 1);
	UMovieGraphOutput* AddingLayer = Fixture.IsValid() ? Fixture.Graph->AddOutput() : nullptr;
	UMovieGraphOutput* OtherLayer = Fixture.IsValid() ? Fixture.Graph->AddOutput() : nullptr;
	if (!AddingLayer || !OtherLayer)
	{
		AddError(TEXT("Unable to create the graph or its branches."));
		return false;
	}

	const FName AddingLayerName(AddingLayer->GetMemberName());
	const FName OtherLayerName(OtherLayer->GetMemberName());
	UMovieGraphDeferredRenderPassNode* GlobalsNode = Fixture.Nodes[0];
	UMovieGraphDeferredRenderPassNode* AddingLayerNode = AddRendererNodes<UMovieGraphDeferredRenderPassNode>(Fixture.Graph, AddingLayerName, 1)[0];
	UMovieGraphDeferredRenderPassNode* OtherLayerNode = AddRendererNodes<UMovieGraphDeferredRenderPassNode>(Fixture.Graph, OtherLayerName, 1)[0];
	if (!AddingLayerNode || !OtherLayerNode)
	{
		AddError(TEXT("Unable to create the layer nodes."));
		return false;
	}

	// Globals is merged in after a layer's own branch, so it is upstream of the layer's nodes
	SetPasses(GlobalsNode, { MakePass(TEXT("globals"), DefaultMaterialPath, true), MakePass(TEXT("globals too"), WorldGridMaterialPath, true) });
	SetPasses(AddingLayerNode, { MakePass(TEXT("layer only"), WorldGridMaterialPath, true) });
	SetReplace(AddingLayerNode, false);

	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext(), AddingLayerName).TestPassNames(TEXT("Layer that adds a pass"), { TEXT("globals"), TEXT("globals too"), TEXT("layer only") });
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext(), OtherLayerName).TestPassNames(TEXT("Layer that sets no passes"), { TEXT("globals"), TEXT("globals too") });
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Globals"), { TEXT("globals"), TEXT("globals too") });

	SetPasses(OtherLayerNode, { MakePass(TEXT("replacement"), DefaultMaterialPath, true) });
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext(), OtherLayerName).TestPassNames(TEXT("Layer that replaces the passes"), { TEXT("replacement") });
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext(), AddingLayerName).TestPassNames(TEXT("Layer that adds a pass, again"), { TEXT("globals"), TEXT("globals too"), TEXT("layer only") });

	return true;
}

/**
* 1) Name a pass with a token on an upstream Deferred Renderer node, and add a pass on a downstream node whose name is the text that the
*    token resolves to
* 2) Verify the pass that is added takes the place of the upstream pass, also when it is the added pass that has the token, and that
*    names that resolve to different text are both kept
* 3) Verify both renderer types resolve the name of a pass exactly once, for a node's own passes and for collected passes
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsTokenNamesTest, "VirtualProduction.MovieGraph.PostProcessMaterials.TokenNames", PostProcessMaterialsTestFlags);
bool FMovieGraphPostProcessMaterialsTokenNamesTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	TestPassNameResolvedOnce<UMovieGraphDeferredRenderPassNode>(*this);
	TestPassNameResolvedOnce<UMovieGraphPathTracerRenderPassNode>(*this);

	const FDeferredGraph Fixture = MakeRendererGraph<UMovieGraphDeferredRenderPassNode>("PostProcessMaterialsTokenNamesTest", 2);
	if (!Fixture.IsValid())
	{
		AddError(TEXT("Unable to create the graph."));
		return false;
	}

	UMovieGraphDeferredRenderPassNode* Node = Fixture.Nodes[0];
	UMovieGraphDeferredRenderPassNode* UpstreamNode = Fixture.Nodes[1];
	SetReplace(Node, false);

	// The nodes are in the Globals branch, so that is the name that {branch_name} resolves to
	const FString BranchName = UMovieGraphNode::GlobalsPinName.ToString();

	SetPasses(UpstreamNode, { MakePass(TEXT("{branch_name}"), DefaultMaterialPath, true), MakePass(TEXT("{branch_name}_other"), DefaultMaterialPath, true) });
	SetPasses(Node, { MakePass(BranchName, WorldGridMaterialPath, true) });
	{
		const FDeferredEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
		Evaluation.TestPassNames(TEXT("Added pass with the name that an upstream token resolves to"), { BranchName, BranchName + TEXT("_other") });
		Evaluation.TestPass(TEXT("Added pass with the name that an upstream token resolves to"), BranchName, true, WorldGridMaterialPath);
	}

	SetPasses(UpstreamNode, { MakePass(BranchName, DefaultMaterialPath, true) });
	SetPasses(Node, { MakePass(TEXT("{branch_name}"), WorldGridMaterialPath, true) });
	{
		const FDeferredEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
		Evaluation.TestPassNames(TEXT("Added pass with a token that resolves to the name of an upstream pass"), { BranchName });
		Evaluation.TestPass(TEXT("Added pass with a token that resolves to the name of an upstream pass"), BranchName, true, WorldGridMaterialPath);
	}

	return true;
}

/**
* 1) Connect a variable to the Condition pin of a Branch node, and to the pin of an exposed property of a Deferred Renderer node
* 2) Verify UMovieGraphNode::ResolveExposedPinValue() resolves the pin of the exposed property, and does not follow a pin that is not
*    the pin of an exposed property
* 3) Expose the Condition pin as a property, and verify resolving it ends without a value (the Branch node leads the pin back to itself)
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsExposedPinTest, "VirtualProduction.MovieGraph.PostProcessMaterials.ExposedPin", PostProcessMaterialsTestFlags);
bool FMovieGraphPostProcessMaterialsExposedPinTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FDeferredGraph Fixture = MakeRendererGraph<UMovieGraphDeferredRenderPassNode>("PostProcessMaterialsExposedPinTest", 1);
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddBoolVariable(Fixture.Graph, "IsOn", true) : nullptr;
	UMovieGraphBranchNode* BranchNode = Variable ? Fixture.Graph->ConstructRuntimeNode<UMovieGraphBranchNode>() : nullptr;
	UMovieGraphVariableNode* VariableNode = BranchNode ? Fixture.Graph->ConstructRuntimeNode<UMovieGraphVariableNode>() : nullptr;
	if (!VariableNode)
	{
		AddError(TEXT("Unable to create the graph, the variable or the nodes."));
		return false;
	}

	const FName ConditionPinName("Condition");
	VariableNode->SetVariable(Variable);
	Fixture.Graph->AddLabeledEdge(VariableNode, FName(Variable->GetMemberName()), BranchNode, ConditionPinName);
	TestTrue(TEXT("The variable is connected to the Condition pin of the Branch node"), IsPinConnected(BranchNode, ConditionPinName));

	FMovieGraphEvaluationContext EvaluationContext;
	EvaluationContext.UserContext = Fixture.MakeContext();

	// Following the Condition pin from the Branch node itself would never end
	FString ResolvedValue;
	TestFalse(TEXT("A pin that is not the pin of an exposed property is not resolved"), BranchNode->ResolveExposedPinValue(ConditionPinName, EvaluationContext, ResolvedValue));

	// A script can make the Condition pin the pin of an exposed property. The Branch node says to follow its own input pin, whichever
	// of its pins is followed, so the pin is followed until it is seen for the second time.
	BranchNode->PromotePropertyToPin(ConditionPinName);
	TestTrue(TEXT("The Condition pin can be made the pin of an exposed property"), IsExposed(BranchNode, ConditionPinName));
	TestFalse(TEXT("A pin that leads back to itself is not resolved"), BranchNode->ResolveExposedPinValue(ConditionPinName, EvaluationContext, ResolvedValue));

	UMovieGraphDeferredRenderPassNode* Node = Fixture.Nodes[0];
	WireVariableToPin(Fixture.Graph, Variable, Node, GetReplacePinName());
	TestTrue(TEXT("The pin of an exposed property is resolved"), Node->ResolveExposedPinValue(GetReplacePinName(), EvaluationContext, ResolvedValue));
	TestTrue(TEXT("The resolved value is the value of the variable"), ResolvedValue.ToBool());

	return true;
}

/**
* 1) Verify a pass with no name is named after its material: the asset, or the material itself if it is inside another object
* 2) Add passes with no name to the passes of an upstream node, and verify materials that have different names in one object are both
*    kept, and that a material takes the place of the upstream material that has its name in another object
* 3) Verify a pass whose material is found through a redirector (a material that was renamed, and the path it had before) is the same
*    pass as one that has the material's own path
* 4) Verify the materials of passes with no name are not loaded when no enabled pass is added to them
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsMaterialNamesTest, "VirtualProduction.MovieGraph.PostProcessMaterials.MaterialNames", PostProcessMaterialsTestFlags);
bool FMovieGraphPostProcessMaterialsMaterialNamesTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FDeferredGraph Fixture = MakeRendererGraph<UMovieGraphDeferredRenderPassNode>("PostProcessMaterialsMaterialNamesTest", 2);
	const FNestedMaterials Materials;
	if (!Fixture.IsValid() || !Materials.IsValid())
	{
		AddError(TEXT("Unable to create the graph or the material instances."));
		return false;
	}

	UMovieGraphDeferredRenderPassNode* Node = Fixture.Nodes[0];
	UMovieGraphDeferredRenderPassNode* UpstreamNode = Fixture.Nodes[1];
	SetReplace(Node, false);

	// The name of a pass is part of the names of the pins that its node offers for the pass
	auto OffersEnabledPin = [](const UMovieGraphDeferredRenderPassNode* InNode, const FString& InPassName)
	{
		return InNode->GetOverrideablePropertyInfo().ContainsByPredicate([PinName = GetEnabledPinName(*InPassName)](const FMovieGraphPropertyInfo& Info)
		{
			return Info.Name == PinName;
		});
	};

	SetPasses(Node, { MakeObjectPass(TEXT("named"), Materials.FirstLeft.Get()), MakePass(FString(), WorldGridMaterialPath, true), MakeObjectPass(FString(), Materials.FirstRight.Get()) });
	TestTrue(TEXT("Pass with a name"), OffersEnabledPin(Node, TEXT("named")));
	TestFalse(TEXT("Pass with a name is not named after its material"), OffersEnabledPin(Node, TEXT("Left")));
	TestTrue(TEXT("Pass named by an asset"), OffersEnabledPin(Node, TEXT("WorldGridMaterial")));
	TestTrue(TEXT("Pass named by a material that is not an asset"), OffersEnabledPin(Node, TEXT("Right")));

	SetPasses(UpstreamNode, { MakeObjectPass(FString(), Materials.FirstLeft.Get()) });
	SetPasses(Node, { MakeObjectPass(FString(), Materials.FirstRight.Get()) });
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Materials with different names in one object"), { TEXT("Left"), TEXT("Right") });

	SetPasses(Node, { MakeObjectPass(FString(), Materials.SecondLeft.Get()) });
	const FDeferredEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
	Evaluation.TestPassNames(TEXT("Materials with one name in different objects"), { TEXT("Left") });
	TestTrue(TEXT("The material of the downstream node takes the place of the upstream one"), Evaluation.EvaluatedNode
		&& (Evaluation.EvaluatedNode->AdditionalPostProcessMaterials.Num() == 1)
		&& (Evaluation.EvaluatedNode->AdditionalPostProcessMaterials[0].Material.Get() == Materials.SecondLeft.Get()));

	// The renderer names a pass with no name after the material that it loads, which is not the name in a path that goes through a
	// redirector. The upstream pass has such a path to the material of the pass that is added, so the added pass takes its place.
	const TStrongObjectPtr<UObjectRedirector> Redirector(NewObject<UObjectRedirector>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UObjectRedirector::StaticClass(), "PostProcessMaterialsTestOldName")));
	Redirector->DestinationObject = LoadObject<UMaterialInterface>(nullptr, WorldGridMaterialPath);

	const FMoviePipelinePostProcessPass RedirectedPass = MakePass(FString(), *Redirector->GetPathName(), true);
	TestTrue(TEXT("The path that goes through the redirector finds the material"), RedirectedPass.Material.LoadSynchronous() == Redirector->DestinationObject);

	SetPasses(UpstreamNode, { RedirectedPass });
	TestTrue(TEXT("The pass is named after the name in that path"), OffersEnabledPin(UpstreamNode, Redirector->GetName()));
	TestFalse(TEXT("The name in that path is not the name of the material"), OffersEnabledPin(UpstreamNode, TEXT("WorldGridMaterial")));
	SetPasses(Node, { MakePass(FString(), WorldGridMaterialPath, true) });
	const FDeferredEvaluation RedirectedEvaluation(*this, Fixture.Graph, Fixture.MakeContext());
	RedirectedEvaluation.TestPassNames(TEXT("A material and the path it had before it was renamed"), { TEXT("WorldGridMaterial") });
	RedirectedEvaluation.TestPass(TEXT("The pass that was added is used"), FString(), true, WorldGridMaterialPath);

	// Materials are only loaded to match the passes that a node adds. This material doesn't exist, so nothing is loaded, but each
	// attempt to load it is counted. Its name is new each time, so that the count doesn't depend on attempts that were made before.
	const FString MissingMaterialName = FString::Printf(TEXT("PostProcessMaterialsTestMissing_%s"), *FGuid::NewGuid().ToString());
	const FString MissingMaterialPath = FString::Printf(TEXT("/Engine/EngineMaterials/%s.%s"), *MissingMaterialName, *MissingMaterialName);
	FPackageLoadCounter LoadAttempts(MissingMaterialName);

	SetPasses(UpstreamNode, { MakePass(TEXT("upstream"), DefaultMaterialPath, true) });
	SetPasses(Node, { MakePass(FString(), *MissingMaterialPath, false), MakePass(TEXT("named"), DefaultMaterialPath, true) });
	SetReplace(Node, true);
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("A node that replaces the upstream passes"), { MissingMaterialName, TEXT("named") });
	TestEqual(TEXT("The materials of a node that replaces the upstream passes are not loaded"), LoadAttempts.GetNumLoads(), 0);

	SetPasses(UpstreamNode, { MakePass(FString(), *MissingMaterialPath, false) });
	SetPasses(Node, { MakePass(TEXT("not added"), DefaultMaterialPath, false) });
	SetReplace(Node, false);
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("A node that adds no enabled pass"), { MissingMaterialName });
	TestEqual(TEXT("The upstream materials are not loaded if no enabled pass is added to them"), LoadAttempts.GetNumLoads(), 0);

	// The pass that is added is matched against the upstream passes, so the upstream material is loaded for its name
	SetPasses(Node, { MakePass(TEXT("added"), DefaultMaterialPath, true) });
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("A node that adds an enabled pass"), { MissingMaterialName, TEXT("added") });
	TestTrue(TEXT("The upstream material is loaded to match a pass that is added"), LoadAttempts.GetNumLoads() > 0);

	return true;
}

/**
* 1) Verify Additional Post Process Materials can be exposed as a pin that carries one pass
* 2) Connect a variable that holds a pass to the pin of a node downstream of a node that sets passes, and verify the pass from the
*    variable replaces them by default
* 3) Turn off Replace Post Process Materials on the node, and verify the pass is added to the upstream passes instead
* 4) Override the variable on the job with another pass (which has an image operator), and with a pass that is not enabled, and verify
*    the job's value is used until the override is disabled
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsPassesPinTest, "VirtualProduction.MovieGraph.PostProcessMaterials.PassesPin", PostProcessMaterialsTestFlags);
bool FMovieGraphPostProcessMaterialsPassesPinTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FDeferredGraph Fixture = MakeRendererGraph<UMovieGraphDeferredRenderPassNode>("PostProcessMaterialsPassesPinTest", 2);
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddPassVariable(Fixture.Graph, "ExtraPass", MakePass(TEXT("from variable"), DefaultMaterialPath, true)) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph or the variable."));
		return false;
	}

	UMovieGraphDeferredRenderPassNode* Node = Fixture.Nodes[0];
	UMovieGraphDeferredRenderPassNode* UpstreamNode = Fixture.Nodes[1];
	SetPasses(UpstreamNode, { MakePass(TEXT("base"), DefaultMaterialPath, true), MakePass(TEXT("other"), WorldGridMaterialPath, true) });

	const TArray<FMovieGraphPropertyInfo> OverrideableInfos = Node->GetOverrideablePropertyInfo();
	const FMovieGraphPropertyInfo* PassesInfo = OverrideableInfos.FindByPredicate([](const FMovieGraphPropertyInfo& Info) { return Info.Name == GetPassesPinName(); });
	if (TestNotNull(TEXT("Additional Post Process Materials is overrideable"), PassesInfo))
	{
		TestEqual(TEXT("The pin carries a struct"), PassesInfo->ValueType, EMovieGraphValueType::Struct);
		TestTrue(TEXT("The pin's struct is a pass"), PassesInfo->ValueTypeObject.Get() == FMoviePipelinePostProcessPass::StaticStruct());
	}

	// The pin's value is used whether or not the node overrides its own passes, the same as for other properties
	SetPasses(Node, { MakePass(TEXT("from node"), WorldGridMaterialPath, true) });
	const UMovieGraphVariableNode* VariableNode = WireVariableToPin(Fixture.Graph, Variable, Node, GetPassesPinName());
	TestTrue(TEXT("The variable is connected to the pin"), VariableNode && VariableNode->GetFirstConnectedOutputPin());
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Variable default"), { TEXT("from variable") });

	Node->bOverride_AdditionalPostProcessMaterials = false;
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Passes not overridden on the node"), { TEXT("from variable") });

	SetReplace(Node, false);
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Node adds its passes"), { TEXT("base"), TEXT("other"), TEXT("from variable") });

	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments))
	{
		return false;
	}

	FMoviePipelinePostProcessPass JobPass = MakePass(TEXT("from job"), WorldGridMaterialPath, true);
	JobPass.Operators.Add(NewObject<UMovieGraphImageOperator_Reciprocal>(JobAssignments));
	TestTrue(TEXT("The job override value is set"), JobAssignments->SetValueStruct(Variable, FConstStructView::Make(JobPass)));
	JobAssignments->SetVariableAssignmentEnableState(Variable, true);

	{
		const FDeferredEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
		Evaluation.TestPassNames(TEXT("Job adds a pass"), { TEXT("base"), TEXT("other"), TEXT("from job") });

		const FMoviePipelinePostProcessPass* EvaluatedJobPass = Evaluation.FindPass(TEXT("from job"));
		TestTrue(TEXT("The pass from the job has its image operator"), EvaluatedJobPass && (EvaluatedJobPass->Operators.Num() == 1)
			&& EvaluatedJobPass->Operators[0] && EvaluatedJobPass->Operators[0]->IsA<UMovieGraphImageOperator_Reciprocal>());
	}

	// A pass that is not enabled adds nothing, so a job can leave the pass out
	TestTrue(TEXT("The job override value is set to a pass that is not enabled"), JobAssignments->SetValueStruct(Variable, FConstStructView::Make(MakePass(TEXT("from job"), WorldGridMaterialPath, false))));
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Job leaves the pass out"), { TEXT("base"), TEXT("other") });

	JobAssignments->SetVariableAssignmentEnableState(Variable, false);
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Job override disabled"), { TEXT("base"), TEXT("other"), TEXT("from variable") });

	return true;
}

/**
* 1) Get the overrideable properties of a Deferred Renderer node whose passes are two named ones, one named by its material, and one with
*    no name
* 2) Verify none of the pass properties are listed until the node overrides its passes; then the properties that hold a single value are
*    listed for the three named passes (with their value types and menu/promotion names), and their names and operators are not
* 3) Verify the pin name helper builds the names that are saved in graphs
* 4) Verify a pass whose name has characters that a variable name can't have is promoted to a variable with a valid name
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsOverrideableListTest, "VirtualProduction.MovieGraph.PostProcessMaterials.OverrideableList", PostProcessMaterialsTestFlags);
bool FMovieGraphPostProcessMaterialsOverrideableListTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FDeferredGraph Fixture = MakeRendererGraph<UMovieGraphDeferredRenderPassNode>("PostProcessMaterialsOverrideableListTest", 1);
	if (!Fixture.IsValid())
	{
		AddError(TEXT("Unable to create the graph."));
		return false;
	}

	UMovieGraphDeferredRenderPassNode* Node = Fixture.Nodes[0];
	Node->AdditionalPostProcessMaterials = {
		MakePass(TEXT("first"), DefaultMaterialPath, true),
		MakePass(TEXT("second pass"), WorldGridMaterialPath, false),
		MakePass(FString(), WorldGridMaterialPath, true),
		FMoviePipelinePostProcessPass() };

	auto GetPassInfos = [Node]() -> TArray<FMovieGraphPropertyInfo>
	{
		return Node->GetOverrideablePropertyInfo().FilterByPredicate([](const FMovieGraphPropertyInfo& Info)
		{
			return Info.Name.ToString().StartsWith(TEXT("PostProcessMaterial_"));
		});
	};

	TestEqual(TEXT("No pass properties are offered while the node does not override its passes"), GetPassInfos().Num(), 0);

	Node->bOverride_AdditionalPostProcessMaterials = true;
	const TArray<FMovieGraphPropertyInfo> PassInfos = GetPassInfos();
	TestEqual(TEXT("Five properties are offered for each of the three named passes"), PassInfos.Num(), 15);

	auto FindInfo = [&PassInfos](const FName InName) -> const FMovieGraphPropertyInfo*
	{
		return PassInfos.FindByPredicate([InName](const FMovieGraphPropertyInfo& Info) { return Info.Name == InName; });
	};

	// A menu name has the name of the pass and the display name of the property, which depends on the language of the editor
	const FString EnabledDisplayName = FindFProperty<FProperty>(FMoviePipelinePostProcessPass::StaticStruct(), GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, bEnabled))
		->GetDisplayNameText().ToString();

	if (const FMovieGraphPropertyInfo* EnabledInfo = FindInfo("PostProcessMaterial_first_bEnabled"); TestNotNull(TEXT("Enabled is offered"), EnabledInfo))
	{
		const FString EnabledMenuName = EnabledInfo->ContextMenuName.ToString();
		TestEqual(TEXT("Enabled is a bool"), EnabledInfo->ValueType, EMovieGraphValueType::Bool);
		TestTrue(TEXT("Enabled is a dynamic property"), EnabledInfo->bIsDynamicProperty);
		TestTrue(TEXT("Enabled menu name has the names of the pass and the property"),
			EnabledMenuName.Contains(TEXT("first"), ESearchCase::CaseSensitive) && EnabledMenuName.Contains(EnabledDisplayName, ESearchCase::CaseSensitive));
		TestEqual(TEXT("Enabled promotion name"), EnabledInfo->PromotionName, FName("firstEnabled"));
	}

	if (const FMovieGraphPropertyInfo* MaterialInfo = FindInfo("PostProcessMaterial_second pass_Material"); TestNotNull(TEXT("Material is offered"), MaterialInfo))
	{
		TestEqual(TEXT("Material is a soft object"), MaterialInfo->ValueType, EMovieGraphValueType::SoftObject);
		TestTrue(TEXT("Material is a material"), MaterialInfo->ValueTypeObject.Get() == UMaterialInterface::StaticClass());
	}

	if (const FMovieGraphPropertyInfo* OutputsInfo = FindInfo("PostProcessMaterial_WorldGridMaterial_OperatorOutputs"); TestNotNull(TEXT("Operator Outputs of a pass named by its material is offered"), OutputsInfo))
	{
		TestEqual(TEXT("Operator Outputs is an enum"), OutputsInfo->ValueType, EMovieGraphValueType::Enum);
		TestTrue(TEXT("Operator Outputs enum"), OutputsInfo->ValueTypeObject.Get() == StaticEnum<EMovieGraphImageOperatorOutputs>());
	}

	TestNotNull(TEXT("High precision is offered"), FindInfo("PostProcessMaterial_first_bHighPrecisionOutput"));
	TestNotNull(TEXT("Lossless compression is offered"), FindInfo("PostProcessMaterial_first_bUseLosslessCompression"));
	TestNull(TEXT("Name is not offered"), FindInfo("PostProcessMaterial_first_Name"));
	TestNull(TEXT("Operators is not offered"), FindInfo("PostProcessMaterial_first_Operators"));

	TestEqual(TEXT("Pin name helper"), UMovieGraphImagePassBaseNode::GetPostProcessMaterialPinName(TEXT("first"), GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, bEnabled)), GetEnabledPinName(TEXT("first")));
	TestEqual(TEXT("Pin name helper"), UMovieGraphImagePassBaseNode::GetPostProcessMaterialPinName(TEXT("first"), GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, Material)), GetMaterialPinName(TEXT("first")));

	// The pin and the menu keep the name of the pass. The variable that the property is promoted to is named without the characters that
	// a variable name can't have.
	Node->AdditionalPostProcessMaterials = { MakePass(TEXT("Hero's \"Depth\", v_2"), DefaultMaterialPath, true) };
	const TArray<FMovieGraphPropertyInfo> PunctuatedInfos = GetPassInfos();
	const FMovieGraphPropertyInfo* PunctuatedInfo = PunctuatedInfos.FindByPredicate([](const FMovieGraphPropertyInfo& Info)
	{
		return Info.Name == GetEnabledPinName(TEXT("Hero's \"Depth\", v_2"));
	});
	if (TestNotNull(TEXT("Enabled of a pass with punctuation in its name is offered"), PunctuatedInfo))
	{
		const FString PunctuatedMenuName = PunctuatedInfo->ContextMenuName.ToString();
		TestTrue(TEXT("Punctuated menu name has the names of the pass and the property"),
			PunctuatedMenuName.Contains(TEXT("Hero's \"Depth\", v_2"), ESearchCase::CaseSensitive) && PunctuatedMenuName.Contains(EnabledDisplayName, ESearchCase::CaseSensitive));
		TestEqual(TEXT("Punctuated promotion name"), PunctuatedInfo->PromotionName.ToString(), FString(TEXT("HerosDepthv_2Enabled")));

		const UMovieGraphVariable* PromotedVariable = Fixture.Graph->AddVariable(PunctuatedInfo->PromotionName);
		TestEqual(TEXT("A variable can have the promotion name"), PromotedVariable ? PromotedVariable->GetMemberName() : FString(), FString(TEXT("HerosDepthv_2Enabled")));
	}

	return true;
}

/**
* 1) Expose Enabled and Material of a pass as pins on a Deferred Renderer node, and verify pins with the right types are created
* 2) Connect variables to them, and verify the evaluated pass has the variables' values (the source node is not changed)
* 3) Override the Enabled variable on the job, and verify the job's value is used until the override is disabled
* 4) Turn off Replace Post Process Materials on the node, and verify its pass is added to the passes from an upstream node only while the
*    variable is on
* 5) Verify the pins are not applied while the node does not override its passes
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsPropertyPinsTest, "VirtualProduction.MovieGraph.PostProcessMaterials.PropertyPins", PostProcessMaterialsTestFlags);
bool FMovieGraphPostProcessMaterialsPropertyPinsTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FDeferredGraph Fixture = MakeRendererGraph<UMovieGraphDeferredRenderPassNode>("PostProcessMaterialsPropertyPinsTest", 2);
	UMovieGraphVariable* EnabledVariable = Fixture.IsValid() ? AddBoolVariable(Fixture.Graph, "IsPassEnabled", false) : nullptr;
	UMovieGraphVariable* MaterialVariable = Fixture.IsValid() ? AddMaterialVariable(Fixture.Graph, "PassMaterial", WorldGridMaterialPath) : nullptr;
	if (!EnabledVariable || !MaterialVariable)
	{
		AddError(TEXT("Unable to create the graph or its variables."));
		return false;
	}

	UMovieGraphDeferredRenderPassNode* Node = Fixture.Nodes[0];
	UMovieGraphDeferredRenderPassNode* UpstreamNode = Fixture.Nodes[1];
	SetPasses(Node, { MakePass(TEXT("pass"), DefaultMaterialPath, true), MakePass(TEXT("other"), DefaultMaterialPath, true) });

	WireVariableToPin(Fixture.Graph, EnabledVariable, Node, GetEnabledPinName(TEXT("pass")));
	WireVariableToPin(Fixture.Graph, MaterialVariable, Node, GetMaterialPinName(TEXT("pass")));

	const UMovieGraphPin* EnabledPin = Node->GetInputPin(GetEnabledPinName(TEXT("pass")));
	const UMovieGraphPin* MaterialPin = Node->GetInputPin(GetMaterialPinName(TEXT("pass")));
	if (TestNotNull(TEXT("Enabled pin exists"), EnabledPin) && TestNotNull(TEXT("Material pin exists"), MaterialPin))
	{
		TestEqual(TEXT("Enabled pin type"), EnabledPin->Properties.Type, EMovieGraphValueType::Bool);
		TestEqual(TEXT("Material pin type"), MaterialPin->Properties.Type, EMovieGraphValueType::SoftObject);
		TestTrue(TEXT("Enabled pin is connected"), EnabledPin->IsConnected());
		TestTrue(TEXT("Material pin is connected"), MaterialPin->IsConnected());
	}

	{
		const FDeferredEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
		Evaluation.TestPass(TEXT("Variable defaults"), TEXT("pass"), false, WorldGridMaterialPath);
		Evaluation.TestPass(TEXT("Pass with no pins"), TEXT("other"), true, DefaultMaterialPath);
	}

	TestTrue(TEXT("The source node keeps its own values"), Node->AdditionalPostProcessMaterials[0].bEnabled
		&& (Node->AdditionalPostProcessMaterials[0].Material.ToSoftObjectPath().ToString() == DefaultMaterialPath));

	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments))
	{
		return false;
	}

	JobAssignments->SetValueBool(EnabledVariable, true);
	JobAssignments->SetVariableAssignmentEnableState(EnabledVariable, true);
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPass(TEXT("Job turns the pass on"), TEXT("pass"), true, WorldGridMaterialPath);

	// A pass that is not enabled adds nothing to the upstream passes. So the variable adds the pass.
	SetPasses(UpstreamNode, { MakePass(TEXT("base"), DefaultMaterialPath, true) });
	SetReplace(Node, false);
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Job adds the pass"), { TEXT("base"), TEXT("pass"), TEXT("other") });

	JobAssignments->SetVariableAssignmentEnableState(EnabledVariable, false);
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Job override disabled"), { TEXT("base"), TEXT("other") });

	EnabledVariable->SetValueBool(true);
	Node->bOverride_AdditionalPostProcessMaterials = false;
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPassNames(TEXT("Passes not overridden on the node"), { TEXT("base") });

	return true;
}

/**
* 1) Expose and connect the Enabled pin of a pass, rename the pass the way the details panel does, and verify the pin follows it and stays
*    connected
* 2) Change the material of a pass that is named by its material, and verify its pin follows it as well
* 3) Remove a pass, and verify its pin is removed and the pins of the other passes are kept
* 4) Stop overriding the passes, and verify an exposed pin is still listed as overrideable
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsRenameAndRemoveTest, "VirtualProduction.MovieGraph.PostProcessMaterials.RenameAndRemove", PostProcessMaterialsTestFlags);
bool FMovieGraphPostProcessMaterialsRenameAndRemoveTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FDeferredGraph Fixture = MakeRendererGraph<UMovieGraphDeferredRenderPassNode>("PostProcessMaterialsRenameAndRemoveTest", 1);
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddBoolVariable(Fixture.Graph, "IsPassEnabled", false) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph or the variable."));
		return false;
	}

	UMovieGraphDeferredRenderPassNode* Node = Fixture.Nodes[0];
	SetPasses(Node, { MakePass(TEXT("old"), DefaultMaterialPath, true), MakePass(FString(), DefaultMaterialPath, true), MakePass(TEXT("kept"), DefaultMaterialPath, true) });

	WireVariableToPin(Fixture.Graph, Variable, Node, GetEnabledPinName(TEXT("old")));
	Node->PromotePropertyToPin(GetEnabledPinName(TEXT("DefaultMaterial")));
	Node->PromotePropertyToPin(GetEnabledPinName(TEXT("kept")));

	ChangePassesLikeDetailsPanel(Node, GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, Name), EPropertyChangeType::ValueSet,
		[](TArray<FMoviePipelinePostProcessPass>& InOutPasses) { InOutPasses[0].Name = TEXT("new"); });

	TestFalse(TEXT("Rename: the old pin is gone"), IsExposed(Node, GetEnabledPinName(TEXT("old"))));
	TestTrue(TEXT("Rename: the new pin is exposed"), IsExposed(Node, GetEnabledPinName(TEXT("new"))));
	TestTrue(TEXT("Rename: the new pin is still connected"), IsPinConnected(Node, GetEnabledPinName(TEXT("new"))));
	FDeferredEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestPass(TEXT("Rename: the variable still drives the pass"), TEXT("new"), false, DefaultMaterialPath);

	ChangePassesLikeDetailsPanel(Node, GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, Material), EPropertyChangeType::ValueSet,
		[](TArray<FMoviePipelinePostProcessPass>& InOutPasses) { InOutPasses[1].Material = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(WorldGridMaterialPath)); });

	TestFalse(TEXT("Material change: the pin of the old material name is gone"), IsExposed(Node, GetEnabledPinName(TEXT("DefaultMaterial"))));
	TestTrue(TEXT("Material change: the pin of the new material name is exposed"), IsExposed(Node, GetEnabledPinName(TEXT("WorldGridMaterial"))));
	TestTrue(TEXT("Material change: the pin of a pass with a name is kept"), IsExposed(Node, GetEnabledPinName(TEXT("new"))));

	ChangePassesLikeDetailsPanel(Node, NAME_None, EPropertyChangeType::ArrayRemove,
		[](TArray<FMoviePipelinePostProcessPass>& InOutPasses) { InOutPasses.RemoveAt(0); });

	TestFalse(TEXT("Entry removed: its pin is gone"), IsExposed(Node, GetEnabledPinName(TEXT("new"))));
	TestNull(TEXT("Entry removed: its pin object is gone"), Node->GetInputPin(GetEnabledPinName(TEXT("new"))));
	TestTrue(TEXT("Entry removed: the pins of the other passes are kept"), IsExposed(Node, GetEnabledPinName(TEXT("WorldGridMaterial"))) && IsExposed(Node, GetEnabledPinName(TEXT("kept"))));

	Node->bOverride_AdditionalPostProcessMaterials = false;
	const bool bIsStillOverrideable = Node->GetOverrideablePropertyInfo().ContainsByPredicate([](const FMovieGraphPropertyInfo& Info) { return Info.Name == GetEnabledPinName(TEXT("kept")); });
	TestTrue(TEXT("Passes not overridden: an exposed pin is still overrideable"), bIsStillOverrideable);

	// Entries with one name share their pins, which are labeled with the name of the first of them. A change of case in a later entry
	// keeps the label, so the exposed property stays the one that the node offers.
	SetPasses(Node, { MakePass(TEXT("Shared"), DefaultMaterialPath, true), MakePass(TEXT("Shared"), WorldGridMaterialPath, true) });
	Node->PromotePropertyToPin(GetEnabledPinName(TEXT("Shared")));
	ChangePassesLikeDetailsPanel(Node, GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, Name), EPropertyChangeType::ValueSet,
		[](TArray<FMoviePipelinePostProcessPass>& InOutPasses) { InOutPasses[1].Name = TEXT("SHARED"); });

	const TArray<FMovieGraphPropertyInfo> ExposedInfos = Node->GetExposedProperties();
	const TArray<FMovieGraphPropertyInfo> OverrideableInfos = Node->GetOverrideablePropertyInfo();
	const FMovieGraphPropertyInfo* SharedInfo = ExposedInfos.FindByPredicate([](const FMovieGraphPropertyInfo& Info) { return Info.Name == GetEnabledPinName(TEXT("Shared")); });
	TestTrue(TEXT("Case change in a later entry: the exposed property is the one that the node offers"), SharedInfo && OverrideableInfos.Contains(*SharedInfo));

	return true;
}

/**
* 1) Build the details rows of a Deferred Renderer node with the graph editor's customizations
* 2) Verify a pass has a row for each of its properties
* 3) Connect a variable to the Enabled pin of a pass, and verify the row is disabled, its value is hidden and the icon for the connection
*    is shown while the pin is connected
* 4) Verify a row shows no icon if its property has no pin, or its pin is not connected
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsDetailsPanelTest, "VirtualProduction.MovieGraph.PostProcessMaterials.DetailsPanel", PostProcessMaterialsTestFlags);
bool FMovieGraphPostProcessMaterialsDetailsPanelTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Skipped: this test needs Slate."));
		return true;
	}

	const FDeferredGraph Fixture = MakeRendererGraph<UMovieGraphDeferredRenderPassNode>("PostProcessMaterialsDetailsPanelTest", 1);
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddBoolVariable(Fixture.Graph, "IsPassEnabled", true) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph or the variable."));
		return false;
	}

	UMovieGraphDeferredRenderPassNode* Node = Fixture.Nodes[0];
	SetPasses(Node, { MakePass(TEXT("pass"), DefaultMaterialPath, true) });
	UMovieGraphVariableNode* VariableNode = WireVariableToPin(Fixture.Graph, Variable, Node, GetEnabledPinName(TEXT("pass")));

	const TSharedRef<IPropertyRowGenerator> RowGenerator = MakeNodeRowGenerator(Node);

	constexpr int32 PassIndex = 0;
	for (const FName PropertyName : {
		GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, Name),
		GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, bEnabled),
		GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, Material),
		GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, bHighPrecisionOutput),
		GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, bUseLosslessCompression),
		GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, Operators),
		GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, OperatorOutputs) })
	{
		TestTrue(FString::Printf(TEXT("'%s' has a row"), *PropertyName.ToString()), FindPassPropertyRow(RowGenerator, PassIndex, PropertyName).IsValid());
	}

	const TSharedPtr<IDetailTreeNode> EnabledRow = FindPassPropertyRow(RowGenerator, PassIndex, GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, bEnabled));
	const TSharedPtr<IDetailTreeNode> MaterialRow = FindPassPropertyRow(RowGenerator, PassIndex, GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, Material));
	if (!EnabledRow.IsValid() || !MaterialRow.IsValid())
	{
		return false;
	}

	TestFalse(TEXT("Connected pin: the row is disabled"), IsRowValueEnabled(EnabledRow.ToSharedRef()));
	TestFalse(TEXT("Connected pin: the value is hidden"), IsRowValueShown(EnabledRow.ToSharedRef()));
	TestTrue(TEXT("Property with no pin: the row is enabled"), IsRowValueEnabled(MaterialRow.ToSharedRef()));
	TestTrue(TEXT("Property with no pin: the value is shown"), IsRowValueShown(MaterialRow.ToSharedRef()));
	TestTrue(TEXT("Connected pin: the icon for the connection is shown"), IsRowConnectionIconShown(EnabledRow.ToSharedRef()));
	TestFalse(TEXT("Property with no pin: no icon is shown"), IsRowConnectionIconShown(MaterialRow.ToSharedRef()));

	Fixture.Graph->RemoveLabeledEdge(VariableNode, FName(Variable->GetMemberName()), Node, GetEnabledPinName(TEXT("pass")));
	TestTrue(TEXT("Disconnected pin: the row is enabled"), IsRowValueEnabled(EnabledRow.ToSharedRef()));
	TestTrue(TEXT("Disconnected pin: the value is shown"), IsRowValueShown(EnabledRow.ToSharedRef()));
	TestFalse(TEXT("Disconnected pin: no icon is shown"), IsRowConnectionIconShown(EnabledRow.ToSharedRef()));

	return true;
}

/**
 * Waits for a row generator to make its rows again, which it does on a later tick than the one it is asked on. Then verifies the row for
 * the Enabled property of the first pass is locked by its pin, which was connected after the rows were first made.
 */
class FVerifyPassRowLockedAfterRefreshCommand final : public IAutomationLatentCommand
{
public:
	FVerifyPassRowLockedAfterRefreshCommand(FAutomationTestBase& InTest, UMovieGraphConfig* InGraph, const TSharedRef<IPropertyRowGenerator>& InRowGenerator, const TSharedRef<int32>& InNumRefreshes)
		: Test(InTest)
		, Graph(InGraph)
		, RowGenerator(InRowGenerator)
		, NumRefreshes(InNumRefreshes)
	{
	}

	virtual bool Update() override
	{
		constexpr int32 MaxNumUpdates = 120;
		if ((*NumRefreshes == 0) && (++NumUpdates < MaxNumUpdates))
		{
			return false;
		}

		Test.TestTrue(TEXT("Promoting a pass property to a pin rebuilds the rows"), *NumRefreshes > 0);

		const TSharedPtr<IDetailTreeNode> EnabledRow = FindPassPropertyRow(RowGenerator, 0, GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, bEnabled));
		if (Test.TestTrue(TEXT("After the rebuild: the pass has its Enabled row"), EnabledRow.IsValid()))
		{
			Test.TestTrue(TEXT("After the rebuild: the icon for the connection is shown"), IsRowConnectionIconShown(EnabledRow.ToSharedRef()));
			Test.TestFalse(TEXT("After the rebuild: the value is hidden"), IsRowValueShown(EnabledRow.ToSharedRef()));
		}

		return true;
	}

private:
	FAutomationTestBase& Test;

	/** The rows are for a node of this graph, which nothing else keeps alive until they are checked. */
	TStrongObjectPtr<UMovieGraphConfig> Graph;

	TSharedRef<IPropertyRowGenerator> RowGenerator;
	TSharedRef<int32> NumRefreshes;
	int32 NumUpdates = 0;
};

/**
 * Tells the editor that an undo or redo has happened, then waits for a row generator to make its rows again. Undo and redo change the
 * pins of a node without telling the node, so the rows of its passes must be rebuilt after them.
 */
class FVerifyPassRowsRebuiltAfterUndoCommand final : public IAutomationLatentCommand
{
public:
	FVerifyPassRowsRebuiltAfterUndoCommand(FAutomationTestBase& InTest, UMovieGraphConfig* InGraph, const TSharedRef<IPropertyRowGenerator>& InRowGenerator, const TSharedRef<int32>& InNumRefreshes)
		: Test(InTest)
		, Graph(InGraph)
		, RowGenerator(InRowGenerator)
		, NumRefreshes(InNumRefreshes)
	{
	}

	virtual bool Update() override
	{
		if (NumRefreshesBeforeUndo == INDEX_NONE)
		{
			NumRefreshesBeforeUndo = *NumRefreshes;
			FEditorDelegates::PostUndoRedo.Broadcast(TConstArrayView<UObject*>());
			return false;
		}

		constexpr int32 MaxNumUpdates = 120;
		if ((*NumRefreshes == NumRefreshesBeforeUndo) && (++NumUpdates < MaxNumUpdates))
		{
			return false;
		}

		Test.TestTrue(TEXT("Undo and redo rebuild the rows"), *NumRefreshes > NumRefreshesBeforeUndo);
		return true;
	}

private:
	FAutomationTestBase& Test;

	/** The rows are for a node of this graph, which nothing else keeps alive until they are checked. */
	TStrongObjectPtr<UMovieGraphConfig> Graph;

	TSharedRef<IPropertyRowGenerator> RowGenerator;
	TSharedRef<int32> NumRefreshes;
	int32 NumRefreshesBeforeUndo = INDEX_NONE;
	int32 NumUpdates = 0;
};

/**
* 1) Build the details rows of a Deferred Renderer node whose pass has no pins, and verify its Enabled row shows no connection
* 2) Promote Enabled to a pin and connect a variable to it, as the node's context menu and the graph do (not through the details panel)
* 3) Verify the rows are rebuilt, and that the Enabled row then shows that its pin is connected
* 4) Verify the rows are rebuilt again after an undo or redo
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphPostProcessMaterialsPinRefreshTest, "VirtualProduction.MovieGraph.PostProcessMaterials.PinRefresh", PostProcessMaterialsTestFlags);
bool FMovieGraphPostProcessMaterialsPinRefreshTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Skipped: this test needs Slate."));
		return true;
	}

	const FDeferredGraph Fixture = MakeRendererGraph<UMovieGraphDeferredRenderPassNode>("PostProcessMaterialsPinRefreshTest", 1);
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddBoolVariable(Fixture.Graph, "IsPassEnabled", true) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph or the variable."));
		return false;
	}

	UMovieGraphDeferredRenderPassNode* Node = Fixture.Nodes[0];
	SetPasses(Node, { MakePass(TEXT("pass"), DefaultMaterialPath, true) });

	const TSharedRef<IPropertyRowGenerator> RowGenerator = MakeNodeRowGenerator(Node);
	const TSharedPtr<IDetailTreeNode> EnabledRow = FindPassPropertyRow(RowGenerator, 0, GET_MEMBER_NAME_CHECKED(FMoviePipelinePostProcessPass, bEnabled));
	if (!TestTrue(TEXT("The pass has its Enabled row"), EnabledRow.IsValid()))
	{
		return false;
	}

	TestFalse(TEXT("No pin: no icon is shown"), IsRowConnectionIconShown(EnabledRow.ToSharedRef()));
	TestTrue(TEXT("No pin: the value is shown"), IsRowValueShown(EnabledRow.ToSharedRef()));

	const TSharedRef<int32> NumRefreshes = MakeShared<int32>(0);
	RowGenerator->OnRowsRefreshed().AddLambda([NumRefreshes]()
	{
		++(*NumRefreshes);
	});

	WireVariableToPin(Fixture.Graph, Variable, Node, GetEnabledPinName(TEXT("pass")));

	ADD_LATENT_AUTOMATION_COMMAND(FVerifyPassRowLockedAfterRefreshCommand(*this, Fixture.Graph, RowGenerator, NumRefreshes));
	ADD_LATENT_AUTOMATION_COMMAND(FVerifyPassRowsRebuiltAfterUndoCommand(*this, Fixture.Graph, RowGenerator, NumRefreshes));

	return true;
}
}

#endif // WITH_DEV_AUTOMATION_TESTS
