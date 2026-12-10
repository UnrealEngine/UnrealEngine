// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MovieGraphModifierPromotionTests.h"

// The test modifier class is reflected in every build, so it is defined outside of WITH_DEV_AUTOMATION_TESTS
void UDEPRECATED_MovieGraphTestCustomModifier::ApplyModifier(const UWorld* World)
{
}

void UDEPRECATED_MovieGraphTestCustomModifier::UndoModifier()
{
}

FText UDEPRECATED_MovieGraphTestCustomModifier::GetModifierName()
{
	return INVTEXT("Test Custom");
}

void UDEPRECATED_MovieGraphTestCollisionModifier::ApplyModifier(const UWorld* World)
{
}

void UDEPRECATED_MovieGraphTestCollisionModifier::UndoModifier()
{
}

FText UDEPRECATED_MovieGraphTestCollisionModifier::GetModifierName()
{
	return INVTEXT("Test Collision");
}

void UDEPRECATED_MovieGraphTestCollisionModifier_Extra::ApplyModifier(const UWorld* World)
{
}

void UDEPRECATED_MovieGraphTestCollisionModifier_Extra::UndoModifier()
{
}

FText UDEPRECATED_MovieGraphTestCollisionModifier_Extra::GetModifierName()
{
	return INVTEXT("Test Collision Extra");
}

#if WITH_DEV_AUTOMATION_TESTS

#include "MovieGraphEditorTestUtilities.h"

#include "Algo/Count.h"
#include "AssetCompilingManager.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Graph/MovieEdGraph.h"
#include "Graph/MovieGraphEditorDataSource.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphDataTypes.h"
#include "Graph/MovieGraphPin.h"
#include "Graph/MovieGraphPipeline.h"
#include "Graph/MovieGraphTraversalContext.h"
#include "Graph/Nodes/MovieGraphCollectionNode.h"
#include "Graph/Nodes/MovieGraphDeferredPassNode.h"
#include "Graph/Nodes/MovieGraphGlobalGameOverrides.h"
#include "Graph/Nodes/MovieGraphGlobalOutputSettingNode.h"
#include "Graph/Nodes/MovieGraphModifierNode.h"
#include "Graph/Nodes/MovieGraphRenderLayerNode.h"
#include "Graph/Nodes/MovieGraphVariableNode.h"
#include "Graph/Nodes/MovieGraphWarmUpSettingNode.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "LevelSequence.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ScopedTransaction.h"
#include "MovieGraphImageSequenceOutputNode.h"
#include "MovieJobVariableAssignmentContainer.h"
#include "MoviePipelineQueue.h"
#include "MovieRenderPipelineDataTypes.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"

// Kept in its own namespace so these helpers cannot collide with same-named helpers in other test files in unity builds
namespace UE::MovieGraph::Private::Tests::ModifierPromotion
{
namespace
{
constexpr EAutomationTestFlags ModifierPromotionTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

const TCHAR* DefaultMaterialPath = TEXT("/Engine/EngineMaterials/DefaultMaterial.DefaultMaterial");
const TCHAR* WorldGridMaterialPath = TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial");

// Unlit, so the render test does not depend on the lighting of the editor world
const TCHAR* BrightUnlitMaterialPath = TEXT("/Engine/EditorMaterials/WidgetMaterial_X.WidgetMaterial_X");
const TCHAR* BlackUnlitMaterialPath = TEXT("/Engine/EngineDebugMaterials/BlackUnlitMaterial.BlackUnlitMaterial");

// The pin names are saved in graphs, so they are spelled out here rather than built with the helper under test
FName GetIsHiddenPinName()
{
	return FName(TEXT("MovieGraphRenderPropertyModifier_bIsHidden"));
}

FName GetMaterialPinName()
{
	return FName(TEXT("MovieGraphMaterialModifier_Material"));
}

FName GetCustomTestValuePinName()
{
	return FName(TEXT("MovieGraphTestCustomModifier_TestValue"));
}

UMovieGraphRenderPropertyModifier* GetVisibilityModifier(const UMovieGraphModifierNode* InNode)
{
	return InNode ? Cast<UMovieGraphRenderPropertyModifier>(InNode->GetModifier(UMovieGraphRenderPropertyModifier::StaticClass())) : nullptr;
}

UMovieGraphMaterialModifier* GetMaterialModifier(const UMovieGraphModifierNode* InNode)
{
	return InNode ? Cast<UMovieGraphMaterialModifier>(InNode->GetModifier(UMovieGraphMaterialModifier::StaticClass())) : nullptr;
}

UDEPRECATED_MovieGraphTestCustomModifier* GetCustomModifier(const UMovieGraphModifierNode* InNode)
{
	return InNode ? Cast<UDEPRECATED_MovieGraphTestCustomModifier>(InNode->GetModifier(UDEPRECATED_MovieGraphTestCustomModifier::StaticClass())) : nullptr;
}

/** Sets a details-panel (non-pin) override of bIsHidden on InNode. */
void SetIsHiddenOverride(const UMovieGraphModifierNode* InNode, const bool bInIsHidden)
{
	if (UMovieGraphRenderPropertyModifier* VisibilityModifier = GetVisibilityModifier(InNode))
	{
		VisibilityModifier->bOverride_bIsHidden = true;
		VisibilityModifier->bIsHidden = bInIsHidden;
	}
}

/**
 * A graph with a chain of Modifier nodes in its Globals branch (Nodes[0] is connected to the Outputs node; each later node is connected to the
 * node before it, so it is further upstream), plus a job and a shot that use the graph.
 */
struct FModifierGraph
{
	UMovieGraphConfig* Graph = nullptr;
	TArray<UMovieGraphModifierNode*> Nodes;
	UMoviePipelineExecutorJob* Job = nullptr;
	UMoviePipelineExecutorShot* Shot = nullptr;

