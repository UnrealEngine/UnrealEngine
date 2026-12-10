// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "ConsoleVariablesAsset.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphCVarManager.h"
#include "Graph/MovieGraphPin.h"
#include "Graph/MovieGraphTraversalContext.h"
#include "Graph/Nodes/MovieGraphApplyCVarPresetNode.h"
#include "Graph/Nodes/MovieGraphVariableNode.h"
#include "HAL/IConsoleManager.h"
#include "Internationalization/Text.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "MovieJobVariableAssignmentContainer.h"
#include "MoviePipelineQueue.h"
#include "UObject/Package.h"

struct FMovieGraphApplyCVarPresetNodeTestAccessor
{
	static void MigrateDeprecatedPreset(UMovieGraphApplyCVarPresetNode* InNode)
	{
		InNode->MigrateDeprecatedPreset();
	}

	static void AddExposedPropertyInfo(UMovieGraphApplyCVarPresetNode* InNode, const FMovieGraphPropertyInfo& InPropertyInfo)
	{
		InNode->ExposedPropertyInfo.Add(InPropertyInfo);
	}
};

namespace UE::MovieGraph::Private::Tests
{
namespace
{
constexpr EAutomationTestFlags CVarPresetTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

// Property bag names can't contain dots, so per-cvar pins only work for cvars without them
constexpr TCHAR CVarOnlyInA[] = TEXT("MovieGraphTestCVarPresetOnlyInA");
constexpr TCHAR CVarShared[] = TEXT("MovieGraphTestCVarPresetShared");
constexpr TCHAR CVarOnlyInB[] = TEXT("MovieGraphTestCVarPresetOnlyInB");
constexpr float CVarDefaultValue = -1.f;

const FName PresetPropertyName = GET_MEMBER_NAME_CHECKED(UMovieGraphApplyCVarPresetNode, ConsoleVariablePresetAsset);
const FName DeprecatedPresetPropertyName(TEXT("ConsoleVariablePreset"));

/** Registers the test cvars (at their default value) for the lifetime of the object. */
struct FScopedTestCVars
{
	FScopedTestCVars()
	{
		for (const TCHAR* Name : { CVarOnlyInA, CVarShared, CVarOnlyInB })
		{
			IConsoleManager::Get().RegisterConsoleVariable(Name, CVarDefaultValue, TEXT("Movie Graph Apply CVar Preset node test"));
		}
	}

	~FScopedTestCVars()
	{
		for (const TCHAR* Name : { CVarOnlyInA, CVarShared, CVarOnlyInB })
		{
			IConsoleManager::Get().UnregisterConsoleObject(Name, false);
		}
	}

	static float GetValue(const TCHAR* InName)
	{
		const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(InName);
		return CVar ? CVar->GetFloat() : TNumericLimits<float>::Max();
	}
};

UConsoleVariablesAsset* CreatePreset(const FString& InName, const TArray<TPair<FString, FString>>& InCVars)
{
	UConsoleVariablesAsset* Preset = NewObject<UConsoleVariablesAsset>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UConsoleVariablesAsset::StaticClass(), FName(InName)));
	for (const TPair<FString, FString>& CVar : InCVars)
	{
		FConsoleVariablesEditorAssetSaveData SaveData;
		SaveData.CommandName = CVar.Key;
		SaveData.CommandValueAsString = CVar.Value;
		SaveData.CheckedState = ECheckBoxState::Checked;
		Preset->AddOrSetConsoleObjectSavedData(SaveData);
	}

	return Preset;
}

