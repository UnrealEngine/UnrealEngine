// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "MovieGraphEditorTestUtilities.h"

#include "Customizations/Graph/MovieGraphMemberCustomization.h"
#include "Customizations/Graph/MovieJobVariableAssignmentsDetails.h"
#include "Customizations/JobCustomization.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphQuickRenderSettings.h"
#include "Graph/MovieGraphTraversalContext.h"
#include "Graph/MovieGraphValueContainer.h"
#include "Graph/Nodes/MovieGraphDeferredPassNode.h"
#include "Graph/Nodes/MovieGraphSubgraphNode.h"
#include "Graph/Nodes/MovieGraphVariableNode.h"
#include "HAL/FileManager.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "Math/Vector.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "MovieJobVariableAssignmentContainer.h"
#include "MoviePipelineQueue.h"
#include "MoviePipelineUtils.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "StructUtils/PropertyBag.h"
#include "StructUtils/StructView.h"
#include "StructUtilsMetadata.h"
#include "Templates/Function.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectHash.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::MovieGraph::Private::Tests
{
namespace
{
constexpr EAutomationTestFlags VariableEvaluationTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

/** The property on the Deferred Renderer node that the tests drive from a variable. */
FName GetWiredPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UMovieGraphDeferredRenderPassNode, SpatialSampleCount);
}

/** A graph with a Deferred Renderer node in its Globals branch, plus a job and a shot that use the graph. */
struct FVariableEvaluationFixture
{
	UMovieGraphConfig* Graph = nullptr;
	UMovieGraphDeferredRenderPassNode* DeferredNode = nullptr;
	UMoviePipelineExecutorJob* Job = nullptr;
	UMoviePipelineExecutorShot* Shot = nullptr;

	bool IsValid() const
	{
		return Graph && DeferredNode && Job && Shot;
	}

	FMovieGraphTraversalContext MakeContext(const bool bWithJob = true, const bool bWithShot = true) const
	{
		FMovieGraphTraversalContext Context;
		Context.RootGraph = Graph;
		Context.Job = bWithJob ? Job : nullptr;
		Context.Shot = bWithShot ? Shot : nullptr;
		Context.ShotCount = 1;
		return Context;
	}
};

UMovieGraphConfig* CreateGraphWithDeferredNode(const FName InGraphName, UMovieGraphDeferredRenderPassNode*& OutDeferredNode)
{
	OutDeferredNode = nullptr;

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig(InGraphName);
	if (!Graph)
	{
		return nullptr;
	}

	OutDeferredNode = Graph->ConstructRuntimeNode<UMovieGraphDeferredRenderPassNode>();
	if (OutDeferredNode)
	{
		Graph->AddLabeledEdge(OutDeferredNode, FName(), Graph->GetOutputNode(), UMovieGraphNode::GlobalsPinName);
	}

	return Graph;
}

/** Creates a job and a shot. The job only gets InGraph as its preset (and its variable assignments) if bAssignGraphToJob is set. */
void CreateJobAndShot(UMovieGraphConfig* InGraph, const bool bAssignGraphToJob, UMoviePipelineExecutorJob*& OutJob, UMoviePipelineExecutorShot*& OutShot)
{
	OutJob = NewObject<UMoviePipelineExecutorJob>(GetTransientPackage());
	OutShot = NewObject<UMoviePipelineExecutorShot>(OutJob);
	OutJob->ShotInfo.Add(OutShot);

	if (bAssignGraphToJob)
	{
		OutJob->SetGraphPreset(InGraph);
	}
}