	bool IsValid() const
	{
		return Graph && Job && Shot && !Nodes.IsEmpty() && !Nodes.Contains(nullptr);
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

FModifierGraph MakeModifierGraph(const FName InGraphName, const TArray<FString>& InModifierNames)
{
	FModifierGraph Result;
	Result.Graph = CreateNewMovieGraphConfig(InGraphName);
	if (!Result.Graph)
	{
		return Result;
	}

	UMovieGraphNode* DownstreamNode = Result.Graph->GetOutputNode();
	FName DownstreamPinName = UMovieGraphNode::GlobalsPinName;
	for (const FString& ModifierName : InModifierNames)
	{
		UMovieGraphModifierNode* ModifierNode = Result.Graph->ConstructRuntimeNode<UMovieGraphModifierNode>();
		if (ModifierNode)
		{
			ModifierNode->ModifierName = ModifierName;
			Result.Graph->AddLabeledEdge(ModifierNode, NAME_None, DownstreamNode, DownstreamPinName);
			DownstreamNode = ModifierNode;
			DownstreamPinName = NAME_None;
		}

		Result.Nodes.Add(ModifierNode);
	}

	Result.Job = NewObject<UMoviePipelineExecutorJob>(GetTransientPackage());
	Result.Shot = NewObject<UMoviePipelineExecutorShot>(Result.Job);
	Result.Job->ShotInfo.Add(Result.Shot);
	Result.Job->SetGraphPreset(Result.Graph);

	return Result;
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

UMovieGraphVariable* AddInt32Variable(UMovieGraphConfig* InGraph, const FName InName, const int32 InDefaultValue)
{
	UMovieGraphVariable* Variable = InGraph->AddVariable(InName);
	if (Variable)
	{
		Variable->SetValueType(EMovieGraphValueType::Int32);
		Variable->SetValueInt32(InDefaultValue);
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

/** Flattens a graph and finds the evaluated Modifier nodes in its Globals branch. */
struct FModifierEvaluation
{
	FModifierEvaluation(FAutomationTestBase& InTest, UMovieGraphConfig* InGraph, const FMovieGraphTraversalContext& InContext)
		: Test(InTest)
	{
		FString FlattenError;
		EvaluatedConfig = InGraph->CreateFlattenedGraph(InContext, FlattenError);
		if (!EvaluatedConfig)
		{
			Test.AddError(FString::Printf(TEXT("Unable to flatten the graph: %s"), *FlattenError));
		}
	}

	TArray<UMovieGraphModifierNode*> GetModifierNodes() const
	{
		constexpr bool bIncludeCDOs = false;
		constexpr bool bExactMatch = true;
		return EvaluatedConfig ? EvaluatedConfig->GetSettingsForBranch<UMovieGraphModifierNode>(UMovieGraphNode::GlobalsPinName, bIncludeCDOs, bExactMatch) : TArray<UMovieGraphModifierNode*>();
	}

	UMovieGraphModifierNode* FindModifierNode(const FString& InWhat, const FString& InModifierName) const
	{
		for (UMovieGraphModifierNode* ModifierNode : GetModifierNodes())
		{
			if (ModifierNode->ModifierName == InModifierName)
			{
				return ModifierNode;
			}
		}

		Test.AddError(FString::Printf(TEXT("%s: the evaluated graph has no Modifier node named '%s'"), *InWhat, *InModifierName));
		return nullptr;
	}

	/** Tests the evaluated bIsHidden value and its override state on the Modifier node named InModifierName. */
	void TestIsHidden(const FString& InWhat, const FString& InModifierName, const bool bInExpectedOverridden, const bool bInExpectedHidden = false) const
	{
		const UMovieGraphRenderPropertyModifier* VisibilityModifier = GetVisibilityModifier(FindModifierNode(InWhat, InModifierName));
		if (!Test.TestNotNull(FString::Printf(TEXT("%s: the evaluated node has a Visibility modifier"), *InWhat), VisibilityModifier))
		{
			return;
		}

		Test.TestEqual(FString::Printf(TEXT("%s: bIsHidden is overridden"), *InWhat), static_cast<bool>(VisibilityModifier->bOverride_bIsHidden), bInExpectedOverridden);
		if (bInExpectedOverridden)
		{
			Test.TestEqual(FString::Printf(TEXT("%s: bIsHidden"), *InWhat), static_cast<bool>(VisibilityModifier->bIsHidden), bInExpectedHidden);
		}
	}

	/** Tests the evaluated Material value (an empty path means not overridden) on the Modifier node named InModifierName. */
	void TestMaterial(const FString& InWhat, const FString& InModifierName, const FString& InExpectedMaterialPath) const
	{
		const UMovieGraphMaterialModifier* MaterialModifier = GetMaterialModifier(FindModifierNode(InWhat, InModifierName));
		if (!Test.TestNotNull(FString::Printf(TEXT("%s: the evaluated node has a Material modifier"), *InWhat), MaterialModifier))
		{
			return;
		}

		Test.TestEqual(FString::Printf(TEXT("%s: Material is overridden"), *InWhat), static_cast<bool>(MaterialModifier->bOverride_Material), !InExpectedMaterialPath.IsEmpty());
		Test.TestEqual(FString::Printf(TEXT("%s: Material"), *InWhat), MaterialModifier->Material.ToSoftObjectPath().ToString(), InExpectedMaterialPath);
	}

	FAutomationTestBase& Test;
	UMovieGraphEvaluatedConfig* EvaluatedConfig = nullptr;
};
}

/**
* 1) Get the overrideable properties of a new Modifier node
* 2) Verify the six Visibility properties and the Material property are listed (with their value types and menu/promotion names) along with
*    ModifierName, and that bProcessEditorOnlyActors and the node's internal properties aren't
* 3) Expose the Visibility and Material properties, and verify pins with the right types are created
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionOverrideableListTest, "VirtualProduction.MovieGraph.ModifierPromotion.OverrideableList", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionOverrideableListTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FModifierGraph Fixture = MakeModifierGraph("ModifierPromotionOverrideableListTest", { TEXT("Mod") });
	if (!Fixture.IsValid())
	{
		AddError(TEXT("Unable to create the graph."));
		return false;
	}

	UMovieGraphModifierNode* ModifierNode = Fixture.Nodes[0];
	const TArray<FMovieGraphPropertyInfo> OverrideableProperties = ModifierNode->GetOverrideablePropertyInfo();

	struct FExpectedProperty
	{
		const TCHAR* Name;
		EMovieGraphValueType ValueType;
		const UObject* ValueTypeObject;
		const TCHAR* ContextMenuName;
		const TCHAR* PromotionName;
	};
	const FExpectedProperty ExpectedModifierProperties[] =
	{
		{ TEXT("MovieGraphRenderPropertyModifier_bIsHidden"), EMovieGraphValueType::Bool, nullptr, TEXT("[Visibility] Is Hidden"), TEXT("VisibilityIsHidden") },
		{ TEXT("MovieGraphRenderPropertyModifier_bCastsShadows"), EMovieGraphValueType::Bool, nullptr, TEXT("[Visibility] Casts Shadows"), TEXT("VisibilityCastsShadows") },
		{ TEXT("MovieGraphRenderPropertyModifier_bCastShadowWhileHidden"), EMovieGraphValueType::Bool, nullptr, TEXT("[Visibility] Cast Shadow While Hidden"), TEXT("VisibilityCastShadowWhileHidden") },
		{ TEXT("MovieGraphRenderPropertyModifier_bAffectIndirectLightingWhileHidden"), EMovieGraphValueType::Bool, nullptr, TEXT("[Visibility] Affect Indirect Lighting While Hidden"), TEXT("VisibilityAffectIndirectLightingWhileHidden") },
		{ TEXT("MovieGraphRenderPropertyModifier_bHoldout"), EMovieGraphValueType::Bool, nullptr, TEXT("[Visibility] Holdout"), TEXT("VisibilityHoldout") },
		{ TEXT("MovieGraphRenderPropertyModifier_bVisibleInReflections"), EMovieGraphValueType::Bool, nullptr, TEXT("[Visibility] Visible in Reflections"), TEXT("VisibilityVisibleinReflections") },
		{ TEXT("MovieGraphMaterialModifier_Material"), EMovieGraphValueType::SoftObject, UMaterialInterface::StaticClass(), TEXT("[Material] Material"), TEXT("MaterialMaterial") },
	};

	TestEqual(TEXT("Number of overrideable properties (ModifierName plus the modifier properties)"), OverrideableProperties.Num(), 1 + static_cast<int32>(UE_ARRAY_COUNT(ExpectedModifierProperties)));
	TestTrue(TEXT("ModifierName is still overrideable"), OverrideableProperties.ContainsByPredicate([](const FMovieGraphPropertyInfo& Info)
	{
		return (Info.Name == GET_MEMBER_NAME_CHECKED(UMovieGraphModifierNode, ModifierName)) && !Info.bIsDynamicProperty;
	}));

	for (const FExpectedProperty& Expected : ExpectedModifierProperties)
	{
		const FMovieGraphPropertyInfo* Info = OverrideableProperties.FindByPredicate([&Expected](const FMovieGraphPropertyInfo& Candidate) { return Candidate.Name == FName(Expected.Name); });
		if (!TestNotNull(FString::Printf(TEXT("'%s' is overrideable"), Expected.Name), Info))
		{
			continue;
		}

		TestTrue(FString::Printf(TEXT("'%s' is not a native node property"), Expected.Name), Info->bIsDynamicProperty);
		TestEqual(FString::Printf(TEXT("'%s' value type"), Expected.Name), Info->ValueType, Expected.ValueType);
		TestTrue(FString::Printf(TEXT("'%s' value type object"), Expected.Name), Info->ValueTypeObject.Get() == Expected.ValueTypeObject);
		TestEqual(FString::Printf(TEXT("'%s' context menu name"), Expected.Name), Info->ContextMenuName.ToString(), FString(Expected.ContextMenuName));
		TestEqual(FString::Printf(TEXT("'%s' promotion name"), Expected.Name), Info->PromotionName, FName(Expected.PromotionName));
	}

	for (const TCHAR* ExcludedName : { TEXT("MovieGraphRenderPropertyModifier_bProcessEditorOnlyActors"), TEXT("MovieGraphRenderPropertyModifier_Collections"),
		TEXT("MovieGraphMaterialModifier_Collections"), TEXT("Collections"), TEXT("DisabledCollections"), TEXT("ModifiersContainer") })
	{
		TestFalse(FString::Printf(TEXT("'%s' is not overrideable"), ExcludedName), OverrideableProperties.ContainsByPredicate([ExcludedName](const FMovieGraphPropertyInfo& Info)
		{
			return Info.Name == FName(ExcludedName);
		}));
	}

	// The list is deterministic (the editor compares exposed and overrideable info for equality)
	TestTrue(TEXT("Getting the overrideable properties again gives the same result"), ModifierNode->GetOverrideablePropertyInfo() == OverrideableProperties);

	ModifierNode->PromotePropertyToPin(GetIsHiddenPinName());
	ModifierNode->PromotePropertyToPin(GetMaterialPinName());
	const UMovieGraphPin* IsHiddenPin = ModifierNode->GetInputPin(GetIsHiddenPinName());
	const UMovieGraphPin* MaterialPin = ModifierNode->GetInputPin(GetMaterialPinName());
	if (TestNotNull(TEXT("The bIsHidden pin is created"), IsHiddenPin))
	{
		TestEqual(TEXT("The bIsHidden pin type"), IsHiddenPin->Properties.Type, EMovieGraphValueType::Bool);
		TestFalse(TEXT("The bIsHidden pin is not a branch"), IsHiddenPin->Properties.bIsBranch);
	}
	if (TestNotNull(TEXT("The Material pin is created"), MaterialPin))
	{
		TestEqual(TEXT("The Material pin type"), MaterialPin->Properties.Type, EMovieGraphValueType::SoftObject);
		TestTrue(TEXT("The Material pin type object"), MaterialPin->Properties.TypeObject.Get() == UMaterialInterface::StaticClass());
	}

	TestTrue(TEXT("The exposed bIsHidden entry is the overrideable entry"), ModifierNode->GetExposedProperties().ContainsByPredicate([&OverrideableProperties](const FMovieGraphPropertyInfo& Info)
	{
		return (Info.Name == GetIsHiddenPinName()) && OverrideableProperties.Contains(Info);
	}));

	return true;
}

/**
* 1) Promote bIsHidden and connect a bool variable to it
* 2) Verify the evaluated Visibility modifier has the variable's value (and is marked as overridden), for both true and false
* 3) Verify the other modifier properties, and an unpromoted node, are not affected
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionPinWiredValueTest, "VirtualProduction.MovieGraph.ModifierPromotion.PinWiredValue", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionPinWiredValueTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FModifierGraph Fixture = MakeModifierGraph("ModifierPromotionPinWiredValueTest", { TEXT("Promoted"), TEXT("Plain") });
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddBoolVariable(Fixture.Graph, "IsHidden", true) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph or the variable."));
		return false;
	}

	FModifierEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestIsHidden(TEXT("Not promoted yet"), TEXT("Promoted"), false);

	WireVariableToPin(Fixture.Graph, Variable, Fixture.Nodes[0], GetIsHiddenPinName());

	{
		const FModifierEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
		Evaluation.TestIsHidden(TEXT("Variable is true"), TEXT("Promoted"), true, true);
		Evaluation.TestIsHidden(TEXT("Unpromoted node"), TEXT("Plain"), false);
		Evaluation.TestMaterial(TEXT("Variable is true"), TEXT("Promoted"), FString());

		const UMovieGraphRenderPropertyModifier* VisibilityModifier = GetVisibilityModifier(Evaluation.FindModifierNode(TEXT("Variable is true"), TEXT("Promoted")));
		if (VisibilityModifier)
		{
			TestFalse(TEXT("Other Visibility properties are not overridden"), VisibilityModifier->bOverride_bCastsShadows || VisibilityModifier->bOverride_bHoldout);
		}
	}

	Variable->SetValueBool(false);
	FModifierEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestIsHidden(TEXT("Variable is false"), TEXT("Promoted"), true, false);

	// The source node is not changed by evaluation
	const UMovieGraphRenderPropertyModifier* SourceModifier = GetVisibilityModifier(Fixture.Nodes[0]);
	TestTrue(TEXT("The source node's modifier is unchanged"), SourceModifier && !SourceModifier->bOverride_bIsHidden && !SourceModifier->bIsHidden);

	return true;
}

/**
* 1) Override bIsHidden (false) in a node's details panel, and also connect a variable (true) to the node's bIsHidden pin
* 2) Verify the pin value wins (the same as native properties)
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionPinBeatsOwnDetailsValueTest, "VirtualProduction.MovieGraph.ModifierPromotion.PinBeatsOwnDetailsValue", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionPinBeatsOwnDetailsValueTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FModifierGraph Fixture = MakeModifierGraph("ModifierPromotionPinBeatsOwnDetailsValueTest", { TEXT("Mod") });
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddBoolVariable(Fixture.Graph, "IsHidden", true) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph or the variable."));
		return false;
	}

	SetIsHiddenOverride(Fixture.Nodes[0], false);
	FModifierEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestIsHidden(TEXT("Details value only"), TEXT("Mod"), true, false);

	WireVariableToPin(Fixture.Graph, Variable, Fixture.Nodes[0], GetIsHiddenPinName());
	FModifierEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestIsHidden(TEXT("Pin and details value"), TEXT("Mod"), true, true);

	return true;
}

/**
* 1) Chain two Modifier nodes with the same name. The downstream node overrides bIsHidden in its details panel; the upstream node's pin is connected
* 2) Verify the downstream value wins, and that the two nodes are merged into one evaluated node
* 3) Swap the roles (downstream pin, upstream details value) and verify the downstream pin value wins
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionDownstreamBeatsUpstreamPinTest, "VirtualProduction.MovieGraph.ModifierPromotion.DownstreamBeatsUpstreamPin", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionDownstreamBeatsUpstreamPinTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	// Downstream details value, upstream pin
	{
		const FModifierGraph Fixture = MakeModifierGraph("ModifierPromotionDownstreamBeatsUpstreamPinTestA", { TEXT("Mod"), TEXT("Mod") });
		UMovieGraphVariable* Variable = Fixture.IsValid() ? AddBoolVariable(Fixture.Graph, "IsHidden", true) : nullptr;
		if (!Variable)
		{
			AddError(TEXT("Unable to create the first graph or its variable."));
			return false;
		}

		SetIsHiddenOverride(Fixture.Nodes[0], false);
		WireVariableToPin(Fixture.Graph, Variable, Fixture.Nodes[1], GetIsHiddenPinName());

		const FModifierEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
		TestEqual(TEXT("Nodes with the same name are merged"), Evaluation.GetModifierNodes().Num(), 1);
		Evaluation.TestIsHidden(TEXT("Downstream details value, upstream pin"), TEXT("Mod"), true, false);
	}

	// Downstream pin, upstream details value
	{
		const FModifierGraph Fixture = MakeModifierGraph("ModifierPromotionDownstreamBeatsUpstreamPinTestB", { TEXT("Mod"), TEXT("Mod") });
		UMovieGraphVariable* Variable = Fixture.IsValid() ? AddBoolVariable(Fixture.Graph, "IsHidden", true) : nullptr;
		if (!Variable)
		{
			AddError(TEXT("Unable to create the second graph or its variable."));
			return false;
		}

		WireVariableToPin(Fixture.Graph, Variable, Fixture.Nodes[0], GetIsHiddenPinName());
		SetIsHiddenOverride(Fixture.Nodes[1], false);

		FModifierEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestIsHidden(TEXT("Downstream pin, upstream details value"), TEXT("Mod"), true, true);
	}

	return true;
}

/**
* 1) Promote bIsHidden, but don't connect the pin
* 2) Verify the node's details-panel override still applies, and that nothing is overridden when the node doesn't override it
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionUnconnectedPinFallsBackTest, "VirtualProduction.MovieGraph.ModifierPromotion.UnconnectedPinFallsBack", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionUnconnectedPinFallsBackTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FModifierGraph Fixture = MakeModifierGraph("ModifierPromotionUnconnectedPinFallsBackTest", { TEXT("Mod") });
	if (!Fixture.IsValid())
	{
		AddError(TEXT("Unable to create the graph."));
		return false;
	}

	Fixture.Nodes[0]->PromotePropertyToPin(GetIsHiddenPinName());
	TestTrue(TEXT("bIsHidden is exposed"), IsExposed(Fixture.Nodes[0], GetIsHiddenPinName()));
	FModifierEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestIsHidden(TEXT("Unconnected pin, no details override"), TEXT("Mod"), false);

	SetIsHiddenOverride(Fixture.Nodes[0], true);
	FModifierEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestIsHidden(TEXT("Unconnected pin, details override"), TEXT("Mod"), true, true);

	return true;
}

/**
* 1) Connect a bool variable (false) to the bIsHidden pin, then override the variable on the job (true)
* 2) Verify the evaluated modifier follows the job override, and goes back to the variable's default when the override is disabled
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionJobOverrideTest, "VirtualProduction.MovieGraph.ModifierPromotion.JobOverride", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionJobOverrideTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FModifierGraph Fixture = MakeModifierGraph("ModifierPromotionJobOverrideTest", { TEXT("Mod") });
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddBoolVariable(Fixture.Graph, "IsHidden", false) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph or the variable."));
		return false;
	}

	WireVariableToPin(Fixture.Graph, Variable, Fixture.Nodes[0], GetIsHiddenPinName());

	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments))
	{
		return false;
	}

	FModifierEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestIsHidden(TEXT("Variable default"), TEXT("Mod"), true, false);

	TestTrue(TEXT("The job override value is set"), JobAssignments->SetValueBool(Variable, true));
	JobAssignments->SetVariableAssignmentEnableState(Variable, true);
	FModifierEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestIsHidden(TEXT("Job override"), TEXT("Mod"), true, true);

	JobAssignments->SetVariableAssignmentEnableState(Variable, false);
	FModifierEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestIsHidden(TEXT("Job override disabled"), TEXT("Mod"), true, false);

	return true;
}

/**
* 1) Promote the Material modifier's Material and connect a soft object variable holding an engine material
* 2) Verify the evaluated material, then override the variable on the job with another material and verify that one is used
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionMaterialSoftObjectTest, "VirtualProduction.MovieGraph.ModifierPromotion.MaterialSoftObject", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionMaterialSoftObjectTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FModifierGraph Fixture = MakeModifierGraph("ModifierPromotionMaterialSoftObjectTest", { TEXT("Mod") });
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddMaterialVariable(Fixture.Graph, "Material", DefaultMaterialPath) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph or the variable."));
		return false;
	}

	FModifierEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestMaterial(TEXT("Not promoted"), TEXT("Mod"), FString());

	WireVariableToPin(Fixture.Graph, Variable, Fixture.Nodes[0], GetMaterialPinName());
	FModifierEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestMaterial(TEXT("Variable default"), TEXT("Mod"), DefaultMaterialPath);

	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments))
	{
		return false;
	}

	TestTrue(TEXT("The job override value is set"), JobAssignments->SetValueSerializedString(Variable, WorldGridMaterialPath));
	JobAssignments->SetVariableAssignmentEnableState(Variable, true);
	FModifierEvaluation(*this, Fixture.Graph, Fixture.MakeContext()).TestMaterial(TEXT("Job override"), TEXT("Mod"), WorldGridMaterialPath);

	return true;
}

/**
* 1) Promote bIsHidden and the Material, and connect a variable to the Material pin
* 2) Remove the Material modifier, and verify its exposed entry, pin, and connection are removed, while bIsHidden stays exposed
* 3) Undo the removal, and verify the Material modifier and its exposed entry are both restored
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionRemoveModifierUnpromotesTest, "VirtualProduction.MovieGraph.ModifierPromotion.RemoveModifierUnpromotes", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionRemoveModifierUnpromotesTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FModifierGraph Fixture = MakeModifierGraph("ModifierPromotionRemoveModifierUnpromotesTest", { TEXT("Mod") });
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddMaterialVariable(Fixture.Graph, "Material", DefaultMaterialPath) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph or the variable."));
		return false;
	}

	UMovieGraphModifierNode* ModifierNode = Fixture.Nodes[0];
	ModifierNode->PromotePropertyToPin(GetIsHiddenPinName());
	const UMovieGraphVariableNode* VariableNode = WireVariableToPin(Fixture.Graph, Variable, ModifierNode, GetMaterialPinName());
	const UMovieGraphPin* VariableOutputPin = VariableNode ? VariableNode->GetOutputPin(FName(Variable->GetMemberName())) : nullptr;
	if (!TestNotNull(TEXT("The variable node has an output pin"), VariableOutputPin) || !TestTrue(TEXT("The variable is connected to the Material pin"), VariableOutputPin->IsConnected()))
	{
		return false;
	}

	{
		const FScopedTransaction Transaction(FText::FromString(TEXT("Remove Material Modifier")));
		TestTrue(TEXT("The Material modifier is removed"), ModifierNode->RemoveModifier(UMovieGraphMaterialModifier::StaticClass()));
	}
	TestNull(TEXT("The node has no Material modifier"), GetMaterialModifier(ModifierNode));
	TestFalse(TEXT("The Material property is no longer exposed"), IsExposed(ModifierNode, GetMaterialPinName()));
	TestNull(TEXT("The Material pin is removed"), ModifierNode->GetInputPin(GetMaterialPinName()));
	TestFalse(TEXT("The variable is disconnected"), VariableOutputPin->IsConnected());
	TestTrue(TEXT("bIsHidden is still exposed"), IsExposed(ModifierNode, GetIsHiddenPinName()));
	TestNotNull(TEXT("The bIsHidden pin still exists"), ModifierNode->GetInputPin(GetIsHiddenPinName()));
	TestFalse(TEXT("The Material property is no longer overrideable"), ModifierNode->GetOverrideablePropertyInfo().ContainsByPredicate([](const FMovieGraphPropertyInfo& Info)
	{
		return Info.Name == GetMaterialPinName();
	}));

	TestFalse(TEXT("Removing a modifier that isn't on the node fails"), ModifierNode->RemoveModifier(UMovieGraphMaterialModifier::StaticClass()));
	TestTrue(TEXT("bIsHidden is still exposed after a failed removal"), IsExposed(ModifierNode, GetIsHiddenPinName()));

	if (TestTrue(TEXT("The removal can be undone"), GEditor && GEditor->UndoTransaction()))
	{
		TestNotNull(TEXT("Undo restores the Material modifier"), GetMaterialModifier(ModifierNode));
		TestTrue(TEXT("Undo restores the Material property's exposed entry"), IsExposed(ModifierNode, GetMaterialPinName()));
		TestTrue(TEXT("The restored exposed entry is overrideable"), ModifierNode->GetOverrideablePropertyInfo().ContainsByPredicate([](const FMovieGraphPropertyInfo& Info)
		{
			return Info.Name == GetMaterialPinName();
		}));
	}

	return true;
}

/**
* 1) Get pin names with GetModifierPropertyPinName() for promotable properties
* 2) Verify an error is reported, and None is returned, for properties that aren't promotable, properties that don't exist, and a null class
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionPinNameHelperTest, "VirtualProduction.MovieGraph.ModifierPromotion.PinNameHelper", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionPinNameHelperTest::RunTest(const FString& Parameters)
{
	// Errors are not suppressed, so that the expected errors are counted
	SetupTest(this, /* bSuppressLogWarnings= */ true, /* bSuppressLogErrors= */ false);

	TestEqual(TEXT("bIsHidden pin name"),
		UMovieGraphModifierNode::GetModifierPropertyPinName(UMovieGraphRenderPropertyModifier::StaticClass(), GET_MEMBER_NAME_CHECKED(UMovieGraphRenderPropertyModifier, bIsHidden)), GetIsHiddenPinName());
	TestEqual(TEXT("Material pin name"),
		UMovieGraphModifierNode::GetModifierPropertyPinName(UMovieGraphMaterialModifier::StaticClass(), GET_MEMBER_NAME_CHECKED(UMovieGraphMaterialModifier, Material)), GetMaterialPinName());
	TestEqual(TEXT("Custom modifier pin name"),
		UMovieGraphModifierNode::GetModifierPropertyPinName(UDEPRECATED_MovieGraphTestCustomModifier::StaticClass(), GET_MEMBER_NAME_CHECKED(UDEPRECATED_MovieGraphTestCustomModifier, TestValue)), GetCustomTestValuePinName());

	AddExpectedError(TEXT("is not a promotable property of modifier class"), EAutomationExpectedErrorFlags::Contains, 7);
	AddExpectedError(TEXT("No modifier class was provided"), EAutomationExpectedErrorFlags::Contains, 1);
	// Native errors can also emit a separate empty script stack, depending on the build settings.
	AddExpectedErrorPlain(TEXT("[Empty] (FFrame::GetScriptCallstack() called from native code)"), EAutomationExpectedErrorFlags::Contains, -1);

	TestTrue(TEXT("bProcessEditorOnlyActors (not editable) has no pin name"),
		UMovieGraphModifierNode::GetModifierPropertyPinName(UMovieGraphRenderPropertyModifier::StaticClass(), GET_MEMBER_NAME_CHECKED(UMovieGraphRenderPropertyModifier, bProcessEditorOnlyActors)).IsNone());
	TestTrue(TEXT("bOverride_bIsHidden (an override flag) has no pin name"),
		UMovieGraphModifierNode::GetModifierPropertyPinName(UMovieGraphRenderPropertyModifier::StaticClass(), GET_MEMBER_NAME_CHECKED(UMovieGraphRenderPropertyModifier, bOverride_bIsHidden)).IsNone());
	TestTrue(TEXT("The Python name of bIsHidden has no pin name"),
		UMovieGraphModifierNode::GetModifierPropertyPinName(UMovieGraphRenderPropertyModifier::StaticClass(), FName(TEXT("is_hidden"))).IsNone());
	TestTrue(TEXT("A property of another modifier has no pin name"),
		UMovieGraphModifierNode::GetModifierPropertyPinName(UMovieGraphMaterialModifier::StaticClass(), GET_MEMBER_NAME_CHECKED(UMovieGraphRenderPropertyModifier, bIsHidden)).IsNone());
	TestTrue(TEXT("An array property has no pin name"),
		UMovieGraphModifierNode::GetModifierPropertyPinName(UDEPRECATED_MovieGraphTestCustomModifier::StaticClass(), GET_MEMBER_NAME_CHECKED(UDEPRECATED_MovieGraphTestCustomModifier, TestArray)).IsNone());
	TestTrue(TEXT("A fixed-size array property has no pin name"),
		UMovieGraphModifierNode::GetModifierPropertyPinName(UDEPRECATED_MovieGraphTestCustomModifier::StaticClass(), GET_MEMBER_NAME_CHECKED(UDEPRECATED_MovieGraphTestCustomModifier, TestFixedArray)).IsNone());
	TestTrue(TEXT("A property without an override flag has no pin name"),
		UMovieGraphModifierNode::GetModifierPropertyPinName(UDEPRECATED_MovieGraphTestCustomModifier::StaticClass(), GET_MEMBER_NAME_CHECKED(UDEPRECATED_MovieGraphTestCustomModifier, NotOverrideable)).IsNone());
	TestTrue(TEXT("A null class has no pin name"), UMovieGraphModifierNode::GetModifierPropertyPinName(nullptr, GET_MEMBER_NAME_CHECKED(UMovieGraphRenderPropertyModifier, bIsHidden)).IsNone());

	return true;
}

/**
* 1) Add two custom modifiers whose class and property names produce the same pin name to one node
* 2) Verify the pin name is only listed once, for the first modifier
* 3) Connect a variable to the pin, and verify only the first modifier's property gets the value
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionPinNameCollisionTest, "VirtualProduction.MovieGraph.ModifierPromotion.PinNameCollision", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionPinNameCollisionTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FModifierGraph Fixture = MakeModifierGraph("ModifierPromotionPinNameCollisionTest", { TEXT("Mod") });
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "Value", 7) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph or the variable."));
		return false;
	}

	UMovieGraphModifierNode* ModifierNode = Fixture.Nodes[0];
	if (!TestNotNull(TEXT("The first colliding modifier is added"), ModifierNode->AddModifier(UDEPRECATED_MovieGraphTestCollisionModifier::StaticClass()))
		|| !TestNotNull(TEXT("The second colliding modifier is added"), ModifierNode->AddModifier(UDEPRECATED_MovieGraphTestCollisionModifier_Extra::StaticClass())))
	{
		return false;
	}

	const FName CollidingPinName = UMovieGraphModifierNode::GetModifierPropertyPinName(
		UDEPRECATED_MovieGraphTestCollisionModifier::StaticClass(), GET_MEMBER_NAME_CHECKED(UDEPRECATED_MovieGraphTestCollisionModifier, Extra_Value));
	TestEqual(TEXT("The two properties have the same pin name"), UMovieGraphModifierNode::GetModifierPropertyPinName(
		UDEPRECATED_MovieGraphTestCollisionModifier_Extra::StaticClass(), GET_MEMBER_NAME_CHECKED(UDEPRECATED_MovieGraphTestCollisionModifier_Extra, Value)), CollidingPinName);

	const TArray<FMovieGraphPropertyInfo> OverrideableProperties = ModifierNode->GetOverrideablePropertyInfo();
	const int32 NumListed = Algo::CountIf(OverrideableProperties, [&CollidingPinName](const FMovieGraphPropertyInfo& Info) { return Info.Name == CollidingPinName; });
	TestEqual(TEXT("The colliding pin name is listed once"), NumListed, 1);
	TestTrue(TEXT("The listed entry is the first modifier's property"), OverrideableProperties.ContainsByPredicate([&CollidingPinName](const FMovieGraphPropertyInfo& Info)
	{
		return (Info.Name == CollidingPinName) && Info.ContextMenuName.ToString().Equals(TEXT("[Test Collision] Extra Value"));
	}));

	const UMovieGraphCollectionModifier* FirstNodeModifier = ModifierNode->GetModifier(UDEPRECATED_MovieGraphTestCollisionModifier::StaticClass());
	const UMovieGraphCollectionModifier* SecondNodeModifier = ModifierNode->GetModifier(UDEPRECATED_MovieGraphTestCollisionModifier_Extra::StaticClass());
	TestEqual(TEXT("On the node, the first modifier's property has the pin name"), ModifierNode->GetModifierPropertyPinNameOnNode(FirstNodeModifier,
		FindFProperty<FProperty>(UDEPRECATED_MovieGraphTestCollisionModifier::StaticClass(), GET_MEMBER_NAME_CHECKED(UDEPRECATED_MovieGraphTestCollisionModifier, Extra_Value))),
		CollidingPinName);
	TestTrue(TEXT("On the node, the second modifier's property has no pin name"), ModifierNode->GetModifierPropertyPinNameOnNode(SecondNodeModifier,
		FindFProperty<FProperty>(UDEPRECATED_MovieGraphTestCollisionModifier_Extra::StaticClass(), GET_MEMBER_NAME_CHECKED(UDEPRECATED_MovieGraphTestCollisionModifier_Extra, Value))).IsNone());

	WireVariableToPin(Fixture.Graph, Variable, ModifierNode, CollidingPinName);
	const FModifierEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
	const UMovieGraphModifierNode* EvaluatedNode = Evaluation.FindModifierNode(TEXT("Collision"), TEXT("Mod"));
	const UDEPRECATED_MovieGraphTestCollisionModifier* FirstModifier = EvaluatedNode
		? Cast<UDEPRECATED_MovieGraphTestCollisionModifier>(EvaluatedNode->GetModifier(UDEPRECATED_MovieGraphTestCollisionModifier::StaticClass()))
		: nullptr;
	const UDEPRECATED_MovieGraphTestCollisionModifier_Extra* SecondModifier = EvaluatedNode
		? Cast<UDEPRECATED_MovieGraphTestCollisionModifier_Extra>(EvaluatedNode->GetModifier(UDEPRECATED_MovieGraphTestCollisionModifier_Extra::StaticClass()))
		: nullptr;
	if (TestNotNull(TEXT("The first modifier is evaluated"), FirstModifier) && TestNotNull(TEXT("The second modifier is evaluated"), SecondModifier))
	{
		TestTrue(TEXT("The first modifier gets the pin value"), FirstModifier->bOverride_Extra_Value && (FirstModifier->Extra_Value == 7));
		TestFalse(TEXT("The second modifier is not overridden"), static_cast<bool>(SecondModifier->bOverride_Value));
	}

	return true;
}

/**
* 1) Set values (without overriding them) on a node's modifiers
* 2) Verify the default value used when promoting a modifier property to a variable is the modifier's current value (the same as native
*    properties); ModifierName still uses the normal behavior
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionDefaultValueTest, "VirtualProduction.MovieGraph.ModifierPromotion.PromotionDefaultValue", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionDefaultValueTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FModifierGraph Fixture = MakeModifierGraph("ModifierPromotionDefaultValueTest", { TEXT("Mod") });
	if (!Fixture.IsValid())
	{
		AddError(TEXT("Unable to create the graph."));
		return false;
	}

	UMovieGraphModifierNode* ModifierNode = Fixture.Nodes[0];
	GetVisibilityModifier(ModifierNode)->bIsHidden = true;
	GetMaterialModifier(ModifierNode)->Material = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(DefaultMaterialPath));

	const TArray<FMovieGraphPropertyInfo> OverrideableProperties = ModifierNode->GetOverrideablePropertyInfo();
	auto GetPromotionDefault = [this, ModifierNode, &OverrideableProperties](const FName InPropertyName, FString& OutValue) -> bool
	{
		const FMovieGraphPropertyInfo* Info = OverrideableProperties.FindByPredicate([InPropertyName](const FMovieGraphPropertyInfo& Candidate) { return Candidate.Name == InPropertyName; });
		return TestNotNull(FString::Printf(TEXT("'%s' is overrideable"), *InPropertyName.ToString()), Info) && ModifierNode->GetCustomPromotionDefaultValue(*Info, OutValue);
	};

	FString Value;
	if (TestTrue(TEXT("bIsHidden has a custom promotion default"), GetPromotionDefault(GetIsHiddenPinName(), Value)))
	{
		TestEqual(TEXT("bIsHidden promotion default"), Value, FString(TEXT("True")));
	}

	if (TestTrue(TEXT("bCastsShadows has a custom promotion default"), GetPromotionDefault(TEXT("MovieGraphRenderPropertyModifier_bCastsShadows"), Value)))
	{
		TestEqual(TEXT("bCastsShadows promotion default (the modifier's default value)"), Value, FString(TEXT("True")));
	}

	if (TestTrue(TEXT("Material has a custom promotion default"), GetPromotionDefault(GetMaterialPinName(), Value)))
	{
		TestEqual(TEXT("Material promotion default"), Value, FString(DefaultMaterialPath));
	}

	TestFalse(TEXT("ModifierName uses the normal promotion default"), GetPromotionDefault(GET_MEMBER_NAME_CHECKED(UMovieGraphModifierNode, ModifierName), Value));

	return true;
}

/**
* 1) Add a custom modifier (one that Modifier nodes don't have by default) to the upstream of two merged Modifier nodes, and override its value
* 2) Verify the custom modifier and its value survive flattening, with its other properties not overridden, and its property without a
*    bOverride_ counterpart keeping the class default (like node properties)
* 3) Promote the custom modifier's property on the downstream node and connect a variable, and verify the pin value wins
* 4) Verify a pin value also applies when the only node with the custom modifier is the one with the pin
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionCustomModifierMergeTest, "VirtualProduction.MovieGraph.ModifierPromotion.CustomModifierMerge", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionCustomModifierMergeTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FModifierGraph Fixture = MakeModifierGraph("ModifierPromotionCustomModifierMergeTest", { TEXT("Mod"), TEXT("Mod") });
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "TestValue", 9) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph or the variable."));
		return false;
	}

	UDEPRECATED_MovieGraphTestCustomModifier* UpstreamCustomModifier = Cast<UDEPRECATED_MovieGraphTestCustomModifier>(
		Fixture.Nodes[1]->AddModifier(UDEPRECATED_MovieGraphTestCustomModifier::StaticClass()));
	if (!TestNotNull(TEXT("The custom modifier is added"), UpstreamCustomModifier))
	{
		return false;
	}

	UpstreamCustomModifier->bOverride_TestValue = true;
	UpstreamCustomModifier->TestValue = 5;
	UpstreamCustomModifier->TestArray = { 1, 2 };
	UpstreamCustomModifier->NotOverrideable = 3;

	TestTrue(TEXT("The custom modifier's property is overrideable"), Fixture.Nodes[1]->GetOverrideablePropertyInfo().ContainsByPredicate([](const FMovieGraphPropertyInfo& Info)
	{
		return (Info.Name == GetCustomTestValuePinName()) && (Info.ValueType == EMovieGraphValueType::Int32) && Info.ContextMenuName.ToString().Equals(TEXT("[Test Custom] Test Value"));
	}));

	{
		const FModifierEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
		const UDEPRECATED_MovieGraphTestCustomModifier* EvaluatedModifier = GetCustomModifier(Evaluation.FindModifierNode(TEXT("Upstream details value"), TEXT("Mod")));
		if (TestNotNull(TEXT("The custom modifier survives flattening"), EvaluatedModifier))
		{
			TestTrue(TEXT("The custom modifier's value is overridden"), static_cast<bool>(EvaluatedModifier->bOverride_TestValue));
			TestEqual(TEXT("The custom modifier's value"), EvaluatedModifier->TestValue, 5);
			TestFalse(TEXT("The custom modifier's array is not overridden"), static_cast<bool>(EvaluatedModifier->bOverride_TestArray));
			TestTrue(TEXT("The custom modifier's array keeps its default"), EvaluatedModifier->TestArray.IsEmpty());
			TestEqual(TEXT("The custom modifier's property without a bOverride_ counterpart keeps the class default"), EvaluatedModifier->NotOverrideable, 0);
		}
	}

	// The downstream node gets the custom modifier too, with its property promoted and connected
	if (!TestNotNull(TEXT("The custom modifier is added downstream"), Fixture.Nodes[0]->AddModifier(UDEPRECATED_MovieGraphTestCustomModifier::StaticClass())))
	{
		return false;
	}

	WireVariableToPin(Fixture.Graph, Variable, Fixture.Nodes[0], GetCustomTestValuePinName());
	TestNotNull(TEXT("The custom modifier's pin is created"), Fixture.Nodes[0]->GetInputPin(GetCustomTestValuePinName()));
	{
		const FModifierEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
		const UDEPRECATED_MovieGraphTestCustomModifier* EvaluatedModifier = GetCustomModifier(Evaluation.FindModifierNode(TEXT("Downstream pin"), TEXT("Mod")));
		if (TestNotNull(TEXT("Downstream pin: the custom modifier survives flattening"), EvaluatedModifier))
		{
			TestEqual(TEXT("Downstream pin: the pin value wins"), EvaluatedModifier->TestValue, 9);
		}
	}

	// Only the node with the pin has the custom modifier
	TestTrue(TEXT("The upstream custom modifier is removed"), Fixture.Nodes[1]->RemoveModifier(UDEPRECATED_MovieGraphTestCustomModifier::StaticClass()));
	{
		const FModifierEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
		const UDEPRECATED_MovieGraphTestCustomModifier* EvaluatedModifier = GetCustomModifier(Evaluation.FindModifierNode(TEXT("Pin only"), TEXT("Mod")));
		if (TestNotNull(TEXT("Pin only: the custom modifier survives flattening"), EvaluatedModifier))
		{
			TestTrue(TEXT("Pin only: the value is overridden"), static_cast<bool>(EvaluatedModifier->bOverride_TestValue));
			TestEqual(TEXT("Pin only: the pin value"), EvaluatedModifier->TestValue, 9);
		}
	}

	return true;
}

/**
* 1) Connect variables to bIsHidden (true) and the Material, then flatten
* 2) Apply the evaluated modifiers to a static mesh actor in a test world (through a collection that matches the actor)
* 3) Verify the actor is hidden and uses the material, and that undoing the modifiers restores it
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionApplyResolvedValueTest, "VirtualProduction.MovieGraph.ModifierPromotion.ApplyResolvedValue", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionApplyResolvedValueTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FModifierGraph Fixture = MakeModifierGraph("ModifierPromotionApplyResolvedValueTest", { TEXT("Mod") });
	UMovieGraphVariable* HiddenVariable = Fixture.IsValid() ? AddBoolVariable(Fixture.Graph, "IsHidden", true) : nullptr;
	UMovieGraphVariable* MaterialVariable = Fixture.IsValid() ? AddMaterialVariable(Fixture.Graph, "Material", BrightUnlitMaterialPath) : nullptr;
	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!HiddenVariable || !MaterialVariable || !CubeMesh)
	{
		AddError(TEXT("Unable to create the graph or the variables, or to load the cube mesh."));
		return false;
	}

	WireVariableToPin(Fixture.Graph, HiddenVariable, Fixture.Nodes[0], GetIsHiddenPinName());
	WireVariableToPin(Fixture.Graph, MaterialVariable, Fixture.Nodes[0], GetMaterialPinName());

	const FModifierEvaluation Evaluation(*this, Fixture.Graph, Fixture.MakeContext());
	const UMovieGraphModifierNode* EvaluatedNode = Evaluation.FindModifierNode(TEXT("Apply"), TEXT("Mod"));
	UMovieGraphRenderPropertyModifier* VisibilityModifier = GetVisibilityModifier(EvaluatedNode);
	UMovieGraphMaterialModifier* MaterialModifier = GetMaterialModifier(EvaluatedNode);
	if (!TestNotNull(TEXT("The evaluated Visibility modifier exists"), VisibilityModifier) || !TestNotNull(TEXT("The evaluated Material modifier exists"), MaterialModifier))
	{
		return false;
	}

	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, TEXT("ModifierPromotionApplyResolvedValueTestWorld"));
	FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Editor);
	WorldContext.SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};

	const FString ActorLabel = TEXT("ModifierPromotionApplyTarget");
	AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>();
	UStaticMeshComponent* MeshComponent = Actor ? Actor->GetStaticMeshComponent() : nullptr;
	if (!TestNotNull(TEXT("The static mesh actor is spawned"), MeshComponent))
	{
		return false;
	}

	Actor->SetActorLabel(ActorLabel);
	MeshComponent->SetMobility(EComponentMobility::Movable);
	MeshComponent->SetStaticMesh(CubeMesh);
	const UMaterialInterface* OriginalMaterial = MeshComponent->GetMaterial(0);
	const UMaterialInterface* TestMaterial = LoadObject<UMaterialInterface>(nullptr, BrightUnlitMaterialPath);
	if (!TestFalse(TEXT("The mesh starts out visible"), MeshComponent->bHiddenInGame) || !TestTrue(TEXT("The mesh doesn't start out with the test material"), TestMaterial && (OriginalMaterial != TestMaterial)))
	{
		return false;
	}

	UMovieGraphCollection* Collection = NewObject<UMovieGraphCollection>(GetTransientPackage());
	UMovieGraphConditionGroup* ConditionGroup = Collection->AddConditionGroup();
	UMovieGraphConditionGroupQuery_ActorName* NameQuery = ConditionGroup
		? Cast<UMovieGraphConditionGroupQuery_ActorName>(ConditionGroup->AddQuery(UMovieGraphConditionGroupQuery_ActorName::StaticClass()))
		: nullptr;
	if (!TestNotNull(TEXT("The collection's actor name query is created"), NameQuery))
	{
		return false;
	}

	NameQuery->WildcardSearch = ActorLabel;
	VisibilityModifier->SetCollections({ Collection });
	MaterialModifier->SetCollections({ Collection });

	VisibilityModifier->ApplyModifier(World);
	MaterialModifier->ApplyModifier(World);
	TestTrue(TEXT("Applied: the mesh is hidden"), MeshComponent->bHiddenInGame);
	TestTrue(TEXT("Applied: the mesh uses the material from the variable"), MeshComponent->GetMaterial(0) == TestMaterial);

	MaterialModifier->UndoModifier();
	VisibilityModifier->UndoModifier();
	TestFalse(TEXT("Undone: the mesh is visible"), MeshComponent->bHiddenInGame);
	TestTrue(TEXT("Undone: the mesh uses its original material"), MeshComponent->GetMaterial(0) == OriginalMaterial);

	Actor->Destroy();
	return true;
}

/**
* 1) Shows the readable pin label in the editor graph: promote bIsHidden and verify the editor pin's label is the context menu name
* 2) Verify a native property's pin (ModifierName) keeps its name as its label, and that a new editor graph shows the same labels
* 3) Remove the Visibility modifier and verify the editor pin is removed
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionEditorPinLabelTest, "VirtualProduction.MovieGraph.ModifierPromotion.EditorPinLabel", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionEditorPinLabelTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FModifierGraph Fixture = MakeModifierGraph("ModifierPromotionEditorPinLabelTest", { TEXT("Mod") });
	if (!Fixture.IsValid())
	{
		AddError(TEXT("Unable to create the graph."));
		return false;
	}

	UMovieGraphModifierNode* ModifierNode = Fixture.Nodes[0];
	UMoviePipelineEdGraph::GetOrCreateEditorGraph(Fixture.Graph);
	const UEdGraphNode* EditorNode = ModifierNode->GraphNode;
	if (!TestNotNull(TEXT("The node has an editor node"), EditorNode))
	{
		return false;
	}

	ModifierNode->PromotePropertyToPin(GetIsHiddenPinName());
	ModifierNode->PromotePropertyToPin(GET_MEMBER_NAME_CHECKED(UMovieGraphModifierNode, ModifierName));

	const UEdGraphPin* IsHiddenEditorPin = EditorNode->FindPin(GetIsHiddenPinName(), EGPD_Input);
	if (TestNotNull(TEXT("The editor node has the bIsHidden pin"), IsHiddenEditorPin))
	{
		TestEqual(TEXT("The bIsHidden pin label"), EditorNode->GetPinDisplayName(IsHiddenEditorPin).ToString(), FString(TEXT("[Visibility] Is Hidden")));
	}

	const UEdGraphPin* ModifierNameEditorPin = EditorNode->FindPin(GET_MEMBER_NAME_CHECKED(UMovieGraphModifierNode, ModifierName), EGPD_Input);
	if (TestNotNull(TEXT("The editor node has the ModifierName pin"), ModifierNameEditorPin))
	{
		TestEqual(TEXT("The ModifierName pin uses its name as its label"), EditorNode->GetPinDisplayName(ModifierNameEditorPin).ToString(), FString(TEXT("ModifierName")));
	}

	// An editor graph created after the property was promoted (eg, when a saved graph is opened) shows the same label
	Fixture.Graph->PipelineEdGraph = nullptr;
	UMoviePipelineEdGraph::GetOrCreateEditorGraph(Fixture.Graph);
	const UEdGraphNode* NewEditorNode = ModifierNode->GraphNode;
	const UEdGraphPin* NewIsHiddenEditorPin = (NewEditorNode && (NewEditorNode != EditorNode)) ? NewEditorNode->FindPin(GetIsHiddenPinName(), EGPD_Input) : nullptr;
	if (TestNotNull(TEXT("A new editor graph has a new editor node with the bIsHidden pin"), NewIsHiddenEditorPin))
	{
		TestEqual(TEXT("The new editor node's bIsHidden pin label"), NewEditorNode->GetPinDisplayName(NewIsHiddenEditorPin).ToString(), FString(TEXT("[Visibility] Is Hidden")));
		EditorNode = NewEditorNode;
	}

	TestTrue(TEXT("The Visibility modifier is removed"), ModifierNode->RemoveModifier(UMovieGraphRenderPropertyModifier::StaticClass()));
	TestNull(TEXT("The editor node's bIsHidden pin is removed"), EditorNode->FindPin(GetIsHiddenPinName(), EGPD_Input));
	TestNotNull(TEXT("The editor node's ModifierName pin is kept"), EditorNode->FindPin(GET_MEMBER_NAME_CHECKED(UMovieGraphModifierNode, ModifierName), EGPD_Input));

	return true;
}

/**
* 1) Save a graph with an unpromoted Modifier node (details-panel overrides) and a Modifier node with promoted (connected and unconnected)
*    modifier properties, then load a copy
* 2) Verify the unpromoted node's data is unchanged (values, override flags, no new exposed properties or pins)
* 3) Verify the promoted node's exposed properties, pins, and connection are kept, and that the loaded graph evaluates the same
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionSaveLoadTest, "VirtualProduction.MovieGraph.ModifierPromotion.SaveLoad", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionSaveLoadTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	// Each run gets its own mount and package names, so neither leftover files nor packages still in memory from earlier runs are found
	const FString RunId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString MountRoot = TEXT("/MovieGraphModifierPromotionTests/");
	const FString MountContentDir = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("MovieGraphModifierPromotionTests"), RunId) + TEXT("/");
	FPackageName::RegisterMountPoint(MountRoot, MountContentDir);
	ON_SCOPE_EXIT
	{
		FPackageName::UnRegisterMountPoint(MountRoot, MountContentDir);
	};

	const FString AssetName = TEXT("ModifierPromotionGraph_") + RunId;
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

	// Plain -> Promoted -> Outputs (Globals)
	UMovieGraphModifierNode* PromotedNode = Graph->ConstructRuntimeNode<UMovieGraphModifierNode>();
	UMovieGraphModifierNode* PlainNode = Graph->ConstructRuntimeNode<UMovieGraphModifierNode>();
	UMovieGraphVariable* Variable = AddBoolVariable(Graph, "IsHidden", true);
	if (!PromotedNode || !PlainNode || !Variable)
	{
		AddError(TEXT("Unable to create the nodes or the variable."));
		return false;
	}

	PromotedNode->ModifierName = TEXT("Promoted");
	PlainNode->ModifierName = TEXT("Plain");
	Graph->AddLabeledEdge(PromotedNode, NAME_None, Graph->GetOutputNode(), UMovieGraphNode::GlobalsPinName);
	Graph->AddLabeledEdge(PlainNode, NAME_None, PromotedNode, NAME_None);

	SetIsHiddenOverride(PlainNode, true);
	GetVisibilityModifier(PlainNode)->bOverride_bCastsShadows = true;
	GetVisibilityModifier(PlainNode)->bCastsShadows = false;
	GetMaterialModifier(PlainNode)->bOverride_Material = true;
	GetMaterialModifier(PlainNode)->Material = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(DefaultMaterialPath));
	const TArray<FMovieGraphPropertyInfo> PlainExposedProperties = PlainNode->GetExposedProperties();
	const int32 PlainNumInputPins = PlainNode->GetInputPins().Num();

	WireVariableToPin(Graph, Variable, PromotedNode, GetIsHiddenPinName());
	PromotedNode->PromotePropertyToPin(GetMaterialPinName());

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
	if (!TestNotNull(TEXT("The graph is loaded"), LoadedGraph) || !TestTrue(TEXT("The loaded graph is a different object"), LoadedGraph != Graph))
	{
		return false;
	}

	UMovieGraphModifierNode* LoadedPlainNode = nullptr;
	UMovieGraphModifierNode* LoadedPromotedNode = nullptr;
	for (UMovieGraphNode* LoadedNode : LoadedGraph->GetNodes())
	{
		UMovieGraphModifierNode* LoadedModifierNode = Cast<UMovieGraphModifierNode>(LoadedNode);
		if (!LoadedModifierNode)
		{
			continue;
		}

		if (LoadedModifierNode->GetGuid() == PlainNode->GetGuid())
		{
			LoadedPlainNode = LoadedModifierNode;
		}
		else if (LoadedModifierNode->GetGuid() == PromotedNode->GetGuid())
		{
			LoadedPromotedNode = LoadedModifierNode;
		}
	}

	if (!TestNotNull(TEXT("The plain node is loaded"), LoadedPlainNode) || !TestNotNull(TEXT("The promoted node is loaded"), LoadedPromotedNode))
	{
		return false;
	}

	// The unpromoted node's data is unchanged
	const UMovieGraphRenderPropertyModifier* LoadedPlainVisibility = GetVisibilityModifier(LoadedPlainNode);
	const UMovieGraphMaterialModifier* LoadedPlainMaterial = GetMaterialModifier(LoadedPlainNode);
	if (TestNotNull(TEXT("Plain: Visibility modifier is loaded"), LoadedPlainVisibility) && TestNotNull(TEXT("Plain: Material modifier is loaded"), LoadedPlainMaterial))
	{
		TestTrue(TEXT("Plain: bIsHidden override and value"), LoadedPlainVisibility->bOverride_bIsHidden && LoadedPlainVisibility->bIsHidden);
		TestTrue(TEXT("Plain: bCastsShadows override and value"), LoadedPlainVisibility->bOverride_bCastsShadows && !LoadedPlainVisibility->bCastsShadows);
		TestFalse(TEXT("Plain: bHoldout is not overridden"), static_cast<bool>(LoadedPlainVisibility->bOverride_bHoldout));
		TestTrue(TEXT("Plain: Material override"), static_cast<bool>(LoadedPlainMaterial->bOverride_Material));
		TestEqual(TEXT("Plain: Material"), LoadedPlainMaterial->Material.ToSoftObjectPath().ToString(), FString(DefaultMaterialPath));
	}
	TestTrue(TEXT("Plain: exposed properties are unchanged"), LoadedPlainNode->GetExposedProperties() == PlainExposedProperties);
	TestEqual(TEXT("Plain: number of input pins is unchanged"), LoadedPlainNode->GetInputPins().Num(), PlainNumInputPins);

	// The promoted node's exposed properties, pins, and connection are kept
	TestTrue(TEXT("Promoted: exposed properties are kept"), LoadedPromotedNode->GetExposedProperties() == PromotedNode->GetExposedProperties());
	const UMovieGraphPin* LoadedIsHiddenPin = LoadedPromotedNode->GetInputPin(GetIsHiddenPinName());
	TestTrue(TEXT("Promoted: the bIsHidden pin is kept, and connected"), LoadedIsHiddenPin && LoadedIsHiddenPin->IsConnected());
	TestNotNull(TEXT("Promoted: the Material pin is kept"), LoadedPromotedNode->GetInputPin(GetMaterialPinName()));

	FMovieGraphTraversalContext Context;
	Context.RootGraph = LoadedGraph;
	const FModifierEvaluation Evaluation(*this, LoadedGraph, Context);
	Evaluation.TestIsHidden(TEXT("Loaded: plain"), TEXT("Plain"), true, true);
	Evaluation.TestMaterial(TEXT("Loaded: plain"), TEXT("Plain"), DefaultMaterialPath);
	Evaluation.TestIsHidden(TEXT("Loaded: promoted"), TEXT("Promoted"), true, true);
	Evaluation.TestMaterial(TEXT("Loaded: promoted (unconnected pin)"), TEXT("Promoted"), FString());

	return true;
}

/** State shared by the latent commands of the render test. */
struct FModifierRenderState
{
	TStrongObjectPtr<UMovieGraphConfig> Graph;
	TStrongObjectPtr<ULevelSequence> Sequence;
	TStrongObjectPtr<UMoviePipelineQueue> Queue;
	UMovieGraphGlobalOutputSettingNode* OutputSettingNode = nullptr;
	UMovieGraphVariable* HiddenVariable = nullptr;
	UMovieGraphVariable* MaterialVariable = nullptr;
	TWeakObjectPtr<AStaticMeshActor> TargetActor;
	FString OutputDirectory;

	/** The image produced by each render, keyed by the render's label. */
	TMap<FString, FString> ImagesByLabel;
};

/** Renders one still of the editor world with job overrides for the graph's variables, then records the image it produced. */
class FRenderPromotedModifierCommand final : public IAutomationLatentCommand
{
public:
	FRenderPromotedModifierCommand(FAutomationTestBase* InTest, const TSharedRef<FModifierRenderState>& InState, const FString& InLabel, const bool bInIsHidden, const FString& InMaterialPath)
		: Test(InTest)
		, State(InState)
		, Label(InLabel)
		, bIsHidden(bInIsHidden)
		, MaterialPath(InMaterialPath)
	{
	}

	virtual bool Update() override
	{
		if (!Pipeline.IsValid())
		{
			// If the render can't be started, the error has been reported; move on to the next command
			Start();
			return !Pipeline.IsValid();
		}

		if (!Result->bFinished && ((FPlatformTime::Seconds() - StartTime) < 120.0))
		{
			return false;
		}

		if (!Result->bFinished)
		{
			Test->AddError(FString::Printf(TEXT("%s: the render did not complete within 120 seconds."), *Label));
			Pipeline->Shutdown(true);
			return true;
		}

		Test->TestTrue(FString::Printf(TEXT("%s: the render succeeds"), *Label), Result->bSuccess);
		if (Test->TestEqual(FString::Printf(TEXT("%s: the render produces one image"), *Label), Result->Files.Num(), 1))
		{
			State->ImagesByLabel.Add(Label, Result->Files[0]);
		}

		return true;
	}

private:
	struct FResult
	{
		bool bFinished = false;
		bool bSuccess = false;
		TArray<FString> Files;
	};

	void Start()
	{
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!World || !State->Graph.IsValid())
		{
			Test->AddError(FString::Printf(TEXT("%s: the editor world or the graph is not available."), *Label));
			return;
		}

		State->OutputSettingNode->OutputDirectory.Path = FPaths::Combine(State->OutputDirectory, Label);

		UMoviePipelineExecutorJob* Job = State->Queue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
		Job->SetGraphPreset(State->Graph.Get());
		Job->Sequence = FSoftObjectPath(State->Sequence.Get());

		// The values are driven by job overrides of the variables connected to the promoted modifier properties
		UMovieJobVariableAssignmentContainer* JobAssignments = Job->GetOrCreateJobVariableAssignmentsForGraph(State->Graph.Get());
		JobAssignments->SetValueBool(State->HiddenVariable, bIsHidden);
		JobAssignments->SetVariableAssignmentEnableState(State->HiddenVariable, true);
		JobAssignments->SetValueSerializedString(State->MaterialVariable, MaterialPath);
		JobAssignments->SetVariableAssignmentEnableState(State->MaterialVariable, true);

		UMovieGraphPipeline* NewPipeline = NewObject<UMovieGraphPipeline>(World);
		UMovieGraphEditorDataSource* DataSource = NewObject<UMovieGraphEditorDataSource>(NewPipeline);
		FMovieGraphEditorRenderSettings Settings;
		Settings.SourceSequence = State->Sequence.Get();
		Settings.Cameras.SetNum(1);
		Settings.CameraNames = { TEXT("Camera") };
		Settings.Cameras[0].bUseCameraManagerPostProcess = false;
		Settings.Cameras[0].ViewInfo.Location = FVector(0.0, 0.0, 100.0);
		DataSource->Configure(Settings);

		NewPipeline->OnMoviePipelineWorkFinished().AddLambda([ResultPtr = Result](FMoviePipelineOutputData InData)
		{
			ResultPtr->bFinished = true;
			ResultPtr->bSuccess = InData.bSuccess;
			for (const FMovieGraphRenderOutputData& ShotData : InData.GraphData)
			{
				for (const TPair<FMovieGraphRenderDataIdentifier, FMovieGraphRenderLayerOutputData>& LayerData : ShotData.RenderLayerData)
				{
					ResultPtr->Files.Append(LayerData.Value.FilePaths);
				}
			}
		});

		FMovieGraphInitConfig InitConfig;
		InitConfig.bRenderEditorWorld = true;
		InitConfig.DataSourceInstance = DataSource;

		Pipeline.Reset(NewPipeline);
		StartTime = FPlatformTime::Seconds();
		NewPipeline->Initialize(Job, InitConfig);
	}

	FAutomationTestBase* Test;
	TSharedRef<FModifierRenderState> State;
	FString Label;
	bool bIsHidden;
	FString MaterialPath;
	TStrongObjectPtr<UMovieGraphPipeline> Pipeline;
	TSharedRef<FResult> Result = MakeShared<FResult>();
	double StartTime = 0.0;
};

/** Gets the average brightness (0-255) of the center of an 8-bit BGRA image, or a negative value if the image can't be read. */
double GetCenterBrightness(const FString& InImagePath)
{
	FImage Image;
	if (!FImageUtils::LoadImage(*InImagePath, Image) || (Image.Format != ERawImageFormat::BGRA8) || (Image.SizeX < 16) || (Image.SizeY < 16))
	{
		return -1.0;
	}

	double Sum = 0.0;
	int32 NumSamples = 0;
	for (int32 Y = (Image.SizeY / 2) - 4; Y < (Image.SizeY / 2) + 4; ++Y)
	{
		for (int32 X = (Image.SizeX / 2) - 4; X < (Image.SizeX / 2) + 4; ++X)
		{
			const int64 Offset = (static_cast<int64>(Y) * Image.SizeX + X) * 4;
			Sum += (Image.RawData[Offset] + Image.RawData[Offset + 1] + Image.RawData[Offset + 2]) / 3.0;
			++NumSamples;
		}
	}

	return Sum / NumSamples;
}

/** Compares the renders, then removes the test actor and the images. */
class FCompareModifierRendersCommand final : public IAutomationLatentCommand
{
public:
	FCompareModifierRendersCommand(FAutomationTestBase* InTest, const TSharedRef<FModifierRenderState>& InState)
		: Test(InTest)
		, State(InState)
	{
	}