/** A Globals-branch graph with one Apply Console Variable Preset node, and a job that uses the graph. */
struct FCVarPresetFixture
{
	FCVarPresetFixture()
	{
		Graph = NewObject<UMovieGraphConfig>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMovieGraphConfig::StaticClass(), TEXT("CVarPresetTestGraph")), RF_Transient);
		Node = AddPresetNode();
		Graph->AddLabeledEdge(Node, FName(), Graph->GetOutputNode(), UMovieGraphNode::GlobalsPinName);

		PresetA = CreatePreset(TEXT("CVarPresetA"), { { CVarOnlyInA, TEXT("1") }, { CVarShared, TEXT("10") } });
		PresetB = CreatePreset(TEXT("CVarPresetB"), { { CVarShared, TEXT("20") }, { CVarOnlyInB, TEXT("2") } });
		PresetC = CreatePreset(TEXT("CVarPresetC"), { { CVarShared, TEXT("30") } });

		Job = NewObject<UMoviePipelineExecutorJob>(GetTransientPackage());
		Shot = NewObject<UMoviePipelineExecutorShot>(Job);
		Job->ShotInfo.Add(Shot);
		Job->SetGraphPreset(Graph);
	}

	UMovieGraphApplyCVarPresetNode* AddPresetNode() const
	{
		return Graph->ConstructRuntimeNode<UMovieGraphApplyCVarPresetNode>();
	}

	UMovieGraphVariable* AddPresetVariable(const FName InName, UConsoleVariablesAsset* InDefaultPreset) const
	{
		UMovieGraphVariable* Variable = Graph->AddVariable(InName);
		Variable->SetValueType(EMovieGraphValueType::Object, UConsoleVariablesAsset::StaticClass());
		Variable->SetValueObject(InDefaultPreset);
		return Variable;
	}

	/** Exposes InPropertyName on InNode and connects a new variable node for InVariable to it. */
	void WireVariable(UMovieGraphVariable* InVariable, UMovieGraphNode* InNode, const FName InPropertyName) const
	{
		InNode->PromotePropertyToPin(InPropertyName);

		UMovieGraphVariableNode* VariableNode = Graph->ConstructRuntimeNode<UMovieGraphVariableNode>();
		VariableNode->SetVariable(InVariable);
		Graph->AddLabeledEdge(VariableNode, FName(InVariable->GetMemberName()), InNode, InPropertyName);
	}

	UMovieGraphEvaluatedConfig* Flatten(FAutomationTestBase& InTest) const
	{
		FMovieGraphTraversalContext Context;
		Context.RootGraph = Graph;
		Context.Job = Job;
		Context.Shot = Shot;
		Context.ShotCount = 1;

		FString FlattenError;
		UMovieGraphEvaluatedConfig* EvaluatedConfig = Graph->CreateFlattenedGraph(Context, FlattenError);
		if (!EvaluatedConfig)
		{
			InTest.AddError(FString::Printf(TEXT("Unable to flatten the graph: %s"), *FlattenError));
		}

		return EvaluatedConfig;
	}

	UMovieGraphConfig* Graph = nullptr;
	UMovieGraphApplyCVarPresetNode* Node = nullptr;
	UConsoleVariablesAsset* PresetA = nullptr;
	UConsoleVariablesAsset* PresetB = nullptr;
	UConsoleVariablesAsset* PresetC = nullptr;
	UMoviePipelineExecutorJob* Job = nullptr;
	UMoviePipelineExecutorShot* Shot = nullptr;
};

TArray<UMovieGraphApplyCVarPresetNode*> GetFlattenedPresetNodes(const UMovieGraphEvaluatedConfig* InEvaluatedConfig)
{
	TArray<UMovieGraphApplyCVarPresetNode*> PresetNodes;
	if (const FMovieGraphEvaluatedBranchConfig* GlobalsConfig = InEvaluatedConfig ? InEvaluatedConfig->BranchConfigMapping.Find(UMovieGraphNode::GlobalsPinName) : nullptr)
	{
		for (const TObjectPtr<UMovieGraphNode>& Node : GlobalsConfig->GetNodes())
		{
			if (UMovieGraphApplyCVarPresetNode* PresetNode = Cast<UMovieGraphApplyCVarPresetNode>(Node))
			{
				PresetNodes.Add(PresetNode);
			}
		}
	}

	return PresetNodes;
}

/** Flattens the graph, applies the cvars the way a render does, and tests the resulting cvar values. The cvars are reverted afterward. */
void TestAppliedCVars(FAutomationTestBase& InTest, const FCVarPresetFixture& InFixture, const FString& InWhat, const float InExpectedOnlyInA, const float InExpectedShared, const float InExpectedOnlyInB)
{
	const UMovieGraphEvaluatedConfig* EvaluatedConfig = InFixture.Flatten(InTest);
	if (!EvaluatedConfig)
	{
		return;
	}

	FMovieGraphCVarManager CVarManager;
	CVarManager.AddEvaluatedGraph(EvaluatedConfig);
	CVarManager.ApplyAllCVars();

	InTest.TestEqual(FString::Printf(TEXT("%s: %s"), *InWhat, CVarOnlyInA), FScopedTestCVars::GetValue(CVarOnlyInA), InExpectedOnlyInA);
	InTest.TestEqual(FString::Printf(TEXT("%s: %s"), *InWhat, CVarShared), FScopedTestCVars::GetValue(CVarShared), InExpectedShared);
	InTest.TestEqual(FString::Printf(TEXT("%s: %s"), *InWhat, CVarOnlyInB), FScopedTestCVars::GetValue(CVarOnlyInB), InExpectedOnlyInB);

	CVarManager.RevertAllCVars();
}