FVariableEvaluationFixture MakeFixture(const FName InGraphName)
{
	FVariableEvaluationFixture Fixture;
	Fixture.Graph = CreateGraphWithDeferredNode(InGraphName, Fixture.DeferredNode);
	if (Fixture.Graph)
	{
		constexpr bool bAssignGraphToJob = true;
		CreateJobAndShot(Fixture.Graph, bAssignGraphToJob, Fixture.Job, Fixture.Shot);
	}

	return Fixture;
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

/** Exposes InPropertyName on InNode as a pin and connects a new variable node for InVariable to it. */
void WireVariableToProperty(UMovieGraphConfig* InGraph, UMovieGraphVariable* InVariable, UMovieGraphNode* InNode, const FName InPropertyName)
{
	InNode->PromotePropertyToPin(InPropertyName);

	UMovieGraphVariableNode* VariableNode = InGraph->ConstructRuntimeNode<UMovieGraphVariableNode>();
	VariableNode->SetVariable(InVariable);
	InGraph->AddLabeledEdge(VariableNode, FName(InVariable->GetMemberName()), InNode, InPropertyName);
}

void SetInt32Override(UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable, const int32 InValue, const bool bInEnable)
{
	InAssignments->SetValueInt32(InVariable, InValue);
	InAssignments->SetVariableAssignmentEnableState(InVariable, bInEnable);
}

/**
 * Resolves an int32 variable using the context's assignments as they are, without bringing them up to date first (like a render of a
 * queue whose serialized assignments may be stale). Returns INDEX_NONE if the variable couldn't be resolved as an int32.
 */
int32 ResolveInt32WithExistingAssignments(UMovieGraphVariable* InVariable, const FMovieGraphTraversalContext& InContext)
{
	TObjectPtr<UMovieGraphValueContainer> ValueContainer;
	int32 Value = 0;
	if (UMovieGraphVariableNode::GetResolvedVariableValue(InVariable, &InContext, ValueContainer) && ValueContainer && ValueContainer->GetValueInt32(Value))
	{
		return Value;
	}

	return INDEX_NONE;
}

/** Finds the first widget of type InWidgetType in the hierarchy rooted at InWidget (including InWidget itself). */
TSharedPtr<SWidget> FindWidgetOfTypeInHierarchy(const TSharedPtr<SWidget>& InWidget, const FName InWidgetType)
{
	if (!InWidget.IsValid())
	{
		return nullptr;
	}

	if (InWidget->GetType() == InWidgetType)
	{
		return InWidget;
	}

	FChildren* Children = InWidget->GetChildren();
	for (int32 ChildIndex = 0; Children && (ChildIndex < Children->Num()); ++ChildIndex)
	{
		if (TSharedPtr<SWidget> FoundWidget = FindWidgetOfTypeInHierarchy(Children->GetChildAt(ChildIndex), InWidgetType))
		{
			return FoundWidget;
		}
	}

	return nullptr;
}

/** Finds the details row (searching recursively) generated by InGenerator whose filter strings include InFilterString. */
TSharedPtr<IDetailTreeNode> FindDetailsRowByFilterString(const IPropertyRowGenerator& InGenerator, const FString& InFilterString)
{
	TArray<TSharedRef<IDetailTreeNode>> NodesToVisit = InGenerator.GetRootTreeNodes();
	while (!NodesToVisit.IsEmpty())
	{
		const TSharedRef<IDetailTreeNode> Node = NodesToVisit.Pop();
		TArray<FString> FilterStrings;
		Node->GetFilterStrings(FilterStrings);
		if ((Node->GetNodeType() != EDetailNodeType::Category) && FilterStrings.Contains(InFilterString))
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

/** Flattens the graph and reports what the tests care about. */
struct FEvaluationResult
{
	FEvaluationResult(FAutomationTestBase& InTest, UMovieGraphConfig* InGraph, const FMovieGraphTraversalContext& InContext)
		: Test(InTest)
	{
		FString FlattenError;
		EvaluatedConfig = InGraph->CreateFlattenedGraph(InContext, FlattenError);
		if (!EvaluatedConfig)
		{
			Test.AddError(FString::Printf(TEXT("Unable to flatten the graph: %s"), *FlattenError));
		}
	}

	UMovieGraphValueContainer* GetVariableValue(const FString& InVariableName) const
	{
		UMovieGraphValueContainer* ValueContainer = nullptr;
		if (!EvaluatedConfig || !EvaluatedConfig->GetVariableValueByName(InVariableName, ValueContainer))
		{
			return nullptr;
		}

		return ValueContainer;
	}

	/** Tests the evaluated value of an int32 variable. */
	void TestVariable(const FString& InWhat, const FString& InVariableName, const int32 InExpectedValue) const
	{
		const UMovieGraphValueContainer* ValueContainer = GetVariableValue(InVariableName);
		int32 Value = 0;
		if (Test.TestTrue(FString::Printf(TEXT("%s: variable '%s' is evaluated as an int32"), *InWhat, *InVariableName), ValueContainer && ValueContainer->GetValueInt32(Value)))
		{
			Test.TestEqual(FString::Printf(TEXT("%s: variable '%s'"), *InWhat, *InVariableName), Value, InExpectedValue);
		}
	}

	/** Tests the value that reached the Deferred Renderer property which a variable is wired into. */
	void TestWiredProperty(const FString& InWhat, const int32 InExpectedValue) const
	{
		constexpr bool bIncludeCDOs = false;
		constexpr bool bExactMatch = true;
		const UMovieGraphDeferredRenderPassNode* EvaluatedNode = EvaluatedConfig
			? Cast<UMovieGraphDeferredRenderPassNode>(EvaluatedConfig->GetSettingForBranch(UMovieGraphDeferredRenderPassNode::StaticClass(), UMovieGraphNode::GlobalsPinName, bIncludeCDOs, bExactMatch))
			: nullptr;
		if (Test.TestNotNull(FString::Printf(TEXT("%s: the Deferred Renderer node is evaluated"), *InWhat), EvaluatedNode))
		{
			Test.TestEqual(FString::Printf(TEXT("%s: wired property"), *InWhat), EvaluatedNode->SpatialSampleCount, InExpectedValue);
		}
	}

	/** Tests both the evaluated variable and the property it is wired into. */
	void TestVariableAndWiredProperty(const FString& InWhat, const FString& InVariableName, const int32 InExpectedValue) const
	{
		TestVariable(InWhat, InVariableName, InExpectedValue);
		TestWiredProperty(InWhat, InExpectedValue);
	}

	FAutomationTestBase& Test;
	UMovieGraphEvaluatedConfig* EvaluatedConfig = nullptr;
};
}

/**
* 1) Wire a variable into a node property
* 2) Flatten without a job, with only a job, and with a job and a shot that have no overrides enabled
* 3) Verify the variable's default value is used every time
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationDefaultValueTest, "VirtualProduction.MovieGraph.VariableEvaluation.DefaultValue", VariableEvaluationTestFlags);
bool FVariableEvaluationDefaultValueTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationDefaultValueTest");
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "SampleCount", 3) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph, job, shot, or variable."));
		return false;
	}

	WireVariableToProperty(Fixture.Graph, Variable, Fixture.DeferredNode, GetWiredPropertyName());

	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext(false, false)).TestVariableAndWiredProperty(TEXT("No job"), TEXT("SampleCount"), 3);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext(true, false)).TestVariableAndWiredProperty(TEXT("Job only"), TEXT("SampleCount"), 3);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Job and shot"), TEXT("SampleCount"), 3);

	Variable->SetValueInt32(4);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Changed default"), TEXT("SampleCount"), 4);

	return true;
}

/**
* 1) Override a variable on the job, then also on the shot (as an override of the job's graph)
* 2) Verify the shot override wins over the job override, and the job override wins over the default
* 3) Disable the overrides again one at a time and verify evaluation falls back accordingly
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationOverridePrecedenceTest, "VirtualProduction.MovieGraph.VariableEvaluation.OverridePrecedence", VariableEvaluationTestFlags);
bool FVariableEvaluationOverridePrecedenceTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationOverridePrecedenceTest");
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "SampleCount", 3) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph, job, shot, or variable."));
		return false;
	}

	WireVariableToProperty(Fixture.Graph, Variable, Fixture.DeferredNode, GetWiredPropertyName());

	constexpr bool bIsForPrimaryOverrides = true;
	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph);
	UMovieJobVariableAssignmentContainer* ShotAssignments = Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph, bIsForPrimaryOverrides);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments) || !TestNotNull(TEXT("Shot assignments exist"), ShotAssignments))
	{
		return false;
	}

	SetInt32Override(JobAssignments, Variable, 5, true);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Job override"), TEXT("SampleCount"), 5);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext(true, false)).TestVariableAndWiredProperty(TEXT("Job override without a shot"), TEXT("SampleCount"), 5);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext(false, false)).TestVariableAndWiredProperty(TEXT("Job override without a job in context"), TEXT("SampleCount"), 3);

	SetInt32Override(ShotAssignments, Variable, 7, true);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Shot override over job override"), TEXT("SampleCount"), 7);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext(true, false)).TestVariableAndWiredProperty(TEXT("Shot override without the shot in context"), TEXT("SampleCount"), 5);

	ShotAssignments->SetVariableAssignmentEnableState(Variable, false);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Shot override disabled"), TEXT("SampleCount"), 5);

	JobAssignments->SetVariableAssignmentEnableState(Variable, false);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Both overrides disabled"), TEXT("SampleCount"), 3);

	// A shot override on its own applies even though the job's override is disabled
	ShotAssignments->SetVariableAssignmentEnableState(Variable, true);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Shot override only"), TEXT("SampleCount"), 7);

	return true;
}

/**
* 1) Set override values on the job and the shot without enabling them
* 2) Verify the overrides report as disabled and that evaluation uses the variable's default
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationDisabledOverrideTest, "VirtualProduction.MovieGraph.VariableEvaluation.DisabledOverride", VariableEvaluationTestFlags);
bool FVariableEvaluationDisabledOverrideTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationDisabledOverrideTest");
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "SampleCount", 3) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph, job, shot, or variable."));
		return false;
	}

	WireVariableToProperty(Fixture.Graph, Variable, Fixture.DeferredNode, GetWiredPropertyName());

	constexpr bool bIsForPrimaryOverrides = true;
	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph);
	UMovieJobVariableAssignmentContainer* ShotAssignments = Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph, bIsForPrimaryOverrides);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments) || !TestNotNull(TEXT("Shot assignments exist"), ShotAssignments))
	{
		return false;
	}

	TestTrue(TEXT("Job override value can be set while disabled"), JobAssignments->SetValueInt32(Variable, 5));
	TestTrue(TEXT("Shot override value can be set while disabled"), ShotAssignments->SetValueInt32(Variable, 7));

	bool bIsJobOverrideEnabled = true;
	bool bIsShotOverrideEnabled = true;
	TestTrue(TEXT("Job override has an enable state"), JobAssignments->GetVariableAssignmentEnableState(Variable, bIsJobOverrideEnabled));
	TestTrue(TEXT("Shot override has an enable state"), ShotAssignments->GetVariableAssignmentEnableState(Variable, bIsShotOverrideEnabled));
	TestFalse(TEXT("Job override starts disabled"), bIsJobOverrideEnabled);
	TestFalse(TEXT("Shot override starts disabled"), bIsShotOverrideEnabled);

	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Disabled overrides"), TEXT("SampleCount"), 3);

	int32 StoredJobValue = 0;
	TestTrue(TEXT("Disabled job override keeps its value after evaluation"), JobAssignments->GetValueInt32(Variable, StoredJobValue) && (StoredJobValue == 5));

	return true;
}

/**
* 1) Override bool, float, string and int32 variables on the job
* 2) Verify each evaluated variable has the overridden value in its own type, and that the variables left alone keep their defaults
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationValueTypesTest, "VirtualProduction.MovieGraph.VariableEvaluation.ValueTypes", VariableEvaluationTestFlags);
bool FVariableEvaluationValueTypesTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationValueTypesTest");
	if (!Fixture.IsValid())
	{
		AddError(TEXT("Unable to create the graph, job, or shot."));
		return false;
	}

	UMovieGraphVariable* BoolVariable = Fixture.Graph->AddVariable("BoolVariable");
	BoolVariable->SetValueType(EMovieGraphValueType::Bool);
	BoolVariable->SetValueBool(false);

	UMovieGraphVariable* FloatVariable = Fixture.Graph->AddVariable("FloatVariable");
	FloatVariable->SetValueType(EMovieGraphValueType::Float);
	FloatVariable->SetValueFloat(1.5f);

	UMovieGraphVariable* StringVariable = Fixture.Graph->AddVariable("StringVariable");
	StringVariable->SetValueType(EMovieGraphValueType::String);
	StringVariable->SetValueString(TEXT("Default"));

	UMovieGraphVariable* Int32Variable = AddInt32Variable(Fixture.Graph, "Int32Variable", 3);
	UMovieGraphVariable* UntouchedVariable = AddInt32Variable(Fixture.Graph, "UntouchedVariable", 11);

	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments))
	{
		return false;
	}

	TestEqual(TEXT("Every variable has an assignment"), JobAssignments->GetNumAssignments(), 5u);

	TestTrue(TEXT("Bool override is set"), JobAssignments->SetValueBool(BoolVariable, true) && JobAssignments->SetVariableAssignmentEnableState(BoolVariable, true));
	TestTrue(TEXT("Float override is set"), JobAssignments->SetValueFloat(FloatVariable, 4.25f) && JobAssignments->SetVariableAssignmentEnableState(FloatVariable, true));
	TestTrue(TEXT("String override is set"), JobAssignments->SetValueString(StringVariable, TEXT("Overridden")) && JobAssignments->SetVariableAssignmentEnableState(StringVariable, true));
	TestTrue(TEXT("Int32 override is set"), JobAssignments->SetValueInt32(Int32Variable, 5) && JobAssignments->SetVariableAssignmentEnableState(Int32Variable, true));

	const FEvaluationResult Result(*this, Fixture.Graph, Fixture.MakeContext());

	bool bBoolValue = false;
	const UMovieGraphValueContainer* BoolValue = Result.GetVariableValue(TEXT("BoolVariable"));
	TestTrue(TEXT("Bool variable is overridden"), BoolValue && BoolValue->GetValueBool(bBoolValue) && bBoolValue);

	float FloatValue = 0.f;
	const UMovieGraphValueContainer* FloatValueContainer = Result.GetVariableValue(TEXT("FloatVariable"));
	TestTrue(TEXT("Float variable is overridden"), FloatValueContainer && FloatValueContainer->GetValueFloat(FloatValue) && FMath::IsNearlyEqual(FloatValue, 4.25f));

	FString StringValue;
	const UMovieGraphValueContainer* StringValueContainer = Result.GetVariableValue(TEXT("StringVariable"));
	TestTrue(TEXT("String variable is evaluated as a string"), StringValueContainer && StringValueContainer->GetValueString(StringValue));
	TestEqual(TEXT("String variable is overridden"), StringValue, FString(TEXT("Overridden")));

	Result.TestVariable(TEXT("Int32 override"), TEXT("Int32Variable"), 5);
	Result.TestVariable(TEXT("Variable without an enabled override"), TEXT("UntouchedVariable"), 11);
	TestNotNull(TEXT("Untouched variable exists"), UntouchedVariable);

	return true;
}

/**
* 1) Give the shot its own graph preset, separate from the job's graph
* 2) Verify an override in the shot's own assignments applies when the shot's graph is evaluated
* 3) Verify the shot's override of the job's graph is kept separately and does not leak into the shot's own graph
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationShotGraphTest, "VirtualProduction.MovieGraph.VariableEvaluation.ShotGraph", VariableEvaluationTestFlags);
bool FVariableEvaluationShotGraphTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationShotGraphTest_JobGraph");
	UMovieGraphDeferredRenderPassNode* ShotDeferredNode = nullptr;
	UMovieGraphConfig* ShotGraph = CreateGraphWithDeferredNode("VariableEvaluationShotGraphTest_ShotGraph", ShotDeferredNode);
	UMovieGraphVariable* JobVariable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "JobSampleCount", 3) : nullptr;
	UMovieGraphVariable* ShotVariable = (ShotGraph && ShotDeferredNode) ? AddInt32Variable(ShotGraph, "ShotSampleCount", 2) : nullptr;
	if (!JobVariable || !ShotVariable)
	{
		AddError(TEXT("Unable to create the graphs, job, shot, or variables."));
		return false;
	}

	WireVariableToProperty(Fixture.Graph, JobVariable, Fixture.DeferredNode, GetWiredPropertyName());
	WireVariableToProperty(ShotGraph, ShotVariable, ShotDeferredNode, GetWiredPropertyName());
	Fixture.Shot->SetGraphPreset(ShotGraph);

	FMovieGraphTraversalContext ShotGraphContext = Fixture.MakeContext();
	ShotGraphContext.RootGraph = ShotGraph;

	FEvaluationResult(*this, ShotGraph, ShotGraphContext).TestVariableAndWiredProperty(TEXT("Shot graph default"), TEXT("ShotSampleCount"), 2);

	constexpr bool bIsForPrimaryOverrides = true;
	UMovieJobVariableAssignmentContainer* ShotGraphAssignments = Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(ShotGraph);
	UMovieJobVariableAssignmentContainer* PrimaryOverrideAssignments = Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph, bIsForPrimaryOverrides);
	if (!TestNotNull(TEXT("Shot graph assignments exist"), ShotGraphAssignments) || !TestNotNull(TEXT("Primary override assignments exist"), PrimaryOverrideAssignments))
	{
		return false;
	}

	TestNotEqual(TEXT("The shot keeps separate assignments for its own graph and for the job's graph"), ShotGraphAssignments, PrimaryOverrideAssignments);

	SetInt32Override(ShotGraphAssignments, ShotVariable, 9, true);
	FEvaluationResult(*this, ShotGraph, ShotGraphContext).TestVariableAndWiredProperty(TEXT("Shot graph override"), TEXT("ShotSampleCount"), 9);

	SetInt32Override(PrimaryOverrideAssignments, JobVariable, 7, true);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Shot override of the job graph"), TEXT("JobSampleCount"), 7);
	FEvaluationResult(*this, ShotGraph, ShotGraphContext).TestVariableAndWiredProperty(TEXT("Shot graph override is unaffected"), TEXT("ShotSampleCount"), 9);

	// The job can hold assignments for the shot's graph too, but the shot's own assignments take precedence over them
	UMovieJobVariableAssignmentContainer* JobAssignmentsForShotGraph = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(ShotGraph);
	if (!TestNotNull(TEXT("Job assignments for the shot's graph exist"), JobAssignmentsForShotGraph))
	{
		return false;
	}

	SetInt32Override(JobAssignmentsForShotGraph, ShotVariable, 4, true);
	FEvaluationResult(*this, ShotGraph, ShotGraphContext).TestVariableAndWiredProperty(TEXT("Shot graph override over a job override"), TEXT("ShotSampleCount"), 9);

	return true;
}

/**
* 1) Override a variable at the shot level, then restrict the variable to the job level
* 2) Verify the shot override stops applying and can no longer be set, while a job override still applies
* 3) Lift the restriction and verify the old shot override does not come back
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationJobRestrictedVariableTest, "VirtualProduction.MovieGraph.VariableEvaluation.JobRestrictedVariable", VariableEvaluationTestFlags);
bool FVariableEvaluationJobRestrictedVariableTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationJobRestrictedVariableTest");
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "SampleCount", 3) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph, job, shot, or variable."));
		return false;
	}

	WireVariableToProperty(Fixture.Graph, Variable, Fixture.DeferredNode, GetWiredPropertyName());

	constexpr bool bIsForPrimaryOverrides = true;
	UMovieJobVariableAssignmentContainer* ShotAssignments = Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph, bIsForPrimaryOverrides);
	if (!TestNotNull(TEXT("Shot assignments exist"), ShotAssignments))
	{
		return false;
	}

	SetInt32Override(ShotAssignments, Variable, 7, true);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Unrestricted shot override"), TEXT("SampleCount"), 7);

	Variable->SetRestrictedToJob(true);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Restricted variable ignores the shot override"), TEXT("SampleCount"), 3);

	ShotAssignments = Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph, bIsForPrimaryOverrides);
	TestEqual(TEXT("The shot has no assignment for a restricted variable"), ShotAssignments->GetNumAssignments(), 0u);
	TestFalse(TEXT("A restricted variable cannot be enabled at the shot level"), ShotAssignments->SetVariableAssignmentEnableState(Variable, true));

	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments))
	{
		return false;
	}

	SetInt32Override(JobAssignments, Variable, 5, true);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Restricted variable uses the job override"), TEXT("SampleCount"), 5);

	Variable->SetRestrictedToJob(false);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Lifting the restriction does not restore the shot override"), TEXT("SampleCount"), 5);

	ShotAssignments = Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph, bIsForPrimaryOverrides);
	bool bIsShotOverrideEnabled = true;
	TestTrue(TEXT("The shot has an assignment again once the restriction is lifted"), ShotAssignments->GetVariableAssignmentEnableState(Variable, bIsShotOverrideEnabled));
	TestFalse(TEXT("The new shot assignment is disabled"), bIsShotOverrideEnabled);

	return true;
}

/**
* 1) Override a variable on the job and on the shot, then disable exposure for the variable
* 2) Verify the existing overrides are ignored before anything refreshes the assignments, and that evaluation uses the graph's value
* 3) Verify the refreshed job and shot assignments no longer hold the variable and can't set it, while a sibling variable keeps its override
* 4) Verify the toggle is undoable, that exposing the variable again gives it fresh, disabled assignments, and that duplicating keeps the flag
* 5) Verify global variables are never exposed, and that setting the flag on one does nothing
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationExposeAsOverrideTest, "VirtualProduction.MovieGraph.VariableEvaluation.ExposeAsOverride", VariableEvaluationTestFlags);
bool FVariableEvaluationExposeAsOverrideTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationExposeAsOverrideTest");
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "SampleCount", 3) : nullptr;
	UMovieGraphVariable* SiblingVariable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "SiblingValue", 11) : nullptr;
	if (!Variable || !SiblingVariable)
	{
		AddError(TEXT("Unable to create the graph, job, shot, or variables."));
		return false;
	}

	WireVariableToProperty(Fixture.Graph, Variable, Fixture.DeferredNode, GetWiredPropertyName());
	TestTrue(TEXT("Variables are exposed as overrides by default"), Variable->IsExposedAsOverride());

	constexpr bool bIsForPrimaryOverrides = true;
	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph);
	UMovieJobVariableAssignmentContainer* ShotAssignments = Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph, bIsForPrimaryOverrides);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments) || !TestNotNull(TEXT("Shot assignments exist"), ShotAssignments))
	{
		return false;
	}

	SetInt32Override(JobAssignments, Variable, 5, true);
	SetInt32Override(ShotAssignments, Variable, 7, true);
	SetInt32Override(JobAssignments, SiblingVariable, 12, true);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Before disabling exposure"), TEXT("SampleCount"), 7);

	int32 NumVariableChangedBroadcasts = 0;
	const FDelegateHandle VariableChangedHandle = Variable->OnMovieGraphVariableChangedDelegate.AddLambda([&NumVariableChangedBroadcasts](UMovieGraphMember*)
	{
		++NumVariableChangedBroadcasts;
	});

	Variable->SetExposeAsOverride(false);
	Variable->SetExposeAsOverride(false);
	Variable->OnMovieGraphVariableChangedDelegate.Remove(VariableChangedHandle);
	TestFalse(TEXT("The variable is not exposed as an override"), Variable->IsExposedAsOverride());
	TestEqual(TEXT("Changing the flag notifies listeners once; setting the same value again doesn't"), NumVariableChangedBroadcasts, 1);

	// Nothing has refreshed the assignments yet, so they still hold the overrides (like a queue saved before the variable was unexposed)
	TestEqual(TEXT("The job's stale assignment is still there"), JobAssignments->GetNumAssignments(), 2u);
	TestEqual(TEXT("The shot's stale assignment is still there"), ShotAssignments->GetNumAssignments(), 2u);
	TestEqual(TEXT("Stale overrides are ignored (job and shot)"), ResolveInt32WithExistingAssignments(Variable, Fixture.MakeContext()), 3);
	TestEqual(TEXT("Stale overrides are ignored (job only)"), ResolveInt32WithExistingAssignments(Variable, Fixture.MakeContext(true, false)), 3);
	TestEqual(TEXT("A sibling's override still applies"), ResolveInt32WithExistingAssignments(SiblingVariable, Fixture.MakeContext()), 12);

	{
		const FEvaluationResult Result(*this, Fixture.Graph, Fixture.MakeContext());
		Result.TestVariableAndWiredProperty(TEXT("Unexposed variable"), TEXT("SampleCount"), 3);
		Result.TestVariable(TEXT("Sibling of an unexposed variable"), TEXT("SiblingValue"), 12);
	}
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext(true, false)).TestVariableAndWiredProperty(TEXT("Unexposed variable without a shot"), TEXT("SampleCount"), 3);

	TestTrue(TEXT("Refreshing keeps the job's assignments object"), Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph) == JobAssignments);
	TestTrue(TEXT("Refreshing keeps the shot's assignments object"), Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph, bIsForPrimaryOverrides) == ShotAssignments);
	TestEqual(TEXT("The job has no assignment for an unexposed variable"), JobAssignments->GetNumAssignments(), 1u);
	TestEqual(TEXT("The shot has no assignment for an unexposed variable"), ShotAssignments->GetNumAssignments(), 1u);
	TestFalse(TEXT("An unexposed variable can't be enabled on the job"), JobAssignments->SetVariableAssignmentEnableState(Variable, true));
	TestFalse(TEXT("An unexposed variable can't be enabled on the shot"), ShotAssignments->SetVariableAssignmentEnableState(Variable, true));
	TestFalse(TEXT("An unexposed variable can't be set on the job"), JobAssignments->SetValueInt32(Variable, 9));
	int32 UnexposedValue = 0;
	TestFalse(TEXT("An unexposed variable has no value on the job"), JobAssignments->GetValueInt32(Variable, UnexposedValue));
	bool bIsUnexposedOverrideEnabled = false;
	TestFalse(TEXT("An unexposed variable has no enable state on the shot"), ShotAssignments->GetVariableAssignmentEnableState(Variable, bIsUnexposedOverrideEnabled));

	bool bIsSiblingOverrideEnabled = false;
	int32 SiblingValue = 0;
	TestTrue(TEXT("The sibling's job override is kept"), JobAssignments->GetVariableAssignmentEnableState(SiblingVariable, bIsSiblingOverrideEnabled) && bIsSiblingOverrideEnabled
		&& JobAssignments->GetValueInt32(SiblingVariable, SiblingValue) && (SiblingValue == 12));

	// Exposing the variable again, in an undoable transaction
	{
		const FScopedTransaction Transaction(INVTEXT("Expose Variable as Override"));
		Variable->SetExposeAsOverride(true);
	}
	TestTrue(TEXT("The variable is exposed as an override again"), Variable->IsExposedAsOverride());
	if (TestNotNull(TEXT("The editor exists"), GEditor))
	{
		GEditor->UndoTransaction();
		TestFalse(TEXT("Undo disables exposure again"), Variable->IsExposedAsOverride());
		GEditor->RedoTransaction();
		TestTrue(TEXT("Redo enables exposure again"), Variable->IsExposedAsOverride());
	}

	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Exposing the variable again does not restore its old overrides"), TEXT("SampleCount"), 3);

	JobAssignments = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph);
	ShotAssignments = Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph, bIsForPrimaryOverrides);
	TestEqual(TEXT("The job has an assignment for every variable again"), JobAssignments->GetNumAssignments(), 2u);
	TestEqual(TEXT("The shot has an assignment for every variable again"), ShotAssignments->GetNumAssignments(), 2u);

	bool bIsJobOverrideEnabled = true;
	bool bIsShotOverrideEnabled = true;
	int32 JobValue = 0;
	TestTrue(TEXT("The job has an assignment again"), JobAssignments->GetVariableAssignmentEnableState(Variable, bIsJobOverrideEnabled));
	TestTrue(TEXT("The shot has an assignment again"), ShotAssignments->GetVariableAssignmentEnableState(Variable, bIsShotOverrideEnabled));
	TestFalse(TEXT("The job's new assignment is disabled"), bIsJobOverrideEnabled);
	TestFalse(TEXT("The shot's new assignment is disabled"), bIsShotOverrideEnabled);
	TestTrue(TEXT("The job's new assignment starts at the graph's value"), JobAssignments->GetValueInt32(Variable, JobValue) && (JobValue == 3));

	SetInt32Override(JobAssignments, Variable, 6, true);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("The variable can be overridden again"), TEXT("SampleCount"), 6);

	// Duplicating a variable keeps the flag
	Variable->SetExposeAsOverride(false);
	const UMovieGraphVariable* DuplicatedVariable = Fixture.Graph->DuplicateVariable(Variable);
	const UMovieGraphVariable* DuplicatedSiblingVariable = Fixture.Graph->DuplicateVariable(SiblingVariable);
	TestTrue(TEXT("A duplicate of an unexposed variable is unexposed"), DuplicatedVariable && !DuplicatedVariable->IsExposedAsOverride());
	TestTrue(TEXT("A duplicate of an exposed variable is exposed"), DuplicatedSiblingVariable && DuplicatedSiblingVariable->IsExposedAsOverride());
	TestEqual(TEXT("Only the exposed variables get job assignments"),
		Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph)->GetNumAssignments(), 2u);

	// Global variables can never be overridden, so they're never exposed and the setter ignores them
	constexpr bool bIncludeGlobal = true;
	const TArray<UMovieGraphVariable*> AllVariables = Fixture.Graph->GetVariables(bIncludeGlobal);
	UMovieGraphVariable* const* GlobalVariablePtr = AllVariables.FindByPredicate([](const UMovieGraphVariable* InVariable)
	{
		return InVariable && InVariable->IsGlobal();
	});
	if (TestNotNull(TEXT("The graph has a global variable"), GlobalVariablePtr) && TestNotNull(TEXT("The editor exists"), GEditor))
	{
		UMovieGraphVariable* GlobalVariable = *GlobalVariablePtr;
		TestFalse(TEXT("A global variable is not exposed as an override"), GlobalVariable->IsExposedAsOverride());

		int32 NumGlobalChangedBroadcasts = 0;
		const FDelegateHandle GlobalChangedHandle = GlobalVariable->OnMovieGraphVariableChangedDelegate.AddLambda([&NumGlobalChangedBroadcasts](UMovieGraphMember*)
		{
			++NumGlobalChangedBroadcasts;
		});

		{
			const FScopedTransaction Transaction(INVTEXT("Set Global Variable Expose as Override"));
			GlobalVariable->SetExposeAsOverride(false);
			GlobalVariable->SetExposeAsOverride(true);
		}
		GlobalVariable->OnMovieGraphVariableChangedDelegate.Remove(GlobalChangedHandle);

		TestFalse(TEXT("A global variable is still not exposed after setting the flag"), GlobalVariable->IsExposedAsOverride());
		TestEqual(TEXT("Setting the flag on a global variable doesn't notify listeners"), NumGlobalChangedBroadcasts, 0);
		TestFalse(TEXT("Setting the flag on a global variable doesn't modify it"), GEditor->Trans->IsObjectInTransactionBuffer(GlobalVariable));

		const UMovieGraphVariable* DuplicatedGlobalVariable = Fixture.Graph->DuplicateVariable(GlobalVariable);
		TestTrue(TEXT("A duplicate of a global variable is a regular, exposed variable"),
			DuplicatedGlobalVariable && !DuplicatedGlobalVariable->IsGlobal() && DuplicatedGlobalVariable->IsExposedAsOverride());
	}

	return true;
}

/**
* 1) Give the shot its own graph preset, and override that graph's variable on the shot
* 2) Disable exposure for the variable
* 3) Verify the shot's override is ignored (before and after a refresh), and that the shot's and the job's assignments for that graph drop the variable
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationExposeAsOverrideShotGraphTest, "VirtualProduction.MovieGraph.VariableEvaluation.ExposeAsOverrideShotGraph", VariableEvaluationTestFlags);
bool FVariableEvaluationExposeAsOverrideShotGraphTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationExposeAsOverrideShotGraphTest_JobGraph");
	UMovieGraphDeferredRenderPassNode* ShotDeferredNode = nullptr;
	UMovieGraphConfig* ShotGraph = CreateGraphWithDeferredNode("VariableEvaluationExposeAsOverrideShotGraphTest_ShotGraph", ShotDeferredNode);
	UMovieGraphVariable* ShotVariable = (Fixture.IsValid() && ShotGraph && ShotDeferredNode) ? AddInt32Variable(ShotGraph, "ShotSampleCount", 2) : nullptr;
	if (!ShotVariable)
	{
		AddError(TEXT("Unable to create the graphs, job, shot, or variable."));
		return false;
	}

	WireVariableToProperty(ShotGraph, ShotVariable, ShotDeferredNode, GetWiredPropertyName());
	Fixture.Shot->SetGraphPreset(ShotGraph);

	FMovieGraphTraversalContext ShotGraphContext = Fixture.MakeContext();
	ShotGraphContext.RootGraph = ShotGraph;

	UMovieJobVariableAssignmentContainer* ShotGraphAssignments = Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(ShotGraph);
	UMovieJobVariableAssignmentContainer* JobAssignmentsForShotGraph = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(ShotGraph);
	if (!TestNotNull(TEXT("Shot graph assignments exist"), ShotGraphAssignments) || !TestNotNull(TEXT("Job assignments for the shot's graph exist"), JobAssignmentsForShotGraph))
	{
		return false;
	}

	SetInt32Override(ShotGraphAssignments, ShotVariable, 9, true);
	SetInt32Override(JobAssignmentsForShotGraph, ShotVariable, 4, true);
	FEvaluationResult(*this, ShotGraph, ShotGraphContext).TestVariableAndWiredProperty(TEXT("Shot graph override"), TEXT("ShotSampleCount"), 9);

	ShotVariable->SetExposeAsOverride(false);
	TestEqual(TEXT("The shot graph's stale override is ignored"), ResolveInt32WithExistingAssignments(ShotVariable, ShotGraphContext), 2);
	FEvaluationResult(*this, ShotGraph, ShotGraphContext).TestVariableAndWiredProperty(TEXT("Unexposed shot graph variable"), TEXT("ShotSampleCount"), 2);

	TestEqual(TEXT("The shot's own assignments drop the unexposed variable"), Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(ShotGraph)->GetNumAssignments(), 0u);
	TestEqual(TEXT("The job's assignments for the shot's graph drop the unexposed variable"), Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(ShotGraph)->GetNumAssignments(), 0u);
	TestFalse(TEXT("An unexposed variable can't be enabled on the shot's own graph"), ShotGraphAssignments->SetVariableAssignmentEnableState(ShotVariable, true));

	return true;
}

/**
* 1) Declare two variables in a subgraph that the job's graph includes, and override both on the job and the shot
* 2) Disable exposure for one of them
* 3) Verify the unexposed variable's overrides are ignored and dropped from the job's and the shot's subgraph assignments, while the sibling keeps its override
* 4) Disable exposure for the sibling too, and verify the subgraph's assignments are empty (so the queue shows no group for the subgraph)
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationExposeAsOverrideSubgraphTest, "VirtualProduction.MovieGraph.VariableEvaluation.ExposeAsOverrideSubgraph", VariableEvaluationTestFlags);
bool FVariableEvaluationExposeAsOverrideSubgraphTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	UMovieGraphDeferredRenderPassNode* DeferredNode = nullptr;
	UMovieGraphConfig* Subgraph = CreateGraphWithDeferredNode("VariableEvaluationExposeAsOverrideSubgraphTest_Subgraph", DeferredNode);
	UMovieGraphConfig* ParentGraph = CreateNewMovieGraphConfig("VariableEvaluationExposeAsOverrideSubgraphTest_Parent");
	UMovieGraphVariable* SubgraphVariable = (Subgraph && DeferredNode) ? AddInt32Variable(Subgraph, "SubgraphSampleCount", 3) : nullptr;
	UMovieGraphVariable* SubgraphSiblingVariable = Subgraph ? AddInt32Variable(Subgraph, "SubgraphSibling", 11) : nullptr;
	UMovieGraphSubgraphNode* SubgraphNode = ParentGraph ? ParentGraph->ConstructRuntimeNode<UMovieGraphSubgraphNode>() : nullptr;
	if (!SubgraphVariable || !SubgraphSiblingVariable || !SubgraphNode)
	{
		AddError(TEXT("Unable to create the graphs, the subgraph node, or the variables."));
		return false;
	}

	WireVariableToProperty(Subgraph, SubgraphVariable, DeferredNode, GetWiredPropertyName());
	SubgraphNode->SetSubGraphAsset(TSoftObjectPtr<UMovieGraphConfig>(Subgraph));
	ParentGraph->AddLabeledEdge(SubgraphNode, UMovieGraphNode::GlobalsPinName, ParentGraph->GetOutputNode(), UMovieGraphNode::GlobalsPinName);

	FVariableEvaluationFixture Fixture;
	Fixture.Graph = ParentGraph;
	Fixture.DeferredNode = DeferredNode;
	constexpr bool bAssignGraphToJob = true;
	CreateJobAndShot(ParentGraph, bAssignGraphToJob, Fixture.Job, Fixture.Shot);

	constexpr bool bIsForPrimaryOverrides = true;
	UMovieJobVariableAssignmentContainer* JobSubgraphAssignments = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Subgraph);
	UMovieJobVariableAssignmentContainer* ShotSubgraphAssignments = Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(Subgraph, bIsForPrimaryOverrides);
	if (!TestNotNull(TEXT("Job subgraph assignments exist"), JobSubgraphAssignments) || !TestNotNull(TEXT("Shot subgraph assignments exist"), ShotSubgraphAssignments))
	{
		return false;
	}

	TestEqual(TEXT("The job's subgraph assignments hold both variables"), JobSubgraphAssignments->GetNumAssignments(), 2u);
	SetInt32Override(JobSubgraphAssignments, SubgraphVariable, 5, true);
	SetInt32Override(ShotSubgraphAssignments, SubgraphVariable, 7, true);
	SetInt32Override(JobSubgraphAssignments, SubgraphSiblingVariable, 12, true);
	{
		const FEvaluationResult Result(*this, ParentGraph, Fixture.MakeContext());
		Result.TestVariableAndWiredProperty(TEXT("Before disabling exposure"), TEXT("SubgraphSampleCount"), 7);
		Result.TestVariable(TEXT("Before disabling exposure"), TEXT("SubgraphSibling"), 12);
	}

	SubgraphVariable->SetExposeAsOverride(false);
	TestEqual(TEXT("The subgraph variable's stale overrides are ignored"), ResolveInt32WithExistingAssignments(SubgraphVariable, Fixture.MakeContext()), 3);
	{
		const FEvaluationResult Result(*this, ParentGraph, Fixture.MakeContext());
		Result.TestVariableAndWiredProperty(TEXT("Unexposed subgraph variable"), TEXT("SubgraphSampleCount"), 3);
		Result.TestVariable(TEXT("Sibling of an unexposed subgraph variable"), TEXT("SubgraphSibling"), 12);
	}

	TestEqual(TEXT("The job's subgraph assignments drop the unexposed variable"), Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Subgraph)->GetNumAssignments(), 1u);
	TestEqual(TEXT("The shot's subgraph assignments drop the unexposed variable"), Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(Subgraph, bIsForPrimaryOverrides)->GetNumAssignments(), 1u);
	TestFalse(TEXT("An unexposed subgraph variable can't be set on the job"), JobSubgraphAssignments->SetValueInt32(SubgraphVariable, 9));
	TestTrue(TEXT("The sibling can still be set on the job"), JobSubgraphAssignments->SetValueInt32(SubgraphSiblingVariable, 13));

	SubgraphSiblingVariable->SetExposeAsOverride(false);
	FEvaluationResult(*this, ParentGraph, Fixture.MakeContext()).TestVariable(TEXT("Every subgraph variable unexposed"), TEXT("SubgraphSibling"), 11);
	TestEqual(TEXT("The job's subgraph assignments are empty when every variable is unexposed"), Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Subgraph)->GetNumAssignments(), 0u);
	TestEqual(TEXT("The shot's subgraph assignments are empty when every variable is unexposed"), Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(Subgraph, bIsForPrimaryOverrides)->GetNumAssignments(), 0u);

	return true;
}

/**
* 1) Point Quick Render settings at a graph with an unexposed and an exposed variable, and refresh the settings' assignments
* 2) Verify only the exposed variable gets an assignment
* 3) Verify toggling the flag adds and removes the variable's assignment on the next refresh
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationExposeAsOverrideQuickRenderTest, "VirtualProduction.MovieGraph.VariableEvaluation.ExposeAsOverrideQuickRender", VariableEvaluationTestFlags);
bool FVariableEvaluationExposeAsOverrideQuickRenderTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("VariableEvaluationExposeAsOverrideQuickRenderTest");
	UMovieGraphVariable* UnexposedVariable = Graph ? AddInt32Variable(Graph, "UnexposedValue", 3) : nullptr;
	UMovieGraphVariable* ExposedVariable = Graph ? AddInt32Variable(Graph, "ExposedValue", 11) : nullptr;
	if (!UnexposedVariable || !ExposedVariable)
	{
		AddError(TEXT("Unable to create the graph or the variables."));
		return false;
	}

	UnexposedVariable->SetExposeAsOverride(false);

	UMovieGraphQuickRenderModeSettings* QuickRenderSettings = NewObject<UMovieGraphQuickRenderModeSettings>(GetTransientPackage());
	QuickRenderSettings->GraphPreset = Graph;
	UMovieGraphQuickRenderModeSettings::RefreshVariableAssignments(QuickRenderSettings);

	UMovieJobVariableAssignmentContainer* Assignments = QuickRenderSettings->GetVariableAssignmentsForGraph(Graph);
	if (!TestNotNull(TEXT("Quick Render has assignments for the graph"), Assignments))
	{
		return false;
	}

	bool bIsOverrideEnabled = false;
	TestEqual(TEXT("Quick Render only has an assignment for the exposed variable"), Assignments->GetNumAssignments(), 1u);
	TestTrue(TEXT("The exposed variable has an assignment"), Assignments->GetVariableAssignmentEnableState(ExposedVariable, bIsOverrideEnabled));
	TestFalse(TEXT("The unexposed variable has no assignment"), Assignments->GetVariableAssignmentEnableState(UnexposedVariable, bIsOverrideEnabled));
	TestFalse(TEXT("The unexposed variable can't be set"), Assignments->SetValueInt32(UnexposedVariable, 4));

	UnexposedVariable->SetExposeAsOverride(true);
	UMovieGraphQuickRenderModeSettings::RefreshVariableAssignments(QuickRenderSettings);
	TestEqual(TEXT("Exposing the variable adds its assignment"), Assignments->GetNumAssignments(), 2u);
	TestTrue(TEXT("The exposed variable's override can be set"), Assignments->SetValueInt32(UnexposedVariable, 4) && Assignments->SetVariableAssignmentEnableState(UnexposedVariable, true));

	UnexposedVariable->SetExposeAsOverride(false);
	UMovieGraphQuickRenderModeSettings::RefreshVariableAssignments(QuickRenderSettings);
	TestEqual(TEXT("Disabling exposure again removes the variable's assignment"), Assignments->GetNumAssignments(), 1u);
	TestEqual(TEXT("Quick Render still has a single set of assignments"), QuickRenderSettings->GraphVariableAssignments.Num(), 1);

	return true;
}

/**
* 1) Show a variable in a details view with the graph editor's member customization
* 2) Verify there is an "Expose as Override" checkbox next to "Restrict to Job", and that clicking it sets the flag in an undoable transaction
* 3) Verify a global variable has neither row
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationExposeAsOverrideDetailsRowTest, "VirtualProduction.MovieGraph.VariableEvaluation.ExposeAsOverrideDetailsRow", VariableEvaluationTestFlags);
bool FVariableEvaluationExposeAsOverrideDetailsRowTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FString ExposeAsOverrideLabel = TEXT("Expose as Override");
	const FString RestrictToJobLabel = TEXT("Restrict to Job");

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("VariableEvaluationExposeAsOverrideDetailsRowTest");
	UMovieGraphVariable* Variable = Graph ? AddInt32Variable(Graph, "SampleCount", 3) : nullptr;
	if (!Variable || !TestNotNull(TEXT("The editor exists"), GEditor))
	{
		AddError(TEXT("Unable to create the graph or the variable."));
		return false;
	}

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	const TSharedRef<IPropertyRowGenerator> Generator = PropertyEditorModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
	Generator->RegisterInstancedCustomPropertyLayout(UMovieGraphMember::StaticClass(), FOnGetDetailCustomizationInstance::CreateStatic(&FMovieGraphMemberCustomization::MakeInstance));
	Generator->SetObjects({ Variable });

	const TSharedPtr<IDetailTreeNode> ExposeAsOverrideRow = FindDetailsRowByFilterString(*Generator, ExposeAsOverrideLabel);
	TestNotNull(TEXT("The Restrict to Job row exists"), FindDetailsRowByFilterString(*Generator, RestrictToJobLabel).Get());
	if (!TestNotNull(TEXT("The Expose as Override row exists"), ExposeAsOverrideRow.Get()))
	{
		return false;
	}

	const FNodeWidgets RowWidgets = ExposeAsOverrideRow->CreateNodeWidgets();
	const TSharedPtr<STextBlock> RowLabel = StaticCastSharedPtr<STextBlock>(FindWidgetOfTypeInHierarchy(RowWidgets.NameWidget, "STextBlock"));
	const TSharedPtr<SCheckBox> RowCheckBox = StaticCastSharedPtr<SCheckBox>(FindWidgetOfTypeInHierarchy(RowWidgets.ValueWidget, "SCheckBox"));
	TestTrue(TEXT("The row is labeled Expose as Override"), RowLabel.IsValid() && (RowLabel->GetText().ToString() == ExposeAsOverrideLabel));
	if (!TestTrue(TEXT("The row has a checkbox"), RowCheckBox.IsValid()))
	{
		return false;
	}

	TestTrue(TEXT("The checkbox starts checked"), RowCheckBox->IsChecked());

	RowCheckBox->ToggleCheckedState();
	TestFalse(TEXT("Unchecking the checkbox disables exposure"), Variable->IsExposedAsOverride());
	TestFalse(TEXT("The checkbox shows the variable is not exposed"), RowCheckBox->IsChecked());

	GEditor->UndoTransaction();
	TestTrue(TEXT("Undo enables exposure again"), Variable->IsExposedAsOverride());
	TestTrue(TEXT("The checkbox follows undo"), RowCheckBox->IsChecked());

	GEditor->RedoTransaction();
	TestFalse(TEXT("Redo disables exposure again"), Variable->IsExposedAsOverride());

	RowCheckBox->ToggleCheckedState();
	TestTrue(TEXT("Checking the checkbox enables exposure"), Variable->IsExposedAsOverride());

	constexpr bool bIncludeGlobal = true;
	const TArray<UMovieGraphVariable*> GraphVariables = Graph->GetVariables(bIncludeGlobal);
	UMovieGraphVariable* const* GlobalVariable = GraphVariables.FindByPredicate([](const UMovieGraphVariable* InVariable)
	{
		return InVariable && InVariable->IsGlobal();
	});
	if (TestNotNull(TEXT("The graph has a global variable"), GlobalVariable))
	{
		Generator->SetObjects({ *GlobalVariable });
		TestNull(TEXT("A global variable has no Expose as Override row"), FindDetailsRowByFilterString(*Generator, ExposeAsOverrideLabel).Get());
		TestNull(TEXT("A global variable has no Restrict to Job row"), FindDetailsRowByFilterString(*Generator, RestrictToJobLabel).Get());
	}

	return true;
}

/**
* 1) Save a graph with an unexposed and an exposed variable, and load a copy of it
* 2) Verify the flag is loaded, and that a job using the loaded graph only gets an assignment for the exposed variable
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationExposeAsOverrideSaveLoadTest, "VirtualProduction.MovieGraph.VariableEvaluation.ExposeAsOverrideSaveLoad", VariableEvaluationTestFlags);
bool FVariableEvaluationExposeAsOverrideSaveLoadTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	// Each run gets its own mount, so leftovers from earlier runs are never discovered
	const FString MountRoot = TEXT("/MovieGraphVariableEvaluationTests/");
	const FString MountContentDir = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("MovieGraphVariableEvaluationTests"), FGuid::NewGuid().ToString(EGuidFormats::Digits)) + TEXT("/");
	FPackageName::RegisterMountPoint(MountRoot, MountContentDir);
	ON_SCOPE_EXIT
	{
		FPackageName::UnRegisterMountPoint(MountRoot, MountContentDir);
	};

	const FString AssetName = TEXT("ExposeAsOverrideGraph");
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

	UMovieGraphVariable* UnexposedVariable = AddInt32Variable(Graph, "UnexposedValue", 3);
	UMovieGraphVariable* ExposedVariable = AddInt32Variable(Graph, "ExposedValue", 11);
	if (!UnexposedVariable || !ExposedVariable)
	{
		AddError(TEXT("Unable to create the variables."));
		return false;
	}

	UnexposedVariable->SetExposeAsOverride(false);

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

	const UMovieGraphVariable* LoadedUnexposedVariable = nullptr;
	const UMovieGraphVariable* LoadedExposedVariable = nullptr;
	for (const UMovieGraphVariable* LoadedVariable : LoadedGraph->GetVariables())
	{
		if (LoadedVariable && (LoadedVariable->GetMemberName() == UnexposedVariable->GetMemberName()))
		{
			LoadedUnexposedVariable = LoadedVariable;
		}
		else if (LoadedVariable && (LoadedVariable->GetMemberName() == ExposedVariable->GetMemberName()))
		{
			LoadedExposedVariable = LoadedVariable;
		}
	}

	if (!TestNotNull(TEXT("The unexposed variable is loaded"), LoadedUnexposedVariable) || !TestNotNull(TEXT("The exposed variable is loaded"), LoadedExposedVariable))
	{
		return false;
	}

	TestFalse(TEXT("The unexposed variable is still unexposed after loading"), LoadedUnexposedVariable->IsExposedAsOverride());
	TestTrue(TEXT("The exposed variable is still exposed after loading"), LoadedExposedVariable->IsExposedAsOverride());

	UMoviePipelineExecutorJob* Job = nullptr;
	UMoviePipelineExecutorShot* Shot = nullptr;
	constexpr bool bAssignGraphToJob = true;
	CreateJobAndShot(LoadedGraph, bAssignGraphToJob, Job, Shot);

	UMovieJobVariableAssignmentContainer* JobAssignments = Job->GetOrCreateJobVariableAssignmentsForGraph(LoadedGraph);
	bool bIsOverrideEnabled = false;
	TestTrue(TEXT("The job has assignments for the loaded graph"), JobAssignments && (JobAssignments->GetNumAssignments() == 1u));
	TestTrue(TEXT("The job's assignment is for the exposed variable"), JobAssignments && JobAssignments->GetVariableAssignmentEnableState(LoadedExposedVariable, bIsOverrideEnabled));

	return true;
}

/**
* 1) Declare a variable in a subgraph, wire it into a node in that subgraph, and include the subgraph in the job's graph
* 2) Verify the variable is evaluated when the parent graph is flattened
* 3) Verify job and shot overrides made against the subgraph apply, with the same precedence as for the parent graph's variables
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationSubgraphVariableTest, "VirtualProduction.MovieGraph.VariableEvaluation.SubgraphVariable", VariableEvaluationTestFlags);
bool FVariableEvaluationSubgraphVariableTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	UMovieGraphDeferredRenderPassNode* DeferredNode = nullptr;
	UMovieGraphConfig* Subgraph = CreateGraphWithDeferredNode("VariableEvaluationSubgraphVariableTest_Subgraph", DeferredNode);
	UMovieGraphConfig* ParentGraph = CreateNewMovieGraphConfig("VariableEvaluationSubgraphVariableTest_Parent");
	UMovieGraphVariable* SubgraphVariable = (Subgraph && DeferredNode) ? AddInt32Variable(Subgraph, "SubgraphSampleCount", 3) : nullptr;
	UMovieGraphVariable* ParentVariable = ParentGraph ? AddInt32Variable(ParentGraph, "ParentValue", 20) : nullptr;
	UMovieGraphSubgraphNode* SubgraphNode = ParentGraph ? ParentGraph->ConstructRuntimeNode<UMovieGraphSubgraphNode>() : nullptr;
	if (!SubgraphVariable || !ParentVariable || !SubgraphNode)
	{
		AddError(TEXT("Unable to create the graphs, the subgraph node, or the variables."));
		return false;
	}

	WireVariableToProperty(Subgraph, SubgraphVariable, DeferredNode, GetWiredPropertyName());
	SubgraphNode->SetSubGraphAsset(TSoftObjectPtr<UMovieGraphConfig>(Subgraph));
	ParentGraph->AddLabeledEdge(SubgraphNode, UMovieGraphNode::GlobalsPinName, ParentGraph->GetOutputNode(), UMovieGraphNode::GlobalsPinName);

	FVariableEvaluationFixture Fixture;
	Fixture.Graph = ParentGraph;
	Fixture.DeferredNode = DeferredNode;
	constexpr bool bAssignGraphToJob = true;
	CreateJobAndShot(ParentGraph, bAssignGraphToJob, Fixture.Job, Fixture.Shot);

	{
		const FEvaluationResult Result(*this, ParentGraph, Fixture.MakeContext());
		Result.TestVariableAndWiredProperty(TEXT("Subgraph default"), TEXT("SubgraphSampleCount"), 3);
		Result.TestVariable(TEXT("Parent default"), TEXT("ParentValue"), 20);
	}

	TestNotNull(TEXT("Evaluating the parent graph gives the job assignments for the subgraph"), Fixture.Job->FindJobVariableAssignmentsForGraph(Subgraph));

	constexpr bool bIsForPrimaryOverrides = true;
	UMovieJobVariableAssignmentContainer* JobSubgraphAssignments = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Subgraph);
	UMovieJobVariableAssignmentContainer* JobParentAssignments = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(ParentGraph);
	UMovieJobVariableAssignmentContainer* ShotSubgraphAssignments = Fixture.Shot->GetOrCreateJobVariableAssignmentsForGraph(Subgraph, bIsForPrimaryOverrides);
	if (!TestNotNull(TEXT("Job subgraph assignments exist"), JobSubgraphAssignments)
		|| !TestNotNull(TEXT("Job parent graph assignments exist"), JobParentAssignments)
		|| !TestNotNull(TEXT("Shot subgraph assignments exist"), ShotSubgraphAssignments))
	{
		return false;
	}

	TestNotEqual(TEXT("Each graph has its own assignments on the job"), JobSubgraphAssignments, JobParentAssignments);
	TestEqual(TEXT("Subgraph assignments only hold the subgraph's variable"), JobSubgraphAssignments->GetNumAssignments(), 1u);
	TestEqual(TEXT("Parent graph assignments only hold the parent graph's variable"), JobParentAssignments->GetNumAssignments(), 1u);

	SetInt32Override(JobSubgraphAssignments, SubgraphVariable, 5, true);
	SetInt32Override(JobParentAssignments, ParentVariable, 25, true);
	{
		const FEvaluationResult Result(*this, ParentGraph, Fixture.MakeContext());
		Result.TestVariableAndWiredProperty(TEXT("Job override of a subgraph variable"), TEXT("SubgraphSampleCount"), 5);
		Result.TestVariable(TEXT("Job override of a parent graph variable"), TEXT("ParentValue"), 25);
	}

	SetInt32Override(ShotSubgraphAssignments, SubgraphVariable, 7, true);
	FEvaluationResult(*this, ParentGraph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Shot override of a subgraph variable"), TEXT("SubgraphSampleCount"), 7);

	return true;
}

/**
* 1) Override a variable on the job, then rename it, add variables, reorder them, change a variable's type and delete a variable
* 2) Re-evaluate after each change
* 3) Verify the override follows its variable through every change and that the assignments match the graph's variables afterwards
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationAssignmentsFollowVariableChangesTest, "VirtualProduction.MovieGraph.VariableEvaluation.AssignmentsFollowVariableChanges", VariableEvaluationTestFlags);
bool FVariableEvaluationAssignmentsFollowVariableChangesTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationAssignmentsFollowVariableChangesTest");
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "SampleCount", 3) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph, job, shot, or variable."));
		return false;
	}

	WireVariableToProperty(Fixture.Graph, Variable, Fixture.DeferredNode, GetWiredPropertyName());

	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->GetOrCreateJobVariableAssignmentsForGraph(Fixture.Graph);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments))
	{
		return false;
	}

	SetInt32Override(JobAssignments, Variable, 5, true);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Before any change"), TEXT("SampleCount"), 5);

	// Evaluating repeatedly with nothing changed keeps using the same assignments
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Evaluated again"), TEXT("SampleCount"), 5);
	TestEqual(TEXT("The job still has a single set of assignments"), Fixture.Job->GetGraphVariableAssignments(false).Num(), 1);
	TestEqual(TEXT("The job's assignments are the same object"), Fixture.Job->FindJobVariableAssignmentsForGraph(Fixture.Graph), JobAssignments);

	// Rename
	TestTrue(TEXT("Variable is renamed"), Variable->SetMemberName(TEXT("RenamedSampleCount")));
	{
		const FEvaluationResult Result(*this, Fixture.Graph, Fixture.MakeContext());
		Result.TestVariable(TEXT("After rename"), TEXT("RenamedSampleCount"), 5);
		TestNull(TEXT("After rename: the old name is gone"), Result.GetVariableValue(TEXT("SampleCount")));
	}

	// Add
	UMovieGraphVariable* AddedVariable = AddInt32Variable(Fixture.Graph, "AddedVariable", 11);
	UMovieGraphVariable* RetypedVariable = AddInt32Variable(Fixture.Graph, "RetypedVariable", 13);
	if (!TestNotNull(TEXT("Variables are added"), AddedVariable) || !TestNotNull(TEXT("Variables are added"), RetypedVariable))
	{
		return false;
	}

	{
		const FEvaluationResult Result(*this, Fixture.Graph, Fixture.MakeContext());
		Result.TestVariable(TEXT("After add"), TEXT("RenamedSampleCount"), 5);
		Result.TestVariable(TEXT("After add"), TEXT("AddedVariable"), 11);
		Result.TestVariable(TEXT("After add"), TEXT("RetypedVariable"), 13);
	}

	TestEqual(TEXT("After add: every variable has an assignment"), JobAssignments->GetNumAssignments(), 3u);
	bool bIsAddedOverrideEnabled = true;
	TestTrue(TEXT("After add: the new assignment has an enable state"), JobAssignments->GetVariableAssignmentEnableState(AddedVariable, bIsAddedOverrideEnabled));
	TestFalse(TEXT("After add: the new assignment starts disabled"), bIsAddedOverrideEnabled);
	int32 AddedAssignmentValue = 0;
	TestTrue(TEXT("After add: the new assignment starts at the variable's default"), JobAssignments->GetValueInt32(AddedVariable, AddedAssignmentValue) && (AddedAssignmentValue == 11));

	SetInt32Override(JobAssignments, AddedVariable, 12, true);

	// Reorder
	Fixture.Graph->MoveVariableToIndex(AddedVariable, 0);
	TestEqual(TEXT("Variable is moved to the front"), Fixture.Graph->GetVariables()[0], AddedVariable);
	{
		const FEvaluationResult Result(*this, Fixture.Graph, Fixture.MakeContext());
		Result.TestVariable(TEXT("After reorder"), TEXT("RenamedSampleCount"), 5);
		Result.TestVariable(TEXT("After reorder"), TEXT("AddedVariable"), 12);
		Result.TestVariable(TEXT("After reorder"), TEXT("RetypedVariable"), 13);
	}

	// Change type
	RetypedVariable->SetValueType(EMovieGraphValueType::Float);
	RetypedVariable->SetValueFloat(1.5f);
	{
		const FEvaluationResult Result(*this, Fixture.Graph, Fixture.MakeContext());
		Result.TestVariable(TEXT("After type change"), TEXT("RenamedSampleCount"), 5);
		Result.TestVariable(TEXT("After type change"), TEXT("AddedVariable"), 12);

		float RetypedValue = 0.f;
		const UMovieGraphValueContainer* RetypedValueContainer = Result.GetVariableValue(TEXT("RetypedVariable"));
		TestTrue(TEXT("After type change: the variable is evaluated as a float"),
			RetypedValueContainer && RetypedValueContainer->GetValueFloat(RetypedValue) && FMath::IsNearlyEqual(RetypedValue, 1.5f));
	}

	TestEqual(TEXT("After type change: the assignment has the new type"), JobAssignments->GetValueType(RetypedVariable), EMovieGraphValueType::Float);
	TestTrue(TEXT("After type change: the assignment can be overridden with the new type"),
		JobAssignments->SetValueFloat(RetypedVariable, 2.5f) && JobAssignments->SetVariableAssignmentEnableState(RetypedVariable, true));
	{
		float RetypedValue = 0.f;
		const FEvaluationResult Result(*this, Fixture.Graph, Fixture.MakeContext());
		const UMovieGraphValueContainer* RetypedValueContainer = Result.GetVariableValue(TEXT("RetypedVariable"));
		TestTrue(TEXT("After type change: the override applies"),
			RetypedValueContainer && RetypedValueContainer->GetValueFloat(RetypedValue) && FMath::IsNearlyEqual(RetypedValue, 2.5f));
	}

	// Delete
	TestTrue(TEXT("Variable is deleted"), Fixture.Graph->DeleteMember(AddedVariable));
	{
		const FEvaluationResult Result(*this, Fixture.Graph, Fixture.MakeContext());
		Result.TestVariable(TEXT("After delete"), TEXT("RenamedSampleCount"), 5);
		TestNull(TEXT("After delete: the deleted variable is gone"), Result.GetVariableValue(TEXT("AddedVariable")));
	}

	TestEqual(TEXT("After delete: the deleted variable's assignment is removed"), JobAssignments->GetNumAssignments(), 2u);
	TestEqual(TEXT("After all changes: the job still has a single set of assignments"), Fixture.Job->GetGraphVariableAssignments(false).Num(), 1);

	return true;
}

/**
* 1) Use a job and shot that have never had their variable assignments created
* 2) Verify FindJobVariableAssignmentsForGraph() returns nothing and creates nothing
* 3) Verify it returns the assignments that GetOrCreateJobVariableAssignmentsForGraph() created, from the right list on the shot
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationFindAssignmentsTest, "VirtualProduction.MovieGraph.VariableEvaluation.FindAssignments", VariableEvaluationTestFlags);
bool FVariableEvaluationFindAssignmentsTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	UMovieGraphDeferredRenderPassNode* DeferredNode = nullptr;
	UMovieGraphConfig* Graph = CreateGraphWithDeferredNode("VariableEvaluationFindAssignmentsTest", DeferredNode);
	UMovieGraphConfig* OtherGraph = CreateNewMovieGraphConfig("VariableEvaluationFindAssignmentsTest_Other");
	if (!Graph || !OtherGraph)
	{
		AddError(TEXT("Unable to create the graphs."));
		return false;
	}

	UMoviePipelineExecutorJob* Job = nullptr;
	UMoviePipelineExecutorShot* Shot = nullptr;
	constexpr bool bAssignGraphToJob = false;
	CreateJobAndShot(Graph, bAssignGraphToJob, Job, Shot);

	constexpr bool bUpdateAssignments = false;
	constexpr bool bIsForPrimaryOverrides = true;

	TestNull(TEXT("Job: nothing to find yet"), Job->FindJobVariableAssignmentsForGraph(Graph));
	TestNull(TEXT("Shot: nothing to find yet"), Shot->FindJobVariableAssignmentsForGraph(Graph));
	TestNull(TEXT("Shot: no primary overrides to find yet"), Shot->FindJobVariableAssignmentsForGraph(Graph, bIsForPrimaryOverrides));
	TestNull(TEXT("Job: a null graph finds nothing"), Job->FindJobVariableAssignmentsForGraph(nullptr));
	TestNull(TEXT("Shot: a null graph finds nothing"), Shot->FindJobVariableAssignmentsForGraph(nullptr));
	TestEqual(TEXT("Job: finding creates nothing"), Job->GetGraphVariableAssignments(bUpdateAssignments).Num(), 0);
	TestEqual(TEXT("Shot: finding creates nothing"), Shot->GetGraphVariableAssignments(bUpdateAssignments).Num(), 0);
	TestEqual(TEXT("Shot: finding creates no primary overrides"), Shot->GetPrimaryGraphVariableAssignments(bUpdateAssignments).Num(), 0);

	const UMovieJobVariableAssignmentContainer* JobAssignments = Job->GetOrCreateJobVariableAssignmentsForGraph(Graph);
	TestNotNull(TEXT("Job: assignments are created"), JobAssignments);
	TestTrue(TEXT("Job: the created assignments are found"), Job->FindJobVariableAssignmentsForGraph(Graph) == JobAssignments);
	TestNull(TEXT("Job: assignments for another graph are not found"), Job->FindJobVariableAssignmentsForGraph(OtherGraph));

	const UMovieJobVariableAssignmentContainer* ShotPrimaryAssignments = Shot->GetOrCreateJobVariableAssignmentsForGraph(Graph, bIsForPrimaryOverrides);
	TestNotNull(TEXT("Shot: primary overrides are created"), ShotPrimaryAssignments);
	TestTrue(TEXT("Shot: the created primary overrides are found"), Shot->FindJobVariableAssignmentsForGraph(Graph, bIsForPrimaryOverrides) == ShotPrimaryAssignments);
	TestNull(TEXT("Shot: primary overrides are not found as the shot's own assignments"), Shot->FindJobVariableAssignmentsForGraph(Graph));

	const UMovieJobVariableAssignmentContainer* ShotOwnAssignments = Shot->GetOrCreateJobVariableAssignmentsForGraph(Graph);
	TestNotNull(TEXT("Shot: own assignments are created"), ShotOwnAssignments);
	TestTrue(TEXT("Shot: the created own assignments are found"), Shot->FindJobVariableAssignmentsForGraph(Graph) == ShotOwnAssignments);
	TestNotEqual(TEXT("Shot: own assignments and primary overrides are different objects"), ShotOwnAssignments, ShotPrimaryAssignments);

	return true;
}

/**
* 1) Use a job and shot that have never had their variable assignments created, and a graph with a wired variable
* 2) Verify evaluating without a job creates no assignments
* 3) Verify evaluating with the job and shot creates their assignments exactly once, populated from the graph's variables, and that
*    evaluating again reuses them and keeps the override that was set in between
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationCreatesAssignmentsTest, "VirtualProduction.MovieGraph.VariableEvaluation.EvaluationCreatesAssignments", VariableEvaluationTestFlags);
bool FVariableEvaluationCreatesAssignmentsTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	FVariableEvaluationFixture Fixture;
	Fixture.Graph = CreateGraphWithDeferredNode("VariableEvaluationCreatesAssignmentsTest", Fixture.DeferredNode);
	UMovieGraphVariable* Variable = (Fixture.Graph && Fixture.DeferredNode) ? AddInt32Variable(Fixture.Graph, "SampleCount", 3) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph or the variable."));
		return false;
	}

	AddInt32Variable(Fixture.Graph, "UnwiredVariable", 11);
	WireVariableToProperty(Fixture.Graph, Variable, Fixture.DeferredNode, GetWiredPropertyName());

	constexpr bool bAssignGraphToJob = false;
	CreateJobAndShot(Fixture.Graph, bAssignGraphToJob, Fixture.Job, Fixture.Shot);

	constexpr bool bUpdateAssignments = false;
	constexpr bool bIsForPrimaryOverrides = true;

	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext(false, false)).TestVariableAndWiredProperty(TEXT("No job"), TEXT("SampleCount"), 3);
	TestEqual(TEXT("Evaluating without a job creates no job assignments"), Fixture.Job->GetGraphVariableAssignments(bUpdateAssignments).Num(), 0);
	TestEqual(TEXT("Evaluating without a shot creates no shot assignments"), Fixture.Shot->GetPrimaryGraphVariableAssignments(bUpdateAssignments).Num(), 0);

	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("First evaluation"), TEXT("SampleCount"), 3);

	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->FindJobVariableAssignmentsForGraph(Fixture.Graph);
	const UMovieJobVariableAssignmentContainer* ShotAssignments = Fixture.Shot->FindJobVariableAssignmentsForGraph(Fixture.Graph, bIsForPrimaryOverrides);
	if (!TestNotNull(TEXT("Evaluating creates the job's assignments"), JobAssignments) || !TestNotNull(TEXT("Evaluating creates the shot's primary overrides"), ShotAssignments))
	{
		return false;
	}

	TestEqual(TEXT("The job's assignments cover every variable"), JobAssignments->GetNumAssignments(), 2u);
	TestEqual(TEXT("The shot's primary overrides cover every variable"), ShotAssignments->GetNumAssignments(), 2u);
	TestEqual(TEXT("The shot has no graph of its own, so it gets no assignments of its own"), Fixture.Shot->GetGraphVariableAssignments(bUpdateAssignments).Num(), 0);

	SetInt32Override(JobAssignments, Variable, 5, true);

	for (int32 EvaluationIndex = 0; EvaluationIndex < 3; ++EvaluationIndex)
	{
		FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Repeated evaluation"), TEXT("SampleCount"), 5);
	}

	TestEqual(TEXT("Repeated evaluation keeps a single set of job assignments"), Fixture.Job->GetGraphVariableAssignments(bUpdateAssignments).Num(), 1);
	TestEqual(TEXT("Repeated evaluation keeps a single set of shot primary overrides"), Fixture.Shot->GetPrimaryGraphVariableAssignments(bUpdateAssignments).Num(), 1);
	TestEqual(TEXT("Repeated evaluation keeps the same job assignments object"), Fixture.Job->FindJobVariableAssignmentsForGraph(Fixture.Graph), JobAssignments);
	TestTrue(TEXT("Repeated evaluation keeps the same shot primary overrides object"), Fixture.Shot->FindJobVariableAssignmentsForGraph(Fixture.Graph, bIsForPrimaryOverrides) == ShotAssignments);

	return true;
}

namespace
{
UMovieGraphVariable* AddVariableOfType(UMovieGraphConfig* InGraph, const FName InName, const EMovieGraphValueType InValueType, UObject* InValueTypeObject = nullptr)
{
	UMovieGraphVariable* Variable = InGraph->AddVariable(InName);
	if (Variable)
	{
		Variable->SetValueType(InValueType, InValueTypeObject);
	}

	return Variable;
}

bool IsAssignmentOverrideEnabled(UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable)
{
	bool bIsEnabled = false;
	return InAssignments->GetVariableAssignmentEnableState(InVariable, bIsEnabled) && bIsEnabled;
}

int32 GetAssignmentInt32Value(const UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable)
{
	int32 Value = INDEX_NONE;
	InAssignments->GetValueInt32(InVariable, Value);
	return Value;
}

/** The record of the inherited values last synced into a container is private (and editor-only data), so the tests reach it through reflection. */
TMap<FGuid, FString>* GetLastSyncedInheritedValues(UMovieJobVariableAssignmentContainer* InAssignments)
{
	const FMapProperty* RecordProperty = FindFProperty<FMapProperty>(UMovieJobVariableAssignmentContainer::StaticClass(), TEXT("LastSyncedInheritedValues"));
	return (RecordProperty && InAssignments) ? RecordProperty->ContainerPtrToValuePtr<TMap<FGuid, FString>>(InAssignments) : nullptr;
}

/** Gets the inherited value last synced into InAssignments for InVariable, or "<none>" if there is no record. */
FString GetLastSyncedInheritedValue(UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable)
{
	const TMap<FGuid, FString>* Record = GetLastSyncedInheritedValues(InAssignments);
	const FString* Value = Record ? Record->Find(InVariable->GetGuid()) : nullptr;
	return Value ? *Value : FString(TEXT("<none>"));
}

/**
 * Finds the property handle (searching recursively) generated by InGenerator for the property named InPropertyName. If InOuterObject is
 * provided, only a handle that edits that object (eg, one of several containers with the same variables) is returned.
 */
TSharedPtr<IPropertyHandle> FindVariableRowHandle(const IPropertyRowGenerator& InGenerator, const FName InPropertyName, const UObject* InOuterObject = nullptr)
{
	TArray<TSharedRef<IDetailTreeNode>> NodesToVisit = InGenerator.GetRootTreeNodes();
	while (!NodesToVisit.IsEmpty())
	{
		const TSharedRef<IDetailTreeNode> Node = NodesToVisit.Pop();
		const TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();
		if (Handle.IsValid() && Handle->IsValidHandle() && Handle->GetProperty() && (Handle->GetProperty()->GetFName() == InPropertyName))
		{
			TArray<UObject*> OuterObjects;
			if (InOuterObject)
			{
				Handle->GetOuterObjects(OuterObjects);
			}

			if (!InOuterObject || OuterObjects.Contains(InOuterObject))
			{
				return Handle;
			}
		}

		constexpr bool bIgnoreVisibility = true;
		TArray<TSharedRef<IDetailTreeNode>> Children;
		Node->GetChildren(Children, bIgnoreVisibility);
		NodesToVisit.Append(Children);
	}

	return nullptr;
}

/** Returns the handle of the FInstancedPropertyBag that InBagChildHandle (the handle of a property in the bag) belongs to. */
TSharedPtr<IPropertyHandle> FindVariableBagHandle(const TSharedPtr<IPropertyHandle>& InBagChildHandle)
{
	for (TSharedPtr<IPropertyHandle> Handle = InBagChildHandle; Handle.IsValid(); Handle = Handle->GetParentHandle())
	{
		const FStructProperty* StructProperty = CastField<FStructProperty>(Handle->GetProperty());
		if (StructProperty && (StructProperty->Struct == FInstancedPropertyBag::StaticStruct()))
		{
			return Handle;
		}
	}

	return nullptr;
}

/** Makes a row generator which displays InObject (a job or a shot) with the queue's job/shot details customization. */
TSharedRef<IPropertyRowGenerator> MakeQueueItemRowGenerator(UObject* InObject)
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	const TSharedRef<IPropertyRowGenerator> Generator = PropertyEditorModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
	Generator->RegisterInstancedCustomPropertyLayout(UMoviePipelineExecutorJob::StaticClass(), FOnGetDetailCustomizationInstance::CreateStatic(&FJobDetailsCustomization::MakeInstance));
	Generator->RegisterInstancedCustomPropertyLayout(UMoviePipelineExecutorShot::StaticClass(), FOnGetDetailCustomizationInstance::CreateStatic(&FJobDetailsCustomization::MakeInstance));
	Generator->SetObjects({ InObject });
	return Generator;
}
}