	virtual bool Update() override
	{
		const FString* VisibleImage = State->ImagesByLabel.Find(TEXT("Visible"));
		const FString* HiddenImage = State->ImagesByLabel.Find(TEXT("Hidden"));
		const FString* BlackMaterialImage = State->ImagesByLabel.Find(TEXT("BlackMaterial"));
		bool bPassed = false;
		if (VisibleImage && HiddenImage && BlackMaterialImage)
		{
			const double VisibleBrightness = GetCenterBrightness(*VisibleImage);
			const double HiddenBrightness = GetCenterBrightness(*HiddenImage);
			const double BlackMaterialBrightness = GetCenterBrightness(*BlackMaterialImage);
			Test->AddInfo(FString::Printf(TEXT("Center brightness: visible %.1f, hidden %.1f, black material %.1f"), VisibleBrightness, HiddenBrightness, BlackMaterialBrightness));

			if (Test->TestTrue(TEXT("The images can be read"), (VisibleBrightness >= 0.0) && (HiddenBrightness >= 0.0) && (BlackMaterialBrightness >= 0.0)))
			{
				// The difference is unsigned, since what's behind the cube in the editor world may be brighter than the cube
				constexpr double MinBrightnessDifference = 10.0;
				bPassed = Test->TestTrue(TEXT("Hiding the cube through the promoted bIsHidden pin changes the render"), FMath::Abs(VisibleBrightness - HiddenBrightness) > MinBrightnessDifference);
				bPassed &= Test->TestTrue(TEXT("Changing the cube's material through the promoted Material pin changes the render"), FMath::Abs(VisibleBrightness - BlackMaterialBrightness) > MinBrightnessDifference);
			}
		}
		else
		{
			Test->AddError(TEXT("Not every render produced an image."));
		}

		if (AStaticMeshActor* TargetActor = State->TargetActor.Get())
		{
			TargetActor->Destroy();
		}

		// Keep the images of a failed comparison for investigation
		if (bPassed)
		{
			IFileManager::Get().DeleteDirectory(*State->OutputDirectory, false, true);
		}
		else
		{
			Test->AddInfo(FString::Printf(TEXT("The rendered images are in %s"), *FPaths::ConvertRelativePathToFull(State->OutputDirectory)));
		}

		return true;
	}

private:
	FAutomationTestBase* Test;
	TSharedRef<FModifierRenderState> State;
};

/**
* 1) Put a cube in front of the editor-world render camera, and build a graph whose render layer has a Modifier node acting on the cube through a
*    collection, with bIsHidden and the Material promoted and connected to variables
* 2) Render one still per job, each overriding the variables differently: visible with a bright unlit material, hidden, and visible with a black
*    unlit material
* 3) Verify that hiding the cube and changing its material through the pins both change the rendered image
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphModifierPromotionRenderTest, "VirtualProduction.MovieGraph.ModifierPromotion.RenderChangesOutput", ModifierPromotionTestFlags);
bool FMovieGraphModifierPromotionRenderTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World || GEditor->PlayWorld)
	{
		AddError(TEXT("This test requires an idle editor world."));
		return false;
	}

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: this test renders frames and requires a renderer."));
		return true;
	}

	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!CubeMesh || !LoadObject<UMaterialInterface>(nullptr, BrightUnlitMaterialPath) || !LoadObject<UMaterialInterface>(nullptr, BlackUnlitMaterialPath))
	{
		AddError(TEXT("Unable to load the cube mesh or the test materials."));
		return false;
	}

	const TSharedRef<FModifierRenderState> State = MakeShared<FModifierRenderState>();
	State->OutputDirectory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation/ModifierPromotionRender"), FGuid::NewGuid().ToString());
	const FString TargetLabel = FString::Printf(TEXT("ModifierPromotionRenderTarget_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));

	// The cube fills the camera's view (the camera is at (0, 0, 100), looking down +X)
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;
	AStaticMeshActor* TargetActor = World->SpawnActor<AStaticMeshActor>(FVector(300.0, 0.0, 100.0), FRotator::ZeroRotator, SpawnParameters);
	if (!TestNotNull(TEXT("The cube is spawned"), TargetActor))
	{
		return false;
	}

	State->TargetActor = TargetActor;
	TargetActor->SetActorLabel(TargetLabel);
	TargetActor->SetActorScale3D(FVector(3.0));
	TargetActor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
	TargetActor->GetStaticMeshComponent()->SetStaticMesh(CubeMesh);

	// On a cold start, the cube's mesh and the materials' shaders may still be compiling. The renders also flush the compilers (see the Game
	// Overrides node below), since the modifier only assigns the materials once a render starts.
	FAssetCompilingManager::Get().FinishAllCompilation();

	UMovieGraphConfig* Graph = NewObject<UMovieGraphConfig>();
	State->Graph.Reset(Graph);
	UMovieGraphOutput* LayerBranch = Graph->AddOutput();
	UMovieGraphRenderLayerNode* LayerNode = Graph->ConstructRuntimeNode<UMovieGraphRenderLayerNode>();
	UMovieGraphModifierNode* ModifierNode = Graph->ConstructRuntimeNode<UMovieGraphModifierNode>();
	UMovieGraphCollectionNode* CollectionNode = Graph->ConstructRuntimeNode<UMovieGraphCollectionNode>();
	UMovieGraphDeferredRenderPassNode* RendererNode = Graph->ConstructRuntimeNode<UMovieGraphDeferredRenderPassNode>();
	UMovieGraphImageSequenceOutputNode_PNG* ImagesNode = Graph->ConstructRuntimeNode<UMovieGraphImageSequenceOutputNode_PNG>();
	State->OutputSettingNode = Graph->ConstructRuntimeNode<UMovieGraphGlobalOutputSettingNode>();
	UMovieGraphWarmUpSettingNode* WarmUpNode = Graph->ConstructRuntimeNode<UMovieGraphWarmUpSettingNode>();
	UMovieGraphGlobalGameOverridesNode* GameOverridesNode = Graph->ConstructRuntimeNode<UMovieGraphGlobalGameOverridesNode>();
	State->HiddenVariable = AddBoolVariable(Graph, "IsHidden", false);
	State->MaterialVariable = AddMaterialVariable(Graph, "Material", FString());
	if (!LayerBranch || !LayerNode || !ModifierNode || !CollectionNode || !CollectionNode->Collection || !RendererNode || !ImagesNode || !State->OutputSettingNode
		|| !WarmUpNode || !GameOverridesNode || !State->HiddenVariable || !State->MaterialVariable)
	{
		AddError(TEXT("Unable to create the graph, its nodes, or its variables."));
		TargetActor->Destroy();
		return false;
	}

	const FString CollectionName = TEXT("ModifierPromotionRenderTarget");
	CollectionNode->Collection->SetCollectionName(CollectionName);
	UMovieGraphConditionGroup* ConditionGroup = CollectionNode->Collection->AddConditionGroup();
	UMovieGraphConditionGroupQuery_ActorName* NameQuery = ConditionGroup
		? Cast<UMovieGraphConditionGroupQuery_ActorName>(ConditionGroup->AddQuery(UMovieGraphConditionGroupQuery_ActorName::StaticClass()))
		: nullptr;
	if (!TestNotNull(TEXT("The collection's actor name query is created"), NameQuery))
	{
		TargetActor->Destroy();
		return false;
	}

	NameQuery->WildcardSearch = TargetLabel;
	ModifierNode->ModifierName = TEXT("Target");
	ModifierNode->AddCollection(FName(CollectionName));
	WireVariableToPin(Graph, State->HiddenVariable, ModifierNode, GetIsHiddenPinName());
	WireVariableToPin(Graph, State->MaterialVariable, ModifierNode, GetMaterialPinName());

	State->OutputSettingNode->bOverride_OutputResolution = true;
	State->OutputSettingNode->OutputResolution = FMovieGraphNamedResolution(FMovieGraphNamedResolution::CustomEntryName, FIntPoint(64, 64), FString());
	State->OutputSettingNode->bOverride_OutputDirectory = true;
	WarmUpNode->bOverride_NumWarmUpFrames = true;
	WarmUpNode->NumWarmUpFrames = 16;

	// Without these, a frame can render before the cube's mesh or material shaders are ready, which renders an all-black image on a cold start
	GameOverridesNode->bOverride_bFlushAssetCompiler = true;
	GameOverridesNode->bFlushAssetCompiler = true;
	GameOverridesNode->bOverride_bFlushShaderCompiler = true;
	GameOverridesNode->bFlushShaderCompiler = true;
	GameOverridesNode->bOverride_bFlushStreamingManagers = true;
	GameOverridesNode->bFlushStreamingManagers = true;

	// Layer branch: Renderer -> Images -> Modifier -> Collection -> Render Layer -> Outputs "Layer"
	Graph->AddLabeledEdge(RendererNode, NAME_None, ImagesNode, NAME_None);
	Graph->AddLabeledEdge(ImagesNode, NAME_None, ModifierNode, NAME_None);
	Graph->AddLabeledEdge(ModifierNode, NAME_None, CollectionNode, NAME_None);
	Graph->AddLabeledEdge(CollectionNode, NAME_None, LayerNode, NAME_None);
	Graph->AddLabeledEdge(LayerNode, NAME_None, Graph->GetOutputNode(), FName(LayerBranch->GetMemberName()));

	// Globals branch: Game Overrides -> Warm Up -> Output Settings -> Outputs Globals
	Graph->AddLabeledEdge(GameOverridesNode, NAME_None, WarmUpNode, NAME_None);
	Graph->AddLabeledEdge(WarmUpNode, NAME_None, State->OutputSettingNode, NAME_None);
	Graph->AddLabeledEdge(State->OutputSettingNode, NAME_None, Graph->GetOutputNode(), UMovieGraphNode::GlobalsPinName);

	ULevelSequence* Sequence = NewObject<ULevelSequence>();
	Sequence->Initialize();
	State->Sequence.Reset(Sequence);
	State->Queue.Reset(NewObject<UMoviePipelineQueue>());

	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FRenderPromotedModifierCommand>(this, State, TEXT("Visible"), false, BrightUnlitMaterialPath));
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FRenderPromotedModifierCommand>(this, State, TEXT("Hidden"), true, BrightUnlitMaterialPath));
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FRenderPromotedModifierCommand>(this, State, TEXT("BlackMaterial"), false, BlackUnlitMaterialPath));
	FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FCompareModifierRendersCommand>(this, State));
	return true;
}
} // namespace UE::MovieGraph::Private::Tests::ModifierPromotion

#endif // WITH_DEV_AUTOMATION_TESTS