const FMovieGraphPropertyInfo* FindPropertyInfo(const TArray<FMovieGraphPropertyInfo>& InPropertyInfo, const FName InName)
{
	return InPropertyInfo.FindByPredicate([InName](const FMovieGraphPropertyInfo& Info)
	{
		return !Info.bIsDynamicProperty && (Info.Name == InName);
	});
}

void TestPresetPin(FAutomationTestBase& InTest, const FString& InWhat, const UMovieGraphApplyCVarPresetNode* InNode)
{
	const UMovieGraphPin* PresetPin = InNode->GetInputPin(PresetPropertyName);
	if (InTest.TestNotNull(FString::Printf(TEXT("%s: the preset has an input pin"), *InWhat), PresetPin))
	{
		InTest.TestEqual(FString::Printf(TEXT("%s: the preset pin is an object pin"), *InWhat), PresetPin->Properties.Type, EMovieGraphValueType::Object);
		InTest.TestTrue(FString::Printf(TEXT("%s: the preset pin takes a Console Variables Asset"), *InWhat),
			PresetPin->Properties.TypeObject == UConsoleVariablesAsset::StaticClass());
	}

	InTest.TestNull(FString::Printf(TEXT("%s: the deprecated preset has no pin"), *InWhat), InNode->GetInputPin(DeprecatedPresetPropertyName));
}
}