/**
* 1) Refresh the job's assignments for a graph with bool and string variables, and an int32 variable whose name looks like an override
*    toggle's, leaving the overrides unchecked
* 2) Change the variables' defaults; verify evaluation alone leaves the rows alone, and that a refresh copies the new defaults in
* 3) Verify enabling an override afterwards starts from the new default
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationDefaultChangeSyncsUncheckedRowTest, "VirtualProduction.MovieGraph.VariableEvaluation.DefaultChangeSyncsUncheckedRow", VariableEvaluationTestFlags);
bool FVariableEvaluationDefaultChangeSyncsUncheckedRowTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationDefaultChangeSyncsUncheckedRowTest");
	UMovieGraphVariable* BoolVariable = Fixture.IsValid() ? AddVariableOfType(Fixture.Graph, "BoolVariable", EMovieGraphValueType::Bool) : nullptr;
	UMovieGraphVariable* StringVariable = Fixture.IsValid() ? AddVariableOfType(Fixture.Graph, "StringVariable", EMovieGraphValueType::String) : nullptr;
	UMovieGraphVariable* ToggleLikeVariable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "bOverride_Exposure", 1) : nullptr;
	if (!BoolVariable || !StringVariable || !ToggleLikeVariable)
	{
		AddError(TEXT("Unable to create the graph, job, shot, or variables."));
		return false;
	}

	BoolVariable->SetValueBool(true);
	StringVariable->SetValueString(TEXT("abc"));

	Fixture.Job->RefreshAllVariableAssignments();
	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->FindJobVariableAssignmentsForGraph(Fixture.Graph);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments))
	{
		return false;
	}

	bool bBoolValue = false;
	FString StringValue;
	TestTrue(TEXT("A new bool row starts at the default"), JobAssignments->GetValueBool(BoolVariable, bBoolValue) && bBoolValue);
	TestTrue(TEXT("A new string row starts at the default"), JobAssignments->GetValueString(StringVariable, StringValue) && (StringValue == TEXT("abc")));
	TestEqual(TEXT("The seeded bool default is recorded"), GetLastSyncedInheritedValue(JobAssignments, BoolVariable), BoolVariable->GetValueSerializedString());
	TestEqual(TEXT("The seeded string default is recorded"), GetLastSyncedInheritedValue(JobAssignments, StringVariable), StringVariable->GetValueSerializedString());
	TestTrue(TEXT("A variable named like an override toggle is found by its property name"),
		JobAssignments->FindGraphVariableByPropertyName(FName(ToggleLikeVariable->GetMemberName())) == ToggleLikeVariable);

	BoolVariable->SetValueBool(false);
	StringVariable->SetValueString(TEXT("xyz"));
	ToggleLikeVariable->SetValueInt32(2);

	// Evaluation already uses the default for unchecked rows, so it doesn't need to (and doesn't) sync them
	{
		const FEvaluationResult Result(*this, Fixture.Graph, Fixture.MakeContext());
		bool bEvaluatedValue = true;
		const UMovieGraphValueContainer* BoolValueContainer = Result.GetVariableValue(TEXT("BoolVariable"));
		TestTrue(TEXT("Evaluation uses the new bool default"), BoolValueContainer && BoolValueContainer->GetValueBool(bEvaluatedValue) && !bEvaluatedValue);
		TestTrue(TEXT("Evaluation leaves the unchecked bool row alone"), JobAssignments->GetValueBool(BoolVariable, bBoolValue) && bBoolValue);
	}

	Fixture.Job->RefreshAllVariableAssignments();
	TestTrue(TEXT("After a refresh, the unchecked bool row has the new default"), JobAssignments->GetValueBool(BoolVariable, bBoolValue) && !bBoolValue);
	TestTrue(TEXT("After a refresh, the unchecked string row has the new default"), JobAssignments->GetValueString(StringVariable, StringValue) && (StringValue == TEXT("xyz")));
	TestEqual(TEXT("After a refresh, the unchecked row of the variable named like an override toggle has the new default"),
		GetAssignmentInt32Value(JobAssignments, ToggleLikeVariable), 2);
	TestEqual(TEXT("The synced bool default is recorded"), GetLastSyncedInheritedValue(JobAssignments, BoolVariable), BoolVariable->GetValueSerializedString());
	TestEqual(TEXT("The synced string default is recorded"), GetLastSyncedInheritedValue(JobAssignments, StringVariable), StringVariable->GetValueSerializedString());
	TestFalse(TEXT("Syncing doesn't enable the bool override"), IsAssignmentOverrideEnabled(JobAssignments, BoolVariable));
	TestFalse(TEXT("Syncing doesn't enable the string override"), IsAssignmentOverrideEnabled(JobAssignments, StringVariable));

	// The job's assignments are also refreshed (and synced) when they're fetched for display or by scripts
	BoolVariable->SetValueBool(true);
	Fixture.Job->GetGraphVariableAssignments();
	TestTrue(TEXT("Fetching the assignments syncs the bool row"), JobAssignments->GetValueBool(BoolVariable, bBoolValue) && bBoolValue);

	BoolVariable->SetValueBool(false);
	Fixture.Job->RefreshAllVariableAssignments();
	TestFalse(TEXT("Without enabled overrides, the job has no enabled assignment"), JobAssignments->HasEnabledVariableAssignment());
	TestTrue(TEXT("Enabling the bool override"), JobAssignments->SetVariableAssignmentEnableState(BoolVariable, true));
	{
		const FEvaluationResult Result(*this, Fixture.Graph, Fixture.MakeContext());
		bool bEvaluatedValue = true;
		const UMovieGraphValueContainer* BoolValueContainer = Result.GetVariableValue(TEXT("BoolVariable"));
		TestTrue(TEXT("An override enabled after a default change starts from the new default"), BoolValueContainer && BoolValueContainer->GetValueBool(bEvaluatedValue) && !bEvaluatedValue);
	}

	// The queue editor flags jobs and shots with enabled overrides (see UMovieJobVariableAssignmentContainer::HasEnabledVariableAssignment())
	TArray<FString> EnabledVariableNames;
	TestTrue(TEXT("With an enabled override, the job has an enabled assignment"), JobAssignments->HasEnabledVariableAssignment(false, &EnabledVariableNames));
	TestTrue(TEXT("The enabled assignment's variable is named"), EnabledVariableNames == TArray<FString>({ BoolVariable->GetMemberName() }));

	BoolVariable->SetRestrictedToJob(true);
	TestTrue(TEXT("A job-restricted variable's enabled override counts"), JobAssignments->HasEnabledVariableAssignment());
	TestFalse(TEXT("A job-restricted variable's enabled override doesn't count where they're excluded"), JobAssignments->HasEnabledVariableAssignment(/*bExcludeJobOnlyVariables=*/ true));
	BoolVariable->SetRestrictedToJob(false);

	// Evaluation ignores the override of a variable that's no longer exposed, even before the assignments are updated
	BoolVariable->SetExposeAsOverride(false);
	TestFalse(TEXT("An enabled override of a variable that's no longer exposed doesn't count"), JobAssignments->HasEnabledVariableAssignment());

	return true;
}

/**
* 1) Change an unchecked row's value (as a script would), then change the variable's default and refresh
* 2) Verify the row keeps its value, and that enabling it then evaluates to that value
* 3) Verify the same for a value that was edited while the override was enabled and then unchecked
* 4) Verify a row set back to its inherited value follows later default changes again
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationCustomizedUncheckedRowRetainedTest, "VirtualProduction.MovieGraph.VariableEvaluation.CustomizedUncheckedRowRetained", VariableEvaluationTestFlags);
bool FVariableEvaluationCustomizedUncheckedRowRetainedTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationCustomizedUncheckedRowRetainedTest");
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "SampleCount", 3) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph, job, shot, or variable."));
		return false;
	}

	WireVariableToProperty(Fixture.Graph, Variable, Fixture.DeferredNode, GetWiredPropertyName());

	Fixture.Job->RefreshAllVariableAssignments();
	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->FindJobVariableAssignmentsForGraph(Fixture.Graph);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments))
	{
		return false;
	}

	// Set a value first, enable later (the documented scripting flow), with a refresh in between
	TestTrue(TEXT("The unchecked row's value is set"), JobAssignments->SetValueInt32(Variable, 5));
	Variable->SetValueInt32(4);
	Fixture.Job->RefreshAllVariableAssignments();
	TestEqual(TEXT("A value set on an unchecked row is kept through a default change"), GetAssignmentInt32Value(JobAssignments, Variable), 5);
	TestFalse(TEXT("The row stays unchecked"), IsAssignmentOverrideEnabled(JobAssignments, Variable));
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Customized but unchecked"), TEXT("SampleCount"), 4);

	JobAssignments->SetVariableAssignmentEnableState(Variable, true);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Customized, then enabled"), TEXT("SampleCount"), 5);

	// Edit while enabled, then uncheck
	JobAssignments->SetValueInt32(Variable, 6);
	JobAssignments->SetVariableAssignmentEnableState(Variable, false);
	Variable->SetValueInt32(7);
	Fixture.Job->RefreshAllVariableAssignments();
	TestEqual(TEXT("A value edited while enabled and then unchecked is kept"), GetAssignmentInt32Value(JobAssignments, Variable), 6);

	// Setting the row back to its inherited value makes it follow the default again
	JobAssignments->SetValueInt32(Variable, 7);
	Fixture.Job->RefreshAllVariableAssignments();
	Variable->SetValueInt32(8);
	Fixture.Job->RefreshAllVariableAssignments();
	TestEqual(TEXT("A row set back to its inherited value follows the default again"), GetAssignmentInt32Value(JobAssignments, Variable), 8);

	return true;
}

/**
* 1) Enable an override, then change the variable's default and refresh
* 2) Verify the override's value and enable state are untouched, and that it still applies
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationEnabledOverrideUntouchedTest, "VirtualProduction.MovieGraph.VariableEvaluation.EnabledOverrideUntouched", VariableEvaluationTestFlags);
bool FVariableEvaluationEnabledOverrideUntouchedTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationEnabledOverrideUntouchedTest");
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "SampleCount", 3) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph, job, shot, or variable."));
		return false;
	}

	WireVariableToProperty(Fixture.Graph, Variable, Fixture.DeferredNode, GetWiredPropertyName());

	Fixture.Job->RefreshAllVariableAssignments();
	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->FindJobVariableAssignmentsForGraph(Fixture.Graph);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments))
	{
		return false;
	}

	SetInt32Override(JobAssignments, Variable, 5, true);
	Variable->SetValueInt32(4);
	Fixture.Job->RefreshAllVariableAssignments();

	TestEqual(TEXT("The enabled override keeps its value"), GetAssignmentInt32Value(JobAssignments, Variable), 5);
	TestTrue(TEXT("The enabled override stays enabled"), IsAssignmentOverrideEnabled(JobAssignments, Variable));
	TestEqual(TEXT("The inherited value is the new default"), JobAssignments->GetInheritedValueSerializedString(Variable), FString(TEXT("4")));
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Enabled override after a default change"), TEXT("SampleCount"), 5);

	return true;
}

/**
* 1) Simulate a container saved before records were kept: clear the record, with a stale value in an unchecked row and an enabled override
* 2) Verify a refresh syncs the unchecked row once and records it, and leaves the enabled override's value alone but records its inherited
*    value
* 3) Disable the enabled override and change its default; verify a refresh keeps the override's value
* 4) Verify records of deleted variables are dropped
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationLegacyQueueOneTimeSyncTest, "VirtualProduction.MovieGraph.VariableEvaluation.LegacyQueueOneTimeSync", VariableEvaluationTestFlags);
bool FVariableEvaluationLegacyQueueOneTimeSyncTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationLegacyQueueOneTimeSyncTest");
	UMovieGraphVariable* UncheckedVariable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "UncheckedVariable", 3) : nullptr;
	UMovieGraphVariable* EnabledVariable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "EnabledVariable", 4) : nullptr;
	if (!UncheckedVariable || !EnabledVariable)
	{
		AddError(TEXT("Unable to create the graph, job, shot, or variables."));
		return false;
	}

	Fixture.Job->RefreshAllVariableAssignments();
	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->FindJobVariableAssignmentsForGraph(Fixture.Graph);
	TMap<FGuid, FString>* Record = GetLastSyncedInheritedValues(JobAssignments);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments) || !TestNotNull(TEXT("The record is found"), Record))
	{
		return false;
	}

	TestEqual(TEXT("Both rows are recorded"), Record->Num(), 2);

	JobAssignments->SetValueInt32(UncheckedVariable, 9);
	SetInt32Override(JobAssignments, EnabledVariable, 10, true);
	Record->Reset();

	Fixture.Job->RefreshAllVariableAssignments();
	TestEqual(TEXT("Without a record, the unchecked row is synced"), GetAssignmentInt32Value(JobAssignments, UncheckedVariable), 3);
	TestEqual(TEXT("The synced row is recorded"), GetLastSyncedInheritedValue(JobAssignments, UncheckedVariable), FString(TEXT("3")));
	TestEqual(TEXT("Without a record, the enabled override is untouched"), GetAssignmentInt32Value(JobAssignments, EnabledVariable), 10);
	TestTrue(TEXT("The enabled override stays enabled"), IsAssignmentOverrideEnabled(JobAssignments, EnabledVariable));
	TestEqual(TEXT("Without a record, the enabled override's inherited value is recorded"), GetLastSyncedInheritedValue(JobAssignments, EnabledVariable), FString(TEXT("4")));

	// The record tells the enabled override's value apart from its inherited value, so the value is kept once the override is disabled
	JobAssignments->SetVariableAssignmentEnableState(EnabledVariable, false);
	EnabledVariable->SetValueInt32(5);
	Fixture.Job->RefreshAllVariableAssignments();
	TestEqual(TEXT("An override enabled without a record keeps its value once disabled"), GetAssignmentInt32Value(JobAssignments, EnabledVariable), 10);
	TestFalse(TEXT("The override stays disabled"), IsAssignmentOverrideEnabled(JobAssignments, EnabledVariable));

	// Once recorded, a later customization is kept again
	JobAssignments->SetValueInt32(UncheckedVariable, 9);
	UncheckedVariable->SetValueInt32(2);
	Fixture.Job->RefreshAllVariableAssignments();
	TestEqual(TEXT("With a record, a customized unchecked row is kept"), GetAssignmentInt32Value(JobAssignments, UncheckedVariable), 9);

	// Records are dropped with their variable
	const FGuid UncheckedVariableGuid = UncheckedVariable->GetGuid();
	TestTrue(TEXT("The variable is deleted"), Fixture.Graph->DeleteMember(UncheckedVariable));
	Fixture.Job->RefreshAllVariableAssignments();
	TestFalse(TEXT("The deleted variable's record is dropped"), Record->Contains(UncheckedVariableGuid));

	return true;
}

/**
* 1) Verify a shot's override of the primary graph inherits the job's value while the job's override is enabled, and the graph default
*    otherwise, and that its unchecked row follows
* 2) Verify Reset on an enabled shot override restores the job's value and keeps the shot override enabled
* 3) Make the shot's own graph the job's graph; verify the shot's own assignments inherit (and evaluate to) the job's value, then the
*    shot's override of the primary graph once it's enabled, except for variables restricted to the job level
* 4) Enable the shot's own override; verify it takes precedence over the shot's override of the primary graph, and that the details panel
*    flags the latter's row with the shot's own value, whether its override is disabled or enabled
* 5) Rename the variable; verify one refresh keeps the shot's own unchecked row on the shot's override of the primary graph
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationShotPrimaryOverrideInheritsJobValueTest, "VirtualProduction.MovieGraph.VariableEvaluation.ShotPrimaryOverrideInheritsJobValue", VariableEvaluationTestFlags);
bool FVariableEvaluationShotPrimaryOverrideInheritsJobValueTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationShotPrimaryOverrideInheritsJobValueTest");
	UMovieGraphVariable* Variable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "SampleCount", 3) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph, job, shot, or variable."));
		return false;
	}

	WireVariableToProperty(Fixture.Graph, Variable, Fixture.DeferredNode, GetWiredPropertyName());

	constexpr bool bIsForPrimaryOverrides = true;
	Fixture.Job->RefreshAllVariableAssignments();
	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->FindJobVariableAssignmentsForGraph(Fixture.Graph);
	UMovieJobVariableAssignmentContainer* ShotAssignments = Fixture.Shot->FindJobVariableAssignmentsForGraph(Fixture.Graph, bIsForPrimaryOverrides);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments) || !TestNotNull(TEXT("Shot assignments exist"), ShotAssignments))
	{
		return false;
	}

	TestEqual(TEXT("Without a job override, the shot inherits the default"), ShotAssignments->GetInheritedValueSerializedString(Variable), FString(TEXT("3")));

	SetInt32Override(JobAssignments, Variable, 5, true);
	TestEqual(TEXT("With a job override, the shot inherits the job's value"), ShotAssignments->GetInheritedValueSerializedString(Variable), FString(TEXT("5")));
	TestEqual(TEXT("The job inherits the default"), JobAssignments->GetInheritedValueSerializedString(Variable), FString(TEXT("3")));

	Fixture.Job->RefreshAllVariableAssignments();
	TestEqual(TEXT("The unchecked shot row follows the job's value"), GetAssignmentInt32Value(ShotAssignments, Variable), 5);

	// Refreshing only the shot (eg, displaying the shot details) after a rename still finds the job's override, which is looked up by name
	TestTrue(TEXT("The variable is renamed"), Variable->SetMemberName(TEXT("RenamedSampleCount")));
	Fixture.Shot->RefreshAllVariableAssignments();
	TestEqual(TEXT("After a rename, refreshing only the shot keeps inheriting the job's value"), ShotAssignments->GetInheritedValueSerializedString(Variable), FString(TEXT("5")));
	TestEqual(TEXT("After a rename, refreshing only the shot keeps the unchecked shot row on the job's value"), GetAssignmentInt32Value(ShotAssignments, Variable), 5);
	TestTrue(TEXT("The variable is renamed back"), Variable->SetMemberName(TEXT("SampleCount")));
	Fixture.Job->RefreshAllVariableAssignments();

	ShotAssignments->SetVariableAssignmentEnableState(Variable, true);
	ShotAssignments->SetValueInt32(Variable, 7);
	FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Shot override"), TEXT("SampleCount"), 7);

	TestTrue(TEXT("The shot override is reset"), ShotAssignments->ResetValueToInherited(Variable));
	TestEqual(TEXT("Reset restores the job's value"), GetAssignmentInt32Value(ShotAssignments, Variable), 5);
	TestTrue(TEXT("Reset keeps the shot override enabled"), IsAssignmentOverrideEnabled(ShotAssignments, Variable));

	// Once the job's override is disabled, the shot follows the default
	ShotAssignments->SetVariableAssignmentEnableState(Variable, false);
	JobAssignments->SetVariableAssignmentEnableState(Variable, false);
	Fixture.Job->RefreshAllVariableAssignments();
	TestEqual(TEXT("The shot inherits the default again"), ShotAssignments->GetInheritedValueSerializedString(Variable), FString(TEXT("3")));
	TestEqual(TEXT("The unchecked shot row follows the default again"), GetAssignmentInt32Value(ShotAssignments, Variable), 3);

	// When the shot's own graph is the job's graph, evaluation falls back from the shot's own assignments to the shot's override of the
	// primary graph, then to the job's assignments, so the shot's own assignments inherit from them in that order
	SetInt32Override(JobAssignments, Variable, 5, true);
	Fixture.Shot->SetGraphPreset(Fixture.Graph);
	UMovieJobVariableAssignmentContainer* ShotOwnAssignments = Fixture.Shot->FindJobVariableAssignmentsForGraph(Fixture.Graph);
	if (TestNotNull(TEXT("The shot's own assignments exist"), ShotOwnAssignments))
	{
		TestTrue(TEXT("The shot's own assignments use the job's override"), ShotOwnAssignments->FindAssignmentsUsedForEvaluation(Variable) == JobAssignments);
		TestEqual(TEXT("The shot's own assignments inherit the job's value"), ShotOwnAssignments->GetInheritedValueSerializedString(Variable), FString(TEXT("5")));
		TestEqual(TEXT("The shot's own unchecked row has the job's value"), GetAssignmentInt32Value(ShotOwnAssignments, Variable), 5);
		FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Shot's own graph, job override"), TEXT("SampleCount"), 5);

		SetInt32Override(ShotAssignments, Variable, 7, true);
		TestTrue(TEXT("The shot's own assignments use the shot's override of the primary graph"), ShotOwnAssignments->FindAssignmentsUsedForEvaluation(Variable) == ShotAssignments);
		TestEqual(TEXT("The shot's own assignments inherit the shot's primary graph override"), ShotOwnAssignments->GetInheritedValueSerializedString(Variable), FString(TEXT("7")));
		FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Shot's own graph, shot primary graph override"), TEXT("SampleCount"), 7);

		// Evaluation skips the shot's override of the primary graph for variables restricted to the job level
		Variable->SetRestrictedToJob(true);
		Fixture.Job->RefreshAllVariableAssignments();
		TestEqual(TEXT("A restricted variable's shot's own assignment inherits the job's value"), ShotOwnAssignments->GetInheritedValueSerializedString(Variable), FString(TEXT("5")));
		FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Shot's own graph, restricted variable"), TEXT("SampleCount"), 5);

		Variable->SetRestrictedToJob(false);
		JobAssignments->SetVariableAssignmentEnableState(Variable, false);
		Fixture.Job->RefreshAllVariableAssignments();
		ShotAssignments = Fixture.Shot->FindJobVariableAssignmentsForGraph(Fixture.Graph, bIsForPrimaryOverrides);
		if (ShotAssignments)
		{
			ShotAssignments->SetVariableAssignmentEnableState(Variable, false);
		}
		TestTrue(TEXT("Without enabled overrides, the shot's own assignments use the graph default"), ShotOwnAssignments->FindAssignmentsUsedForEvaluation(Variable) == nullptr);
		TestEqual(TEXT("Without enabled overrides, the shot's own assignments inherit the default"), ShotOwnAssignments->GetInheritedValueSerializedString(Variable), FString(TEXT("3")));

		// The shot's own enabled override takes precedence over its (disabled) override of the primary graph, so the details panel flags the
		// latter's row with the shot's own value as the one that renders
		if (TestNotNull(TEXT("The shot's override of the primary graph exists"), ShotAssignments))
		{
			SetInt32Override(ShotOwnAssignments, Variable, 9, true);
			TestTrue(TEXT("The shot's own override takes precedence over its override of the primary graph"), ShotAssignments->FindAssignmentsUsedForEvaluation(Variable) == ShotOwnAssignments);
			TestTrue(TEXT("The shot's own enabled override is used"), ShotOwnAssignments->FindAssignmentsUsedForEvaluation(Variable) == ShotOwnAssignments);
			TestTrue(TEXT("The job's disabled override uses the graph default"), JobAssignments->FindAssignmentsUsedForEvaluation(Variable) == nullptr);
			FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Shot's own override precedence"), TEXT("SampleCount"), 9);

			const TSharedRef<IPropertyRowGenerator> Generator = MakeQueueItemRowGenerator(Fixture.Shot);
			const TSharedPtr<IPropertyHandle> PrimaryGraphHandle = FindVariableRowHandle(*Generator, FName(Variable->GetMemberName()), ShotAssignments);
			if (TestTrue(TEXT("The shot's override of the primary graph has a row"), PrimaryGraphHandle.IsValid()))
			{
				const FString UnusedText = UE::MovieRenderPipelineEditor::Private::GetUnusedVariableAssignmentValueText(PrimaryGraphHandle).ToString();
				TestTrue(TEXT("The disabled override of the primary graph is flagged with the shot's own value"),
					UE::MovieRenderPipelineEditor::Private::IsVariableAssignmentValueUnused(PrimaryGraphHandle)
					&& UnusedText.Contains(TEXT("Renders with 9 ")) && UnusedText.Contains(TEXT("its own graph")));

				ShotAssignments->SetValueInt32(Variable, 9);
				TestFalse(TEXT("A disabled override of the primary graph that matches the shot's own value isn't flagged"),
					UE::MovieRenderPipelineEditor::Private::IsVariableAssignmentValueUnused(PrimaryGraphHandle));

				// An enabled override of the primary graph isn't used either while the shot's own override takes precedence
				SetInt32Override(ShotAssignments, Variable, 4, true);
				const FString OverriddenText = UE::MovieRenderPipelineEditor::Private::GetUnusedVariableAssignmentValueText(PrimaryGraphHandle).ToString();
				TestTrue(TEXT("An enabled override of the primary graph that the shot's own override takes precedence over is flagged"),
					UE::MovieRenderPipelineEditor::Private::IsVariableAssignmentValueUnused(PrimaryGraphHandle)
					&& OverriddenText.Contains(TEXT("takes precedence")) && OverriddenText.Contains(TEXT("Renders with 9.")));
				FEvaluationResult(*this, Fixture.Graph, Fixture.MakeContext()).TestVariableAndWiredProperty(TEXT("Shot's own override precedence over an enabled override"), TEXT("SampleCount"), 9);

				ShotAssignments->SetVariableAssignmentEnableState(Variable, false);
			}

			// A refresh updates the shot's override of the primary graph before the shot's own assignments that inherit from it, so after a
			// rename, the shot's own unchecked row follows the shot's override of the primary graph right away
			SetInt32Override(ShotAssignments, Variable, 7, true);
			ShotOwnAssignments->SetVariableAssignmentEnableState(Variable, false);
			TestTrue(TEXT("The shot's own row is reset to the shot's override of the primary graph"), ShotOwnAssignments->ResetValueToInherited(Variable));
			TestEqual(TEXT("The shot's own row has the shot's primary graph override"), GetAssignmentInt32Value(ShotOwnAssignments, Variable), 7);

			TestTrue(TEXT("The variable is renamed"), Variable->SetMemberName(TEXT("RenamedSampleCount")));
			Fixture.Job->RefreshAllVariableAssignments();
			TestEqual(TEXT("After a rename, one refresh keeps the shot's own row on the shot's primary graph override"), GetAssignmentInt32Value(ShotOwnAssignments, Variable), 7);
			TestTrue(TEXT("After a rename, the shot's own assignments still inherit from the shot's override of the primary graph"),
				ShotOwnAssignments->FindAssignmentsUsedForEvaluation(Variable) == Fixture.Shot->FindJobVariableAssignmentsForGraph(Fixture.Graph, bIsForPrimaryOverrides));
		}
	}

	TestTrue(TEXT("The job's disabled override uses the graph default"), JobAssignments->FindAssignmentsUsedForEvaluation(Variable) == nullptr);

	return true;
}

/**
* 1) For a variable of every value type (and an array), verify the job's row starts at the variable's default
* 2) Set a different value on the row and enable it, then reset it
* 3) Verify the value equals the inherited value and the override stays enabled; verify invalid input is reported
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationResetValueToInheritedTest, "VirtualProduction.MovieGraph.VariableEvaluation.ResetValueToInherited", VariableEvaluationTestFlags);
bool FVariableEvaluationResetValueToInheritedTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationResetValueToInheritedTest");
	if (!Fixture.IsValid())
	{
		AddError(TEXT("Unable to create the graph, job, or shot."));
		return false;
	}

	UMovieGraphConfig* Graph = Fixture.Graph;
	UEnum* ValueTypeEnum = StaticEnum<EMovieGraphValueType>();
	UScriptStruct* VectorStruct = TBaseStructure<FVector>::Get();

	// Each case: the variable (with its default set), and a function which sets a different value on the job's row
	using FSetCustomValue = TFunction<bool(UMovieJobVariableAssignmentContainer*, const UMovieGraphVariable*)>;
	TArray<TPair<UMovieGraphVariable*, FSetCustomValue>> Cases;
	auto AddCase = [&Cases](UMovieGraphVariable* InVariable, FSetCustomValue&& InSetCustomValue)
	{
		Cases.Emplace(InVariable, MoveTemp(InSetCustomValue));
	};

	UMovieGraphVariable* BoolVariable = AddVariableOfType(Graph, "BoolVariable", EMovieGraphValueType::Bool);
	BoolVariable->SetValueBool(true);
	AddCase(BoolVariable, [](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable) { return InAssignments->SetValueBool(InVariable, false); });

	UMovieGraphVariable* ByteVariable = AddVariableOfType(Graph, "ByteVariable", EMovieGraphValueType::Byte);
	ByteVariable->SetValueByte(7);
	AddCase(ByteVariable, [](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable) { return InAssignments->SetValueByte(InVariable, 9); });

	UMovieGraphVariable* Int32Variable = AddVariableOfType(Graph, "Int32Variable", EMovieGraphValueType::Int32);
	Int32Variable->SetValueInt32(5);
	AddCase(Int32Variable, [](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable) { return InAssignments->SetValueInt32(InVariable, 0); });

	UMovieGraphVariable* Int64Variable = AddVariableOfType(Graph, "Int64Variable", EMovieGraphValueType::Int64);
	Int64Variable->SetValueInt64(1099511627776);
	AddCase(Int64Variable, [](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable) { return InAssignments->SetValueInt64(InVariable, 42); });

	UMovieGraphVariable* FloatVariable = AddVariableOfType(Graph, "FloatVariable", EMovieGraphValueType::Float);
	FloatVariable->SetValueFloat(1.5f);
	AddCase(FloatVariable, [](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable) { return InAssignments->SetValueFloat(InVariable, 2.5f); });

	UMovieGraphVariable* DoubleVariable = AddVariableOfType(Graph, "DoubleVariable", EMovieGraphValueType::Double);
	DoubleVariable->SetValueDouble(2.25);
	AddCase(DoubleVariable, [](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable) { return InAssignments->SetValueDouble(InVariable, 0.0); });

	UMovieGraphVariable* NameVariable = AddVariableOfType(Graph, "NameVariable", EMovieGraphValueType::Name);
	NameVariable->SetValueName("DefaultName");
	AddCase(NameVariable, [](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable) { return InAssignments->SetValueName(InVariable, NAME_None); });

	UMovieGraphVariable* StringVariable = AddVariableOfType(Graph, "StringVariable", EMovieGraphValueType::String);
	StringVariable->SetValueString(TEXT("abc"));
	AddCase(StringVariable, [](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable) { return InAssignments->SetValueString(InVariable, FString()); });

	UMovieGraphVariable* TextVariable = AddVariableOfType(Graph, "TextVariable", EMovieGraphValueType::Text);
	TextVariable->SetValueText(FText::FromString(TEXT("Default Text")));
	AddCase(TextVariable, [](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable) { return InAssignments->SetValueText(InVariable, FText::FromString(TEXT("Other Text"))); });

	UMovieGraphVariable* EnumVariable = AddVariableOfType(Graph, "EnumVariable", EMovieGraphValueType::Enum, ValueTypeEnum);
	EnumVariable->SetValueEnum(static_cast<uint8>(EMovieGraphValueType::Float), ValueTypeEnum);
	AddCase(EnumVariable, [ValueTypeEnum](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable)
	{
		return InAssignments->SetValueEnum(InVariable, static_cast<uint8>(EMovieGraphValueType::Bool), ValueTypeEnum);
	});

	UMovieGraphVariable* StructVariable = AddVariableOfType(Graph, "StructVariable", EMovieGraphValueType::Struct, VectorStruct);
	StructVariable->SetValueStruct(FConstStructView::Make(FVector(1.0, 2.0, 3.0)));
	AddCase(StructVariable, [](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable) { return InAssignments->SetValueStruct(InVariable, FConstStructView::Make(FVector::ZeroVector)); });

	UMovieGraphVariable* ObjectVariable = AddVariableOfType(Graph, "ObjectVariable", EMovieGraphValueType::Object, UObject::StaticClass());
	ObjectVariable->SetValueObject(Graph);
	AddCase(ObjectVariable, [](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable) { return InAssignments->SetValueObject(InVariable, nullptr); });

	UMovieGraphVariable* SoftObjectVariable = AddVariableOfType(Graph, "SoftObjectVariable", EMovieGraphValueType::SoftObject, UObject::StaticClass());
	SoftObjectVariable->SetValueSerializedString(Graph->GetPathName());
	AddCase(SoftObjectVariable, [](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable) { return InAssignments->SetValueSerializedString(InVariable, TEXT("None")); });

	UMovieGraphVariable* ClassVariable = AddVariableOfType(Graph, "ClassVariable", EMovieGraphValueType::Class, UObject::StaticClass());
	ClassVariable->SetValueClass(UMovieGraphConfig::StaticClass());
	AddCase(ClassVariable, [](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable) { return InAssignments->SetValueClass(InVariable, UMoviePipelineExecutorJob::StaticClass()); });

	UMovieGraphVariable* SoftClassVariable = AddVariableOfType(Graph, "SoftClassVariable", EMovieGraphValueType::SoftClass, UObject::StaticClass());
	SoftClassVariable->SetValueSerializedString(UMovieGraphConfig::StaticClass()->GetPathName());
	AddCase(SoftClassVariable, [](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable) { return InAssignments->SetValueSerializedString(InVariable, TEXT("None")); });

	UMovieGraphVariable* ArrayVariable = AddVariableOfType(Graph, "ArrayVariable", EMovieGraphValueType::Int32);
	ArrayVariable->SetValueContainerType(EMovieGraphContainerType::Array);
	ArrayVariable->SetValueSerializedString(TEXT("(1,2,3)"));
	AddCase(ArrayVariable, [](UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable) { return InAssignments->SetValueSerializedString(InVariable, TEXT("()")); });

	Fixture.Job->RefreshAllVariableAssignments();
	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->FindJobVariableAssignmentsForGraph(Graph);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments))
	{
		return false;
	}

	TestEqual(TEXT("Every variable has an assignment"), JobAssignments->GetNumAssignments(), static_cast<uint32>(Cases.Num()));

	for (TPair<UMovieGraphVariable*, FSetCustomValue>& Case : Cases)
	{
		UMovieGraphVariable* Variable = Case.Key;
		const FString What = Variable->GetMemberName();
		const FString DefaultValue = Variable->GetValueSerializedString();

		TestFalse(FString::Printf(TEXT("%s: the default is not empty"), *What), DefaultValue.IsEmpty());
		TestEqual(FString::Printf(TEXT("%s: the row starts at the default"), *What), JobAssignments->GetValueSerializedString(Variable), DefaultValue);
		TestEqual(FString::Printf(TEXT("%s: the inherited value is the default"), *What), JobAssignments->GetInheritedValueSerializedString(Variable), DefaultValue);

		TestTrue(FString::Printf(TEXT("%s: a different value is set"), *What), Case.Value(JobAssignments, Variable));
		TestTrue(FString::Printf(TEXT("%s: the override is enabled"), *What), JobAssignments->SetVariableAssignmentEnableState(Variable, true));
		TestNotEqual(FString::Printf(TEXT("%s: the value differs from the default"), *What), JobAssignments->GetValueSerializedString(Variable), DefaultValue);

		TestTrue(FString::Printf(TEXT("%s: the value is reset"), *What), JobAssignments->ResetValueToInherited(Variable));
		TestEqual(FString::Printf(TEXT("%s: the value is the default after the reset"), *What), JobAssignments->GetValueSerializedString(Variable), DefaultValue);
		TestTrue(FString::Printf(TEXT("%s: the override stays enabled"), *What), IsAssignmentOverrideEnabled(JobAssignments, Variable));
	}

	// Spot-check a few of the typed values after the reset
	bool bBoolValue = false;
	TestTrue(TEXT("Bool is reset to true, not false"), JobAssignments->GetValueBool(BoolVariable, bBoolValue) && bBoolValue);
	FString StringValue;
	TestTrue(TEXT("String is reset to 'abc', not empty"), JobAssignments->GetValueString(StringVariable, StringValue) && (StringValue == TEXT("abc")));
	UObject* ObjectValue = nullptr;
	TestTrue(TEXT("Object is reset to the default object"), JobAssignments->GetValueObject(ObjectVariable, ObjectValue) && (ObjectValue == Graph));

	// Invalid input
	AddExpectedErrorPlain(TEXT("A graph variable must be provided"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedErrorPlain(TEXT("There is no assignment for variable"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedErrorPlain(TEXT("[Empty] (FFrame::GetScriptCallstack() called from native code)"), EAutomationExpectedErrorFlags::Contains, -1);
	TestFalse(TEXT("Resetting without a variable fails"), JobAssignments->ResetValueToInherited(nullptr));
	TestTrue(TEXT("Getting the inherited value without a variable returns nothing"), JobAssignments->GetInheritedValueSerializedString(nullptr).IsEmpty());

	UMovieGraphConfig* OtherGraph = CreateNewMovieGraphConfig("VariableEvaluationResetValueToInheritedTest_Other");
	UMovieGraphVariable* OtherVariable = OtherGraph ? AddInt32Variable(OtherGraph, "OtherVariable", 1) : nullptr;
	if (TestNotNull(TEXT("The other graph's variable is created"), OtherVariable))
	{
		TestFalse(TEXT("Resetting a variable without an assignment fails"), JobAssignments->ResetValueToInherited(OtherVariable));
		TestTrue(TEXT("Getting the inherited value of a variable without an assignment returns nothing"), JobAssignments->GetInheritedValueSerializedString(OtherVariable).IsEmpty());
	}

	return true;
}

/**
* 1) Display a job with the queue's details customization, with an enabled bool override that differs from its default, an enabled string
*    override that matches its default, and an unchecked int row with a custom value
* 2) Verify the variable bag uses the MRG reset extension, that Reset to Default is only offered for the bool row, and that only the
*    unchecked int row is flagged as not using its value
* 3) Reset the bool row; verify it is true again and still enabled; undo and redo the reset
* 4) Verify that Reset to Default is offered on an enabled vector override's row, but not on the row of one of its members
* 5) Display the shot, and verify Reset to Default on its override of the primary graph restores the job's value; disable the shot's
*    override and verify it's only flagged (with the job's override as the source) once its value differs from the job's
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationResetViaDetailsRowTest, "VirtualProduction.MovieGraph.VariableEvaluation.ResetViaDetailsRow", VariableEvaluationTestFlags);
bool FVariableEvaluationResetViaDetailsRowTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationResetViaDetailsRowTest");
	UMovieGraphVariable* BoolVariable = Fixture.IsValid() ? AddVariableOfType(Fixture.Graph, "BoolVariable", EMovieGraphValueType::Bool) : nullptr;
	UMovieGraphVariable* StringVariable = Fixture.IsValid() ? AddVariableOfType(Fixture.Graph, "StringVariable", EMovieGraphValueType::String) : nullptr;
	UMovieGraphVariable* Int32Variable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "Int32Variable", 5) : nullptr;
	UMovieGraphVariable* VectorVariable = Fixture.IsValid()
		? AddVariableOfType(Fixture.Graph, "VectorVariable", EMovieGraphValueType::Struct, TBaseStructure<FVector>::Get())
		: nullptr;
	if (!BoolVariable || !StringVariable || !Int32Variable || !VectorVariable || !GEditor)
	{
		AddError(TEXT("Unable to create the graph, job, shot, or variables."));
		return false;
	}

	BoolVariable->SetValueBool(true);
	StringVariable->SetValueString(TEXT("abc"));
	VectorVariable->SetValueStruct(FConstStructView::Make(FVector(1.0, 2.0, 3.0)));

	Fixture.Job->RefreshAllVariableAssignments();
	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->FindJobVariableAssignmentsForGraph(Fixture.Graph);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments))
	{
		return false;
	}

	TestTrue(TEXT("Containers are transactional, so a reset can be undone"), JobAssignments->HasAnyFlags(RF_Transactional));

	JobAssignments->SetValueBool(BoolVariable, false);
	JobAssignments->SetVariableAssignmentEnableState(BoolVariable, true);
	JobAssignments->SetVariableAssignmentEnableState(StringVariable, true);
	JobAssignments->SetValueInt32(Int32Variable, 9);
	JobAssignments->SetValueStruct(VectorVariable, FConstStructView::Make(FVector(1.0, 5.0, 3.0)));
	JobAssignments->SetVariableAssignmentEnableState(VectorVariable, true);

	{
		const TSharedRef<IPropertyRowGenerator> Generator = MakeQueueItemRowGenerator(Fixture.Job);
		const TSharedPtr<IPropertyHandle> BoolHandle = FindVariableRowHandle(*Generator, FName(BoolVariable->GetMemberName()));
		const TSharedPtr<IPropertyHandle> StringHandle = FindVariableRowHandle(*Generator, FName(StringVariable->GetMemberName()));
		const TSharedPtr<IPropertyHandle> Int32Handle = FindVariableRowHandle(*Generator, FName(Int32Variable->GetMemberName()));
		if (!TestTrue(TEXT("Every variable has a row"), BoolHandle.IsValid() && StringHandle.IsValid() && Int32Handle.IsValid()))
		{
			return false;
		}

		const TSharedPtr<IPropertyHandle> BagHandle = FindVariableBagHandle(BoolHandle);
		const FString* ExtensionClassPath = BagHandle.IsValid() ? BagHandle->GetInstanceMetaData(UE::StructUtils::Metadata::ExtensionClass) : nullptr;
		TestTrue(TEXT("The variable bag uses the MRG details extension"),
			ExtensionClassPath && (*ExtensionClassPath == UMovieJobVariableAssignmentsDetailsExtension::StaticClass()->GetPathName()));

		TestTrue(TEXT("Reset is offered for an enabled override that differs from its default"), UE::MovieRenderPipelineEditor::Private::IsVariableAssignmentResetToInheritedVisible(BoolHandle));
		TestFalse(TEXT("Reset is not offered for an enabled override that matches its default"), UE::MovieRenderPipelineEditor::Private::IsVariableAssignmentResetToInheritedVisible(StringHandle));
		TestFalse(TEXT("Reset is not offered for an unchecked row"), UE::MovieRenderPipelineEditor::Private::IsVariableAssignmentResetToInheritedVisible(Int32Handle));

		// The unchecked int row holds 9 but renders with the graph's default (5), so it's flagged; the enabled rows aren't
		const FString UnusedInt32Text = UE::MovieRenderPipelineEditor::Private::GetUnusedVariableAssignmentValueText(Int32Handle).ToString();
		TestTrue(TEXT("An unchecked row with a value that differs from its default is flagged with the default"),
			UnusedInt32Text.Contains(TEXT("Renders with 5 ")) && UnusedInt32Text.Contains(TEXT("the graph's default")));
		TestTrue(TEXT("The flag's visibility check agrees for the unchecked row"), UE::MovieRenderPipelineEditor::Private::IsVariableAssignmentValueUnused(Int32Handle));
		TestFalse(TEXT("The flag's visibility check agrees for an enabled override"), UE::MovieRenderPipelineEditor::Private::IsVariableAssignmentValueUnused(BoolHandle));
		TestTrue(TEXT("An enabled override that differs from its default isn't flagged"), UE::MovieRenderPipelineEditor::Private::GetUnusedVariableAssignmentValueText(BoolHandle).IsEmpty());
		TestTrue(TEXT("An enabled override that matches its default isn't flagged"), UE::MovieRenderPipelineEditor::Private::GetUnusedVariableAssignmentValueText(StringHandle).IsEmpty());

		UE::MovieRenderPipelineEditor::Private::ResetVariableAssignmentToInherited(BoolHandle);
		bool bBoolValue = false;
		TestTrue(TEXT("Reset restores the bool default (true)"), JobAssignments->GetValueBool(BoolVariable, bBoolValue) && bBoolValue);
		TestTrue(TEXT("Reset keeps the bool override enabled"), IsAssignmentOverrideEnabled(JobAssignments, BoolVariable));
		TestFalse(TEXT("Reset is no longer offered after the reset"), UE::MovieRenderPipelineEditor::Private::IsVariableAssignmentResetToInheritedVisible(BoolHandle));

		TestTrue(TEXT("Undo succeeds"), GEditor->UndoTransaction());
		TestTrue(TEXT("Undo restores the overridden bool value (false)"), JobAssignments->GetValueBool(BoolVariable, bBoolValue) && !bBoolValue);
		TestTrue(TEXT("The bool override is still enabled after undo"), IsAssignmentOverrideEnabled(JobAssignments, BoolVariable));

		TestTrue(TEXT("Redo succeeds"), GEditor->RedoTransaction());
		TestTrue(TEXT("Redo resets the bool value again"), JobAssignments->GetValueBool(BoolVariable, bBoolValue) && bBoolValue);

		UE::MovieRenderPipelineEditor::Private::ResetVariableAssignmentToInherited(Int32Handle);
		TestEqual(TEXT("Reset leaves an unchecked row alone"), GetAssignmentInt32Value(JobAssignments, Int32Variable), 9);

		// The reset override is propagated to the rows of a variable's members, where it hides the stock reset (which would reset to zero)
		const TSharedPtr<IPropertyHandle> VectorHandle = FindVariableRowHandle(*Generator, FName(VectorVariable->GetMemberName()));
		const TSharedPtr<IPropertyHandle> VectorYHandle = VectorHandle.IsValid() ? VectorHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FVector, Y)) : nullptr;
		if (TestTrue(TEXT("The vector variable has a row with a Y member"), VectorYHandle.IsValid() && VectorYHandle->IsValidHandle()))
		{
			TestTrue(TEXT("Reset is offered for the enabled vector override"), UE::MovieRenderPipelineEditor::Private::IsVariableAssignmentResetToInheritedVisible(VectorHandle));
			TestFalse(TEXT("Reset is not offered for a member of the vector"), UE::MovieRenderPipelineEditor::Private::IsVariableAssignmentResetToInheritedVisible(VectorYHandle));

			const FString VectorValueBeforeReset = JobAssignments->GetValueSerializedString(VectorVariable);
			UE::MovieRenderPipelineEditor::Private::ResetVariableAssignmentToInherited(VectorYHandle);
			TestEqual(TEXT("Resetting a member of the vector does nothing"), JobAssignments->GetValueSerializedString(VectorVariable), VectorValueBeforeReset);
			TestNotEqual(TEXT("The vector override still differs from its default"), VectorValueBeforeReset, VectorVariable->GetValueSerializedString());
		}
	}

	// Shot override of the primary graph: resets to the job's enabled value
	constexpr bool bIsForPrimaryOverrides = true;
	JobAssignments->SetValueBool(BoolVariable, false);
	UMovieJobVariableAssignmentContainer* ShotAssignments = Fixture.Shot->FindJobVariableAssignmentsForGraph(Fixture.Graph, bIsForPrimaryOverrides);
	if (!TestNotNull(TEXT("Shot assignments exist"), ShotAssignments))
	{
		return false;
	}

	ShotAssignments->SetValueBool(BoolVariable, true);
	ShotAssignments->SetVariableAssignmentEnableState(BoolVariable, true);
	{
		const TSharedRef<IPropertyRowGenerator> Generator = MakeQueueItemRowGenerator(Fixture.Shot);
		const TSharedPtr<IPropertyHandle> BoolHandle = FindVariableRowHandle(*Generator, FName(BoolVariable->GetMemberName()));
		if (!TestTrue(TEXT("The shot has a row for the variable"), BoolHandle.IsValid()))
		{
			return false;
		}

		TArray<UObject*> OuterObjects;
		BoolHandle->GetOuterObjects(OuterObjects);
		TestTrue(TEXT("The shot row edits the shot's override of the primary graph"), (OuterObjects.Num() == 1) && (OuterObjects[0] == ShotAssignments));

		TestTrue(TEXT("Reset is offered for the shot override"), UE::MovieRenderPipelineEditor::Private::IsVariableAssignmentResetToInheritedVisible(BoolHandle));
		UE::MovieRenderPipelineEditor::Private::ResetVariableAssignmentToInherited(BoolHandle);
		bool bBoolValue = true;
		TestTrue(TEXT("Reset restores the job's value (false)"), ShotAssignments->GetValueBool(BoolVariable, bBoolValue) && !bBoolValue);
		TestTrue(TEXT("Reset keeps the shot override enabled"), IsAssignmentOverrideEnabled(ShotAssignments, BoolVariable));

		// Once disabled, the shot's row is only flagged if its value differs from the job's value, which is what renders
		ShotAssignments->SetVariableAssignmentEnableState(BoolVariable, false);
		TestTrue(TEXT("An unchecked shot row that matches the job's value isn't flagged"), UE::MovieRenderPipelineEditor::Private::GetUnusedVariableAssignmentValueText(BoolHandle).IsEmpty());

		ShotAssignments->SetValueBool(BoolVariable, true);
		TestTrue(TEXT("An unchecked shot row that differs from the job's value is flagged with the job's override"),
			UE::MovieRenderPipelineEditor::Private::GetUnusedVariableAssignmentValueText(BoolHandle).ToString().Contains(TEXT("the job's override")));
	}

	return true;
}

/**
* 1) Enable an int32 override, and leave another int32 row unchecked
* 2) Change both variables' types
* 3) Verify the enabled override is disabled and set to the new default with a warning, and the unchecked row gets the new default silently
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationTypeChangeDisablesOverrideTest, "VirtualProduction.MovieGraph.VariableEvaluation.TypeChangeDisablesOverride", VariableEvaluationTestFlags);
bool FVariableEvaluationTypeChangeDisablesOverrideTest::RunTest(const FString& Parameters)
{
	// Warnings aren't suppressed, so the expected type change warning is checked
	constexpr bool bSuppressWarnings = false;
	SetupTest(this, bSuppressWarnings);

	const FVariableEvaluationFixture Fixture = MakeFixture("VariableEvaluationTypeChangeDisablesOverrideTest");
	UMovieGraphVariable* EnabledVariable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "EnabledVariable", 3) : nullptr;
	UMovieGraphVariable* UncheckedVariable = Fixture.IsValid() ? AddInt32Variable(Fixture.Graph, "UncheckedVariable", 4) : nullptr;
	if (!EnabledVariable || !UncheckedVariable)
	{
		AddError(TEXT("Unable to create the graph, job, shot, or variables."));
		return false;
	}

	Fixture.Job->RefreshAllVariableAssignments();
	UMovieJobVariableAssignmentContainer* JobAssignments = Fixture.Job->FindJobVariableAssignmentsForGraph(Fixture.Graph);
	if (!TestNotNull(TEXT("Job assignments exist"), JobAssignments))
	{
		return false;
	}

	SetInt32Override(JobAssignments, EnabledVariable, 5, true);

	EnabledVariable->SetValueType(EMovieGraphValueType::Bool);
	EnabledVariable->SetValueBool(true);
	UncheckedVariable->SetValueType(EMovieGraphValueType::String);
	UncheckedVariable->SetValueString(TEXT("abc"));

	// Exactly one warning, for the enabled override. The unchecked row's type change is silent; a warning for it wouldn't be expected, so
	// it would be reported.
	AddExpectedMessage(TEXT("The override of variable 'EnabledVariable'"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	Fixture.Job->RefreshAllVariableAssignments();

	bool bBoolValue = false;
	TestEqual(TEXT("The retyped assignment has the new type"), JobAssignments->GetValueType(EnabledVariable), EMovieGraphValueType::Bool);
	TestFalse(TEXT("The retyped override is disabled"), IsAssignmentOverrideEnabled(JobAssignments, EnabledVariable));
	TestTrue(TEXT("The retyped override has the new default"), JobAssignments->GetValueBool(EnabledVariable, bBoolValue) && bBoolValue);
	TestEqual(TEXT("The new default is recorded"), GetLastSyncedInheritedValue(JobAssignments, EnabledVariable), EnabledVariable->GetValueSerializedString());

	FString StringValue;
	TestTrue(TEXT("The retyped unchecked row has the new default"), JobAssignments->GetValueString(UncheckedVariable, StringValue) && (StringValue == TEXT("abc")));
	TestFalse(TEXT("The retyped unchecked row stays unchecked"), IsAssignmentOverrideEnabled(JobAssignments, UncheckedVariable));

	return true;
}

/**
* 1) Save a container with synced rows to a package, then load a copy of the package
* 2) Verify the loaded container has the same record and values, and that its rows still count as not changed by the user
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVariableEvaluationSyncRecordSaveLoadTest, "VirtualProduction.MovieGraph.VariableEvaluation.SyncRecordSaveLoad", VariableEvaluationTestFlags);
bool FVariableEvaluationSyncRecordSaveLoadTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("VariableEvaluationSyncRecordSaveLoadTest");
	UMovieGraphVariable* Variable = Graph ? AddVariableOfType(Graph, "StringVariable", EMovieGraphValueType::String) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph or the variable."));
		return false;
	}

	Variable->SetValueString(TEXT("abc"));

	// Each run gets its own mount and package names, so leftovers from earlier runs (files, and packages that haven't been garbage
	// collected yet) are never found
	const FString RunId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString MountRoot = TEXT("/MovieGraphVariableEvaluationTests/");
	const FString MountContentDir = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("MovieGraphVariableEvaluationTests"), RunId) + TEXT("/");
	FPackageName::RegisterMountPoint(MountRoot, MountContentDir);
	ON_SCOPE_EXIT
	{
		FPackageName::UnRegisterMountPoint(MountRoot, MountContentDir);
	};

	const FString AssetName = TEXT("Assignments_") + RunId;
	const FString PackageName = MountRoot + AssetName;
	const FString CopyPackageName = MountRoot + AssetName + TEXT("_Copy");
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	const FString CopyFilename = FPackageName::LongPackageNameToFilename(CopyPackageName, FPackageName::GetAssetPackageExtension());

	UPackage* Package = CreatePackage(*PackageName);
	UMovieJobVariableAssignmentContainer* Assignments = NewObject<UMovieJobVariableAssignmentContainer>(Package, *AssetName, RF_Public | RF_Standalone);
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

	// The container isn't owned by a job here, so it's refreshed (updated and synced) the way the job's would be
	Assignments->SetGraphConfig(Graph);
	TArray<TObjectPtr<UMovieJobVariableAssignmentContainer>> AssignmentsToRefresh = { Assignments };
	::MoviePipeline::RefreshVariableAssignments(Graph, AssignmentsToRefresh, Package);
	const TMap<FGuid, FString>* Record = GetLastSyncedInheritedValues(Assignments);
	if (!TestNotNull(TEXT("The record is found"), Record) || !TestEqual(TEXT("The row is recorded"), GetLastSyncedInheritedValue(Assignments, Variable), Variable->GetValueSerializedString()))
	{
		return false;
	}

	// The graph is transient, so don't save a reference to it; the loaded container is pointed back at it below
	Assignments->SetGraphConfig(nullptr);

	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	if (!TestTrue(TEXT("The package is saved"), UPackage::SavePackage(Package, Assignments, *Filename, SaveArgs)))
	{
		return false;
	}

	// Load a copy, so the objects already in memory aren't returned
	if (!TestTrue(TEXT("The package is copied"), IFileManager::Get().Copy(*CopyFilename, *Filename) == COPY_OK))
	{
		return false;
	}

	CopyPackage = LoadPackage(nullptr, *CopyPackageName, LOAD_None);
	UMovieJobVariableAssignmentContainer* LoadedAssignments = CopyPackage ? FindObject<UMovieJobVariableAssignmentContainer>(CopyPackage, *AssetName) : nullptr;
	if (!TestNotNull(TEXT("The container is loaded"), LoadedAssignments) || !TestTrue(TEXT("The loaded container is a different object"), LoadedAssignments != Assignments))
	{
		return false;
	}

	const TMap<FGuid, FString>* LoadedRecord = GetLastSyncedInheritedValues(LoadedAssignments);
	TestTrue(TEXT("The record is loaded"), LoadedRecord && Record && LoadedRecord->OrderIndependentCompareEqual(*Record));
	TestTrue(TEXT("The loaded container is transactional"), LoadedAssignments->HasAnyFlags(RF_Transactional));

	// Because the record was loaded, the row still follows the default (rather than being treated as customized)
	LoadedAssignments->SetGraphConfig(Graph);
	Variable->SetValueString(TEXT("xyz"));
	TArray<TObjectPtr<UMovieJobVariableAssignmentContainer>> LoadedAssignmentsToRefresh = { LoadedAssignments };
	::MoviePipeline::RefreshVariableAssignments(Graph, LoadedAssignmentsToRefresh, CopyPackage);
	FString StringValue;
	TestTrue(TEXT("The loaded row follows a default change"), LoadedAssignments->GetValueString(Variable, StringValue) && (StringValue == TEXT("xyz")));

	return true;
}
}

#endif // WITH_DEV_AUTOMATION_TESTS