/**
* 1) Set the deprecated preset and override flag, then migrate (as PostLoad does)
* 2) Verify the values moved to the new property and the deprecated property was cleared, and that migrating again changes nothing
* 3) Migrate an override flag without a preset, a deprecated preset set by PostEditImport, and an object that isn't a Console Variables Asset
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCVarPresetMigrateDeprecatedTest, "VirtualProduction.MovieGraph.CVarPreset.MigrateDeprecated", CVarPresetTestFlags);
bool FMovieGraphCVarPresetMigrateDeprecatedTest::RunTest(const FString& Parameters)
{
	const FCVarPresetFixture Fixture;
	UMovieGraphApplyCVarPresetNode* Node = Fixture.Node;

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Node->ConsoleVariablePreset = Fixture.PresetA;
	Node->bOverride_ConsoleVariablePreset = true;
	FMovieGraphApplyCVarPresetNodeTestAccessor::MigrateDeprecatedPreset(Node);

	TestTrue(TEXT("The preset moved to ConsoleVariablePresetAsset"), Node->ConsoleVariablePresetAsset == Fixture.PresetA);
	TestTrue(TEXT("The override flag moved to bOverride_ConsoleVariablePresetAsset"), Node->bOverride_ConsoleVariablePresetAsset == 1);
	TestNull(TEXT("The deprecated preset was cleared"), Node->ConsoleVariablePreset.GetObject());
	TestTrue(TEXT("The deprecated override flag was cleared"), Node->bOverride_ConsoleVariablePreset == 0);
	TestTrue(TEXT("The node applies the migrated preset"), Node->GetPresetAsset() == Fixture.PresetA);
	TestEqual(TEXT("The node is still identified by the preset's name"), Node->GetNodeInstanceName(), Fixture.PresetA->GetName());

	FMovieGraphApplyCVarPresetNodeTestAccessor::MigrateDeprecatedPreset(Node);
	TestTrue(TEXT("Migrating again keeps the preset"), (Node->ConsoleVariablePresetAsset == Fixture.PresetA) && (Node->bOverride_ConsoleVariablePresetAsset == 1));

	// An override flag without a preset (eg, a preset that was overridden to None) keeps overriding
	UMovieGraphApplyCVarPresetNode* FlagOnlyNode = Fixture.AddPresetNode();
	FlagOnlyNode->bOverride_ConsoleVariablePreset = true;
	FMovieGraphApplyCVarPresetNodeTestAccessor::MigrateDeprecatedPreset(FlagOnlyNode);
	TestTrue(TEXT("Flag only: the override flag moved"), (FlagOnlyNode->bOverride_ConsoleVariablePresetAsset == 1) && (FlagOnlyNode->bOverride_ConsoleVariablePreset == 0));
	TestNull(TEXT("Flag only: there is still no preset"), FlagOnlyNode->ConsoleVariablePresetAsset.Get());

	// Pasting a node copied before the deprecation imports the deprecated property; PostEditImport migrates it
	UMovieGraphApplyCVarPresetNode* ImportedNode = Fixture.AddPresetNode();
	ImportedNode->ConsoleVariablePreset = Fixture.PresetB;
	ImportedNode->PostEditImport();
	TestTrue(TEXT("PostEditImport: the preset moved"), ImportedNode->ConsoleVariablePresetAsset == Fixture.PresetB);
	TestNull(TEXT("PostEditImport: the deprecated preset was cleared"), ImportedNode->ConsoleVariablePreset.GetObject());
	TestTrue(TEXT("PostEditImport: the unset override flag stays unset"), ImportedNode->bOverride_ConsoleVariablePresetAsset == 0);

	// An object that isn't a Console Variables Asset can't be moved, so it stays where it is (with a warning)
	UMovieGraphApplyCVarPresetNode* OtherObjectNode = Fixture.AddPresetNode();
	OtherObjectNode->ConsoleVariablePreset.SetObject(Fixture.Graph);
	OtherObjectNode->bOverride_ConsoleVariablePreset = true;
	AddExpectedMessage(TEXT("isn't a Console Variables Asset"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	FMovieGraphApplyCVarPresetNodeTestAccessor::MigrateDeprecatedPreset(OtherObjectNode);
	TestTrue(TEXT("Other object: the deprecated value is kept"), OtherObjectNode->ConsoleVariablePreset.GetObject() == Fixture.Graph);
	TestTrue(TEXT("Other object: the deprecated override flag is kept"), OtherObjectNode->bOverride_ConsoleVariablePreset == 1);
	TestNull(TEXT("Other object: nothing moved to the new property"), OtherObjectNode->ConsoleVariablePresetAsset.Get());
	TestNull(TEXT("Other object: there is no preset to apply"), OtherObjectNode->GetPresetAsset());
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	return true;
}

/**
* 1) Add an exposed entry for the deprecated preset (made by Expose Property as Pin before the deprecation, which never got a pin), then migrate
* 2) Verify the stale entry was removed, the preset isn't exposed in its place, and the node's pins didn't change
* 3) Verify a node whose preset is already exposed keeps its preset pin
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCVarPresetRemoveStaleExposedEntryTest, "VirtualProduction.MovieGraph.CVarPreset.RemoveStaleExposedEntry", CVarPresetTestFlags);
bool FMovieGraphCVarPresetRemoveStaleExposedEntryTest::RunTest(const FString& Parameters)
{
	const FCVarPresetFixture Fixture;
	UMovieGraphApplyCVarPresetNode* Node = Fixture.Node;
	Node->ConsoleVariablePresetAsset = Fixture.PresetA;

	FMovieGraphPropertyInfo DeprecatedEntry;
	DeprecatedEntry.Name = DeprecatedPresetPropertyName;
	DeprecatedEntry.ValueType = EMovieGraphValueType::None;
	FMovieGraphApplyCVarPresetNodeTestAccessor::AddExposedPropertyInfo(Node, DeprecatedEntry);
	Node->UpdatePins();
	TestNull(TEXT("Before migrating, the deprecated entry has no pin"), Node->GetInputPin(DeprecatedPresetPropertyName));
	const TArray<UMovieGraphPin*> InputPinsBeforeMigration = Node->GetInputPins();

	FMovieGraphApplyCVarPresetNodeTestAccessor::MigrateDeprecatedPreset(Node);

	const TArray<FMovieGraphPropertyInfo> ExposedProperties = Node->GetExposedProperties();
	TestNull(TEXT("The deprecated entry is gone"), FindPropertyInfo(ExposedProperties, DeprecatedPresetPropertyName));
	TestNull(TEXT("The preset isn't exposed in its place"), FindPropertyInfo(ExposedProperties, PresetPropertyName));
	TestEqual(TEXT("Nothing is exposed"), ExposedProperties.Num(), 0);
	TestNull(TEXT("The node has no preset pin"), Node->GetInputPin(PresetPropertyName));
	TestTrue(TEXT("The node's pins didn't change"), Node->GetInputPins() == InputPinsBeforeMigration);
	TestEqual(TEXT("The node is still identified by the preset's name"), Node->GetNodeInstanceName(), Fixture.PresetA->GetName());

	// A node that already exposes the preset only loses the deprecated entry
	UMovieGraphApplyCVarPresetNode* AlreadyExposedNode = Fixture.AddPresetNode();
	AlreadyExposedNode->PromotePropertyToPin(PresetPropertyName);
	FMovieGraphApplyCVarPresetNodeTestAccessor::AddExposedPropertyInfo(AlreadyExposedNode, DeprecatedEntry);
	FMovieGraphApplyCVarPresetNodeTestAccessor::MigrateDeprecatedPreset(AlreadyExposedNode);
	const TArray<FMovieGraphPropertyInfo> AlreadyExposedProperties = AlreadyExposedNode->GetExposedProperties();
	TestEqual(TEXT("Already exposed: one property is exposed"), AlreadyExposedProperties.Num(), 1);
	TestNotNull(TEXT("Already exposed: the preset is still exposed"), FindPropertyInfo(AlreadyExposedProperties, PresetPropertyName));
	TestPresetPin(*this, TEXT("Already exposed"), AlreadyExposedNode);

	return true;
}

/**
* 1) Verify the preset is offered as an object property (with the old promotion name) and the deprecated property isn't
* 2) Expose the preset as a pin, and verify the pin type
* 3) Verify that requesting the deprecated property reports an error that names its replacement
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCVarPresetPinCreatedTest, "VirtualProduction.MovieGraph.CVarPreset.PinCreated", CVarPresetTestFlags);
bool FMovieGraphCVarPresetPinCreatedTest::RunTest(const FString& Parameters)
{
	const FCVarPresetFixture Fixture;
	UMovieGraphApplyCVarPresetNode* Node = Fixture.Node;
	Node->ConsoleVariablePresetAsset = Fixture.PresetA;

	const TArray<FMovieGraphPropertyInfo> OverrideableProperties = Node->GetOverrideablePropertyInfo();
	TestNull(TEXT("The deprecated preset isn't overrideable"), FindPropertyInfo(OverrideableProperties, DeprecatedPresetPropertyName));
	if (const FMovieGraphPropertyInfo* PresetInfo = FindPropertyInfo(OverrideableProperties, PresetPropertyName); TestNotNull(TEXT("The preset is overrideable"), PresetInfo))
	{
		TestEqual(TEXT("The preset is an object property"), PresetInfo->ValueType, EMovieGraphValueType::Object);
		TestTrue(TEXT("The preset holds a Console Variables Asset"), PresetInfo->ValueTypeObject == UConsoleVariablesAsset::StaticClass());
		TestEqual(TEXT("Promoting the preset creates a variable with the old name"), PresetInfo->PromotionName, FName(TEXT("ConsoleVariablePreset")));
		TestEqual(TEXT("The preset's menu name"), FTextInspector::GetSourceStringRef(PresetInfo->ContextMenuName), FString(TEXT("Console Variable Preset")));
	}

	TestTrue(TEXT("Not exposed: the node is identified by the preset's name"), Node->GetNodeInstanceName() == Fixture.PresetA->GetName());

	Node->PromotePropertyToPin(PresetPropertyName);
	TestPresetPin(*this, TEXT("Exposed"), Node);
	TestEqual(TEXT("Exposed: the node is identified by its path"), Node->GetNodeInstanceName(), Node->GetPathName());

	// Duplicating a graph keeps its nodes' GUIDs, so the path keeps an exposed node in a duplicated graph from merging with the original
	const UMovieGraphConfig* DuplicatedGraph = DuplicateObject<UMovieGraphConfig>(Fixture.Graph, GetTransientPackage());
	const TObjectPtr<UMovieGraphNode>* DuplicatedNode = DuplicatedGraph
		? DuplicatedGraph->GetNodes().FindByPredicate([Node](const TObjectPtr<UMovieGraphNode>& InNode) { return InNode && (InNode->GetGuid() == Node->GetGuid()); })
		: nullptr;
	const UMovieGraphApplyCVarPresetNode* DuplicatedPresetNode = DuplicatedNode ? Cast<UMovieGraphApplyCVarPresetNode>(DuplicatedNode->Get()) : nullptr;
	if (TestNotNull(TEXT("Duplicated graph: the node keeps its GUID"), DuplicatedPresetNode))
	{
		TestNotEqual(TEXT("Duplicated graph: the node has a different identity"), DuplicatedPresetNode->GetNodeInstanceName(), Node->GetNodeInstanceName());
	}
#if WITH_EDITOR
	TestEqual(TEXT("Exposed: the node is labeled with the preset's name"), Node->GetNodeInstanceNameForDisplay(), Fixture.PresetA->GetName());
	TestTrue(TEXT("Exposed: the title names the preset"), Node->GetNodeTitle(true).ToString().Contains(Fixture.PresetA->GetName()));
#endif

	// -FatalScriptWarnings makes the error that a failed promotion reports fatal
	if (!FParse::Param(FCommandLine::Get(), TEXT("FatalScriptWarnings")))
	{
		AddExpectedError(TEXT("Use ConsoleVariablePresetAsset instead"), EAutomationExpectedErrorFlags::Contains, 1);
		AddExpectedErrorPlain(TEXT("[Empty] (FFrame::GetScriptCallstack() called from native code)"), EAutomationExpectedErrorFlags::Contains, -1);
		Node->PromotePropertyToPin(DeprecatedPresetPropertyName);
		TestNull(TEXT("The deprecated preset isn't exposed"), FindPropertyInfo(Node->GetExposedProperties(), DeprecatedPresetPropertyName));
	}

	// The descriptive title must not dereference a missing preset (the exposed node now has a name, its path)
	Node->ConsoleVariablePresetAsset = nullptr;
#if WITH_EDITOR
	TestTrue(TEXT("No preset: the descriptive title is the plain node title"), Node->GetNodeTitle(true).EqualTo(Node->GetNodeTitle(false)));
#endif
	FString Value;
	TestFalse(TEXT("No preset: there are no cvar values"), Node->GetDynamicPropertyValue(CVarShared, Value));

	// A cvar named like one of the node's own properties would be mistaken for that property during flattening, so it gets no dynamic property
	Node->ConsoleVariablePresetAsset = CreatePreset(TEXT("CVarPresetCollision"), { { PresetPropertyName.ToString(), TEXT("1") }, { CVarShared, TEXT("5") } });
	const TArray<FPropertyBagPropertyDesc> CollisionDescs = Node->GetDynamicPropertyDescriptions();
	TestFalse(TEXT("A cvar named like a node property has no dynamic property"), CollisionDescs.ContainsByPredicate([](const FPropertyBagPropertyDesc& Desc) { return Desc.Name == PresetPropertyName; }));
	TestTrue(TEXT("Other cvars still have dynamic properties"), CollisionDescs.ContainsByPredicate([](const FPropertyBagPropertyDesc& Desc) { return Desc.Name == FName(CVarShared); }));

	return true;
}

/**
* 1) Assign the deprecated preset after the node was created (as a script could), without migrating it
* 2) Verify a render applies the preset
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCVarPresetRuntimeFallbackTest, "VirtualProduction.MovieGraph.CVarPreset.RuntimeFallback", CVarPresetTestFlags);
bool FMovieGraphCVarPresetRuntimeFallbackTest::RunTest(const FString& Parameters)
{
	const FScopedTestCVars TestCVars;
	const FCVarPresetFixture Fixture;

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Fixture.Node->ConsoleVariablePreset = Fixture.PresetA;
	Fixture.Node->bOverride_ConsoleVariablePreset = true;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	TestTrue(TEXT("The node applies the deprecated preset"), Fixture.Node->GetPresetAsset() == Fixture.PresetA);
	TestEqual(TEXT("The node is identified by the deprecated preset's name"), Fixture.Node->GetNodeInstanceName(), Fixture.PresetA->GetName());
	TestAppliedCVars(*this, Fixture, TEXT("Deprecated preset"), 1.f, 10.f, CVarDefaultValue);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCVarPresetRuntimeReassignmentTest, "VirtualProduction.MovieGraph.CVarPreset.RuntimeReassignment", CVarPresetTestFlags);
bool FMovieGraphCVarPresetRuntimeReassignmentTest::RunTest(const FString& Parameters)
{
	const FScopedTestCVars TestCVars;
	const FCVarPresetFixture Fixture;
	UMovieGraphApplyCVarPresetNode* Node = Fixture.Node;

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Node->ConsoleVariablePreset = Fixture.PresetA;
	Node->bOverride_ConsoleVariablePreset = true;
	FMovieGraphApplyCVarPresetNodeTestAccessor::MigrateDeprecatedPreset(Node);
	TestAppliedCVars(*this, Fixture, TEXT("Migrated preset"), 1.f, 10.f, CVarDefaultValue);

	Node->ConsoleVariablePreset = Fixture.PresetB;
	Node->bOverride_ConsoleVariablePreset = true;
	TestTrue(TEXT("A runtime assignment replaces the migrated preset before evaluation"), Node->GetPresetAsset() == Fixture.PresetB);
	TestAppliedCVars(*this, Fixture, TEXT("Runtime replacement"), CVarDefaultValue, 20.f, 2.f);
	TestTrue(TEXT("Evaluation moved the replacement to the new property"), Node->ConsoleVariablePresetAsset == Fixture.PresetB);
	TestNull(TEXT("Evaluation cleared the deprecated preset"), Node->ConsoleVariablePreset.GetObject());
	// Evaluation in TestAppliedCVars clears the flag through the fixture, which static analysis can't see
	TestTrue(TEXT("Evaluation cleared the deprecated override flag"), Node->bOverride_ConsoleVariablePreset == 0); //-V547

	Node->ConsoleVariablePreset = Fixture.PresetC;
	Node->bOverride_ConsoleVariablePreset = true;
	TestAppliedCVars(*this, Fixture, TEXT("Repeated runtime replacement"), CVarDefaultValue, 30.f, CVarDefaultValue);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	Node->UpdateDynamicProperties();
	UMovieGraphVariable* CVarVariable = Fixture.Graph->AddVariable(TEXT("SharedOverride"));
	CVarVariable->SetValueType(EMovieGraphValueType::Float);
	CVarVariable->SetValueFloat(50.f);
	Fixture.WireVariable(CVarVariable, Node, FName(CVarShared));
	Fixture.WireVariable(Fixture.AddPresetVariable(TEXT("ConnectedPreset"), Fixture.PresetA), Node, PresetPropertyName);

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Node->ConsoleVariablePreset = Fixture.PresetB;
	Node->bOverride_ConsoleVariablePreset = true;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	TestAppliedCVars(*this, Fixture, TEXT("Connected preset wins and the cvar override survives"), 1.f, 50.f, CVarDefaultValue);
	const TArray<UMovieGraphApplyCVarPresetNode*> FlattenedNodes = GetFlattenedPresetNodes(Fixture.Flatten(*this));
	if (TestEqual(TEXT("One preset node is flattened"), FlattenedNodes.Num(), 1))
	{
		TestTrue(TEXT("The flattened node uses the connected preset"), FlattenedNodes[0]->GetPresetAsset() == Fixture.PresetA);
	}
	TestTrue(TEXT("The authored node keeps the migrated runtime replacement"), Node->ConsoleVariablePresetAsset == Fixture.PresetB);

	return true;
}

/**
* 1) Connect a variable whose default is preset B to a node whose preset is A
* 2) Verify B is applied instead of A
* 3) Override the variable on the job with preset C, and verify C is applied
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCVarPresetVariableDrivesPresetTest, "VirtualProduction.MovieGraph.CVarPreset.VariableDrivesPreset", CVarPresetTestFlags);
bool FMovieGraphCVarPresetVariableDrivesPresetTest::RunTest(const FString& Parameters)
{
	const FScopedTestCVars TestCVars;
	const FCVarPresetFixture Fixture;
	Fixture.Node->ConsoleVariablePresetAsset = Fixture.PresetA;
	Fixture.Node->bOverride_ConsoleVariablePresetAsset = true;

	TestAppliedCVars(*this, Fixture, TEXT("Authored preset"), 1.f, 10.f, CVarDefaultValue);

	UMovieGraphVariable* PresetVariable = Fixture.AddPresetVariable(TEXT("ConsoleVariablePreset"), Fixture.PresetB);
	Fixture.WireVariable(PresetVariable, Fixture.Node, PresetPropertyName);

	const TArray<UMovieGraphApplyCVarPresetNode*> FlattenedNodes = GetFlattenedPresetNodes(Fixture.Flatten(*this));
	if (TestEqual(TEXT("One preset node is flattened"), FlattenedNodes.Num(), 1))
	{
		TestTrue(TEXT("The flattened node applies the variable's preset"), FlattenedNodes[0]->GetPresetAsset() == Fixture.PresetB);
	}

	TestAppliedCVars(*this, Fixture, TEXT("Variable default"), CVarDefaultValue, 20.f, 2.f);

	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph);
	if (!TestNotNull(TEXT("The job has variable assignments"), JobAssignments))
	{
		return false;
	}

	TestTrue(TEXT("The job override is set"), JobAssignments->SetValueObject(PresetVariable, Fixture.PresetC));
	TestTrue(TEXT("The job override is enabled"), JobAssignments->SetVariableAssignmentEnableState(PresetVariable, true));
	TestAppliedCVars(*this, Fixture, TEXT("Job override"), CVarDefaultValue, 30.f, CVarDefaultValue);

	JobAssignments->SetVariableAssignmentEnableState(PresetVariable, false);
	TestAppliedCVars(*this, Fixture, TEXT("Job override disabled"), CVarDefaultValue, 20.f, 2.f);

	return true;
}

/**
* 1) Chain two nodes without a preset, each with its preset connected to a different variable
* 2) Verify both presets are applied, with the downstream node winning for the cvar both contain
* 3) Verify that two nodes with the same preset which isn't exposed are still merged
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCVarPresetTwoVariableDrivenNodesTest, "VirtualProduction.MovieGraph.CVarPreset.TwoVariableDrivenNodes", CVarPresetTestFlags);
bool FMovieGraphCVarPresetTwoVariableDrivenNodesTest::RunTest(const FString& Parameters)
{
	const FScopedTestCVars TestCVars;
	const FCVarPresetFixture Fixture;
	UMovieGraphApplyCVarPresetNode* DownstreamNode = Fixture.Node;
	UMovieGraphApplyCVarPresetNode* UpstreamNode = Fixture.AddPresetNode();
	Fixture.Graph->AddLabeledEdge(UpstreamNode, FName(), DownstreamNode, FName());

	Fixture.WireVariable(Fixture.AddPresetVariable(TEXT("UpstreamPreset"), Fixture.PresetA), UpstreamNode, PresetPropertyName);
	Fixture.WireVariable(Fixture.AddPresetVariable(TEXT("DownstreamPreset"), Fixture.PresetB), DownstreamNode, PresetPropertyName);

	TestNotEqual(TEXT("The exposed nodes have different identities"), UpstreamNode->GetNodeInstanceName(), DownstreamNode->GetNodeInstanceName());
	TestEqual(TEXT("Two preset nodes are flattened"), GetFlattenedPresetNodes(Fixture.Flatten(*this)).Num(), 2);
	TestAppliedCVars(*this, Fixture, TEXT("Two variable-driven nodes"), 1.f, 20.f, 2.f);

	// Nodes that don't expose the preset are still identified (and merged) by the preset's name, with the downstream node winning
	const FCVarPresetFixture MergeFixture;
	UMovieGraphApplyCVarPresetNode* MergedUpstreamNode = MergeFixture.AddPresetNode();
	MergeFixture.Graph->AddLabeledEdge(MergedUpstreamNode, FName(), MergeFixture.Node, FName());
	MergeFixture.Node->ConsoleVariablePresetAsset = MergeFixture.PresetA;
	MergedUpstreamNode->ConsoleVariablePresetAsset = MergeFixture.PresetA;
	TestEqual(TEXT("Unexposed nodes with the same preset have the same identity"), MergedUpstreamNode->GetNodeInstanceName(), MergeFixture.Node->GetNodeInstanceName());
	TestEqual(TEXT("Unexposed nodes with the same preset are merged"), GetFlattenedPresetNodes(MergeFixture.Flatten(*this)).Num(), 1);

	return true;
}

/**
* 1) Expose a cvar of the authored preset A as a pin and connect a variable to it, and connect a variable with preset B (which lacks that
*    cvar) to the preset pin
* 2) Verify B is applied, and the cvar override is still applied on top of it
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphCVarPresetPerCVarOverrideSurvivesTest, "VirtualProduction.MovieGraph.CVarPreset.PerCVarOverrideSurvives", CVarPresetTestFlags);
bool FMovieGraphCVarPresetPerCVarOverrideSurvivesTest::RunTest(const FString& Parameters)
{
	const FScopedTestCVars TestCVars;
	const FCVarPresetFixture Fixture;
	UMovieGraphApplyCVarPresetNode* Node = Fixture.Node;
	Node->ConsoleVariablePresetAsset = Fixture.PresetA;
	Node->bOverride_ConsoleVariablePresetAsset = true;
	Node->UpdateDynamicProperties();

	UMovieGraphVariable* CVarVariable = Fixture.Graph->AddVariable(TEXT("OnlyInAOverride"));
	CVarVariable->SetValueType(EMovieGraphValueType::Float);
	CVarVariable->SetValueFloat(5.f);
	Fixture.WireVariable(CVarVariable, Node, FName(CVarOnlyInA));
	if (!TestNotNull(TEXT("The cvar is exposed as a pin"), Node->GetInputPin(FName(CVarOnlyInA))))
	{
		return false;
	}

	TestAppliedCVars(*this, Fixture, TEXT("Authored preset with a cvar override"), 5.f, 10.f, CVarDefaultValue);

	Fixture.WireVariable(Fixture.AddPresetVariable(TEXT("ConsoleVariablePreset"), Fixture.PresetB), Node, PresetPropertyName);
	TestAppliedCVars(*this, Fixture, TEXT("Variable preset with a cvar override"), 5.f, 20.f, 2.f);

	return true;
}
} // namespace UE::MovieGraph::Private::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
