// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "MovieGraphEditorTestUtilities.h"

#include "Customizations/Graph/MovieJobVariableAssignmentsDetails.h"
#include "Customizations/JobCustomization.h"
#include "Editor.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphImageOperators.h"
#include "Graph/MovieGraphTraversalContext.h"
#include "Graph/MovieGraphValueContainer.h"
#include "Graph/Nodes/MovieGraphDeferredPassNode.h"
#include "Graph/Nodes/MovieGraphSubgraphNode.h"
#include "Graph/Nodes/MovieGraphVariableNode.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "MovieJobVariableAssignmentContainer.h"
#include "MoviePipelineAntiAliasingSetting.h"
#include "MoviePipelineBasicConfig.h"
#include "MoviePipelineDeferredPasses.h"
#include "MoviePipelinePrimaryConfig.h"
#include "MoviePipelineQueue.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

namespace UE::MovieGraph::Private::Tests
{
namespace
{
constexpr EAutomationTestFlags MultiJobVariableTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

const TCHAR* OverrideTogglePrefix = TEXT("bOverride_");

UMovieGraphVariable* AddTypedVariable(UMovieGraphConfig* InGraph, const FName InName, const EMovieGraphValueType InType, const UObject* InTypeObject = nullptr)
{
	UMovieGraphVariable* Variable = InGraph->AddVariable(InName);
	if (Variable)
	{
		Variable->SetValueType(InType, const_cast<UObject*>(InTypeObject));
	}

	return Variable;
}

/** Adds bool, int32, string and enum variables to the graph. Returns false if any of them could not be added. */
bool AddVariablesOfEachType(UMovieGraphConfig* InGraph, TArray<UMovieGraphVariable*>& OutVariables)
{
	OutVariables =
	{
		AddTypedVariable(InGraph, "BoolVariable", EMovieGraphValueType::Bool),
		AddTypedVariable(InGraph, "Int32Variable", EMovieGraphValueType::Int32),
		AddTypedVariable(InGraph, "StringVariable", EMovieGraphValueType::String),
		AddTypedVariable(InGraph, "EnumVariable", EMovieGraphValueType::Enum, StaticEnum<EMovieGraphValueType>())
	};

	return !OutVariables.Contains(nullptr);
}

UMoviePipelineExecutorJob* CreateJob(UMovieGraphConfig* InGraph)
{
	UMoviePipelineExecutorJob* Job = NewObject<UMoviePipelineExecutorJob>(GetTransientPackage(), NAME_None, RF_Transactional);
	if (InGraph)
	{
		Job->SetGraphPreset(InGraph);
	}

	return Job;
}

UMoviePipelineExecutorShot* AddShot(UMoviePipelineExecutorJob* InJob)
{
	UMoviePipelineExecutorShot* Shot = NewObject<UMoviePipelineExecutorShot>(InJob, NAME_None, RF_Transactional);
	InJob->ShotInfo.Add(Shot);
	return Shot;
}

/** Includes InSubgraph in InParentGraph through a subgraph node. */
void AddSubgraph(UMovieGraphConfig* InParentGraph, UMovieGraphConfig* InSubgraph)
{
	UMovieGraphSubgraphNode* SubgraphNode = InParentGraph->ConstructRuntimeNode<UMovieGraphSubgraphNode>();
	SubgraphNode->SetSubGraphAsset(TSoftObjectPtr<UMovieGraphConfig>(InSubgraph));
	InParentGraph->AddLabeledEdge(SubgraphNode, UMovieGraphNode::GlobalsPinName, InParentGraph->GetOutputNode(), UMovieGraphNode::GlobalsPinName);
}

TConstArrayView<FPropertyBagPropertyDesc> GetDescs(const UMovieJobVariableAssignmentContainer* InContainer)
{
	const UPropertyBag* BagStruct = InContainer ? InContainer->GetPropertyBagStruct() : nullptr;
	return BagStruct ? BagStruct->GetPropertyDescs() : TConstArrayView<FPropertyBagPropertyDesc>();
}

FString GetMetaDataValue(const FPropertyBagPropertyDesc& InDesc, const FName InKey)
{
	const FPropertyBagPropertyDescMetaData* MetaData = InDesc.MetaData.FindByPredicate([InKey](const FPropertyBagPropertyDescMetaData& InMetaData)
	{
		return InMetaData.Key == InKey;
	});
	return MetaData ? MetaData->Value : FString();
}

FName GetOverrideToggleName(const UMovieGraphVariable* InVariable)
{
	return FName(FString(OverrideTogglePrefix) + InVariable->GetGuid().ToString());
}

/**
 * Tests that the descs are laid out canonically: one value desc per variable followed by its override toggle desc, in the given variable
 * order, with IDs and names derived from the variable GUIDs.
 */
void TestCanonicalLayout(FAutomationTestBase& InTest, const FString& InWhat, const UMovieJobVariableAssignmentContainer* InContainer, const TArray<const UMovieGraphVariable*>& InVariables)
{
	const TConstArrayView<FPropertyBagPropertyDesc> Descs = GetDescs(InContainer);
	if (!InTest.TestEqual(FString::Printf(TEXT("%s: two descs per variable"), *InWhat), Descs.Num(), InVariables.Num() * 2))
	{
		return;
	}

	for (int32 VariableIndex = 0; VariableIndex < InVariables.Num(); ++VariableIndex)
	{
		const UMovieGraphVariable* Variable = InVariables[VariableIndex];
		const FPropertyBagPropertyDesc& ValueDesc = Descs[VariableIndex * 2];
		const FPropertyBagPropertyDesc& ToggleDesc = Descs[(VariableIndex * 2) + 1];
		const FString VariableWhat = FString::Printf(TEXT("%s: variable '%s'"), *InWhat, *Variable->GetMemberName());

		InTest.TestEqual(FString::Printf(TEXT("%s: value desc name"), *VariableWhat), ValueDesc.Name, FName(Variable->GetMemberName()));
		InTest.TestEqual(FString::Printf(TEXT("%s: value desc ID is the variable GUID"), *VariableWhat), ValueDesc.ID, Variable->GetGuid());
		InTest.TestEqual(FString::Printf(TEXT("%s: toggle desc follows the value desc"), *VariableWhat), ToggleDesc.Name, GetOverrideToggleName(Variable));
		InTest.TestEqual(FString::Printf(TEXT("%s: toggle desc is a bool"), *VariableWhat), ToggleDesc.ValueType, EPropertyBagPropertyType::Bool);
		InTest.TestEqual(FString::Printf(TEXT("%s: value desc EditCondition names the toggle"), *VariableWhat), GetMetaDataValue(ValueDesc, "EditCondition"), ToggleDesc.Name.ToString());
		InTest.TestTrue(FString::Printf(TEXT("%s: toggle desc ID is derived from the variable GUID"), *VariableWhat),
			ToggleDesc.ID.IsValid() && (ToggleDesc.ID != Variable->GetGuid()));
	}
}

/** Finds the node (searching recursively) generated by InGenerator for the property named InPropertyName. */
TSharedPtr<IDetailTreeNode> FindPropertyNode(const IPropertyRowGenerator& InGenerator, const FName InPropertyName)
{
	TArray<TSharedRef<IDetailTreeNode>> NodesToVisit = InGenerator.GetRootTreeNodes();
	while (!NodesToVisit.IsEmpty())
	{
		const TSharedRef<IDetailTreeNode> Node = NodesToVisit.Pop();
		const TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();
		if (Handle.IsValid() && Handle->IsValidHandle() && Handle->GetProperty() && (Handle->GetProperty()->GetFName() == InPropertyName))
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

TSharedPtr<IPropertyHandle> FindPropertyHandle(const IPropertyRowGenerator& InGenerator, const FName InPropertyName)
{
	const TSharedPtr<IDetailTreeNode> Node = FindPropertyNode(InGenerator, InPropertyName);
	return Node.IsValid() ? Node->CreatePropertyHandle() : nullptr;
}

/** Returns the handle of the FInstancedPropertyBag that InBagChildHandle (the handle of a property in the bag) belongs to. */
TSharedPtr<IPropertyHandle> FindBagHandle(TSharedPtr<IPropertyHandle> InBagChildHandle)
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

/** Makes a row generator which displays objects with the queue's job/shot details customization. */
TSharedRef<IPropertyRowGenerator> MakeJobRowGenerator(const TArray<UObject*>& InObjects)
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FPropertyRowGeneratorArgs Args;
	Args.bAllowMultipleTopLevelObjects = false;
	TSharedRef<IPropertyRowGenerator> Generator = PropertyEditorModule.CreatePropertyRowGenerator(Args);
	Generator->RegisterInstancedCustomPropertyLayout(UMoviePipelineExecutorJob::StaticClass(), FOnGetDetailCustomizationInstance::CreateStatic(&FJobDetailsCustomization::MakeInstance));
	Generator->RegisterInstancedCustomPropertyLayout(UMoviePipelineExecutorShot::StaticClass(), FOnGetDetailCustomizationInstance::CreateStatic(&FJobDetailsCustomization::MakeInstance));
	Generator->SetObjects(InObjects);
	return Generator;
}

int32 GetInt32Value(UMovieJobVariableAssignmentContainer* InContainer, const UMovieGraphVariable* InVariable)
{
	int32 Value = INDEX_NONE;
	InContainer->GetValueInt32(InVariable, Value);
	return Value;
}

/** Returns the override's enable state, reporting an error (and returning false) if the container has no toggle for the variable. */
bool GetEnableState(FAutomationTestBase& InTest, UMovieJobVariableAssignmentContainer* InContainer, const UMovieGraphVariable* InVariable)
{
	bool bIsEnabled = false;
	if (!InContainer->GetVariableAssignmentEnableState(InVariable, bIsEnabled))
	{
		InTest.AddError(FString::Printf(TEXT("Unable to read the override enable state of variable '%s'."), *InVariable->GetMemberName()));
		return false;
	}

	return bIsEnabled;
}
}

/**
* 1) Create a graph with bool, int32, string and enum variables, and two jobs which use it
* 2) Verify the two jobs' assignment containers share one property bag struct, and that its layout is canonical
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMultiJobVariableSharedBagStructTest, "VirtualProduction.MovieGraph.MultiJobVariables.SharedBagStruct", MultiJobVariableTestFlags);
bool FMultiJobVariableSharedBagStructTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("MultiJobVariableSharedBagStructTest");
	TArray<UMovieGraphVariable*> Variables;
	if (!Graph || !AddVariablesOfEachType(Graph, Variables))
	{
		AddError(TEXT("Unable to create the graph or its variables."));
		return false;
	}

	UMoviePipelineExecutorJob* JobA = CreateJob(Graph);
	UMoviePipelineExecutorJob* JobB = CreateJob(Graph);

	UMovieJobVariableAssignmentContainer* ContainerA = JobA->FindJobVariableAssignmentsForGraph(Graph);
	UMovieJobVariableAssignmentContainer* ContainerB = JobB->FindJobVariableAssignmentsForGraph(Graph);
	if (!TestNotNull(TEXT("Job A has assignments"), ContainerA) || !TestNotNull(TEXT("Job B has assignments"), ContainerB))
	{
		return false;
	}

	TestNotNull(TEXT("The assignments have a bag struct"), ContainerA->GetPropertyBagStruct());
	TestTrue(TEXT("The jobs' assignments share a bag struct"), ContainerA->GetPropertyBagStruct() == ContainerB->GetPropertyBagStruct());
	TestCanonicalLayout(*this, TEXT("Job A"), ContainerA, TArray<const UMovieGraphVariable*>(Variables));
	TestTrue(TEXT("Containers are created transactional, so edits to them can be undone"), ContainerA->HasAnyFlags(RF_Transactional));

	// Values stay independent even though the struct is shared
	TestTrue(TEXT("Job A override is set"), ContainerA->SetValueInt32(Variables[1], 5) && ContainerA->SetVariableAssignmentEnableState(Variables[1], true));
	TestEqual(TEXT("Job A has its own value"), GetInt32Value(ContainerA, Variables[1]), 5);
	TestEqual(TEXT("Job B keeps the default value"), GetInt32Value(ContainerB, Variables[1]), 0);
	TestFalse(TEXT("Job B override stays disabled"), GetEnableState(*this, ContainerB, Variables[1]));

	// Refreshing again changes nothing
	const UPropertyBag* BagStruct = ContainerA->GetPropertyBagStruct();
	JobA->GetGraphVariableAssignments();
	TestTrue(TEXT("Refreshing keeps the same bag struct"), ContainerA->GetPropertyBagStruct() == BagStruct);
	TestEqual(TEXT("Refreshing keeps the value"), GetInt32Value(ContainerA, Variables[1]), 5);

	return true;
}

/**
* 1) Create two different primary graphs that both include the same subgraph, and a job for each
* 2) Verify the jobs' subgraph assignments share a bag struct, and their primary graph assignments don't
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMultiJobVariableSharedBagStructSubgraphTest, "VirtualProduction.MovieGraph.MultiJobVariables.SharedBagStructSubgraph", MultiJobVariableTestFlags);
bool FMultiJobVariableSharedBagStructSubgraphTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	UMovieGraphConfig* Subgraph = CreateNewMovieGraphConfig("MultiJobVariableSubgraphTest_Subgraph");
	UMovieGraphConfig* ParentGraphA = CreateNewMovieGraphConfig("MultiJobVariableSubgraphTest_ParentA");
	UMovieGraphConfig* ParentGraphB = CreateNewMovieGraphConfig("MultiJobVariableSubgraphTest_ParentB");
	if (!Subgraph || !ParentGraphA || !ParentGraphB
		|| !AddTypedVariable(Subgraph, "SubgraphVariable", EMovieGraphValueType::Int32)
		|| !AddTypedVariable(ParentGraphA, "ParentVariable", EMovieGraphValueType::Int32)
		|| !AddTypedVariable(ParentGraphB, "ParentVariable", EMovieGraphValueType::Int32))
	{
		AddError(TEXT("Unable to create the graphs or their variables."));
		return false;
	}

	AddSubgraph(ParentGraphA, Subgraph);
	AddSubgraph(ParentGraphB, Subgraph);

	UMoviePipelineExecutorJob* JobA = CreateJob(ParentGraphA);
	UMoviePipelineExecutorJob* JobB = CreateJob(ParentGraphB);

	const UMovieJobVariableAssignmentContainer* SubgraphContainerA = JobA->FindJobVariableAssignmentsForGraph(Subgraph);
	const UMovieJobVariableAssignmentContainer* SubgraphContainerB = JobB->FindJobVariableAssignmentsForGraph(Subgraph);
	const UMovieJobVariableAssignmentContainer* ParentContainerA = JobA->FindJobVariableAssignmentsForGraph(ParentGraphA);
	const UMovieJobVariableAssignmentContainer* ParentContainerB = JobB->FindJobVariableAssignmentsForGraph(ParentGraphB);
	if (!TestNotNull(TEXT("Job A has subgraph assignments"), SubgraphContainerA) || !TestNotNull(TEXT("Job B has subgraph assignments"), SubgraphContainerB)
		|| !TestNotNull(TEXT("Job A has parent graph assignments"), ParentContainerA) || !TestNotNull(TEXT("Job B has parent graph assignments"), ParentContainerB))
	{
		return false;
	}

	TestNotNull(TEXT("The subgraph assignments have a bag struct"), SubgraphContainerA->GetPropertyBagStruct());
	TestTrue(TEXT("The subgraph assignments share a bag struct"), SubgraphContainerA->GetPropertyBagStruct() == SubgraphContainerB->GetPropertyBagStruct());

	// The parent graphs' variables have the same name and type, but they are different variables (different GUIDs)
	TestTrue(TEXT("The assignments of different parent graphs don't share a bag struct"), ParentContainerA->GetPropertyBagStruct() != ParentContainerB->GetPropertyBagStruct());

	return true;
}

/**
* 1) Create two jobs using the same graph, which has a job-only variable, each with a shot
* 2) Verify the shots' overrides of the job graph share a bag struct, and exclude the job-only variable
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMultiJobVariableShotOverridesShareBagTest, "VirtualProduction.MovieGraph.MultiJobVariables.ShotOverridesShareBag", MultiJobVariableTestFlags);
bool FMultiJobVariableShotOverridesShareBagTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("MultiJobVariableShotOverridesShareBagTest");
	UMovieGraphVariable* SharedVariable = Graph ? AddTypedVariable(Graph, "SharedVariable", EMovieGraphValueType::Int32) : nullptr;
	UMovieGraphVariable* JobOnlyVariable = Graph ? AddTypedVariable(Graph, "JobOnlyVariable", EMovieGraphValueType::Int32) : nullptr;
	if (!SharedVariable || !JobOnlyVariable)
	{
		AddError(TEXT("Unable to create the graph or its variables."));
		return false;
	}

	JobOnlyVariable->SetRestrictedToJob(true);

	UMoviePipelineExecutorJob* JobA = CreateJob(nullptr);
	UMoviePipelineExecutorJob* JobB = CreateJob(nullptr);
	UMoviePipelineExecutorShot* ShotA = AddShot(JobA);
	UMoviePipelineExecutorShot* ShotB = AddShot(JobB);
	JobA->SetGraphPreset(Graph);
	JobB->SetGraphPreset(Graph);

	constexpr bool bIsForPrimaryOverrides = true;
	const UMovieJobVariableAssignmentContainer* ShotContainerA = ShotA->FindJobVariableAssignmentsForGraph(Graph, bIsForPrimaryOverrides);
	const UMovieJobVariableAssignmentContainer* ShotContainerB = ShotB->FindJobVariableAssignmentsForGraph(Graph, bIsForPrimaryOverrides);
	const UMovieJobVariableAssignmentContainer* JobContainerA = JobA->FindJobVariableAssignmentsForGraph(Graph);
	if (!TestNotNull(TEXT("Shot A has primary graph overrides"), ShotContainerA) || !TestNotNull(TEXT("Shot B has primary graph overrides"), ShotContainerB)
		|| !TestNotNull(TEXT("Job A has assignments"), JobContainerA))
	{
		return false;
	}

	TestTrue(TEXT("The shots' primary graph overrides share a bag struct"), ShotContainerA->GetPropertyBagStruct() == ShotContainerB->GetPropertyBagStruct());
	TestEqual(TEXT("The shot overrides exclude the job-only variable"), ShotContainerA->GetNumAssignments(), 1u);
	TestEqual(TEXT("The job assignments include the job-only variable"), JobContainerA->GetNumAssignments(), 2u);
	TestTrue(TEXT("Job and shot assignments have different bag structs"), ShotContainerA->GetPropertyBagStruct() != JobContainerA->GetPropertyBagStruct());
	TestCanonicalLayout(*this, TEXT("Shot A"), ShotContainerA, TArray<const UMovieGraphVariable*>{ SharedVariable });

	return true;
}

/**
* 1) Create two jobs which use the same graph
* 2) Add, rename and reorder the graph's variables, refreshing one job after every change and the other only at the end
* 3) Verify both jobs end up with identical descs (and bag structs) in the graph's variable order, each value desc followed by its toggle
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMultiJobVariableDeterministicOrderTest, "VirtualProduction.MovieGraph.MultiJobVariables.DeterministicOrder", MultiJobVariableTestFlags);
bool FMultiJobVariableDeterministicOrderTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("MultiJobVariableDeterministicOrderTest");
	UMovieGraphVariable* VariableA = Graph ? AddTypedVariable(Graph, "VariableA", EMovieGraphValueType::Int32) : nullptr;
	UMovieGraphVariable* VariableB = Graph ? AddTypedVariable(Graph, "VariableB", EMovieGraphValueType::String) : nullptr;
	if (!VariableA || !VariableB)
	{
		AddError(TEXT("Unable to create the graph or its variables."));
		return false;
	}

	UMoviePipelineExecutorJob* RefreshedOftenJob = CreateJob(Graph);
	UMoviePipelineExecutorJob* RefreshedOnceJob = CreateJob(Graph);

	UMovieJobVariableAssignmentContainer* RefreshedOftenContainer = RefreshedOftenJob->FindJobVariableAssignmentsForGraph(Graph);
	UMovieJobVariableAssignmentContainer* RefreshedOnceContainer = RefreshedOnceJob->FindJobVariableAssignmentsForGraph(Graph);
	if (!TestNotNull(TEXT("First job has assignments"), RefreshedOftenContainer) || !TestNotNull(TEXT("Second job has assignments"), RefreshedOnceContainer))
	{
		return false;
	}

	RefreshedOftenContainer->SetValueInt32(VariableA, 5);
	RefreshedOftenContainer->SetVariableAssignmentEnableState(VariableA, true);

	UMovieGraphVariable* VariableC = AddTypedVariable(Graph, "VariableC", EMovieGraphValueType::Bool);
	if (!TestNotNull(TEXT("Variable C is added"), VariableC))
	{
		return false;
	}

	RefreshedOftenJob->GetGraphVariableAssignments();
	TestTrue(TEXT("Variable A is renamed"), VariableA->SetMemberName(TEXT("RenamedVariableA")));
	RefreshedOftenJob->GetGraphVariableAssignments();
	Graph->MoveVariableToIndex(VariableC, 0);
	RefreshedOftenJob->GetGraphVariableAssignments();
	// The index is an insertion position, so moving to the end uses one past the last index
	Graph->MoveVariableToIndex(VariableA, Graph->GetVariables().Num());
	RefreshedOftenJob->GetGraphVariableAssignments();
	RefreshedOnceJob->GetGraphVariableAssignments();

	const TArray<const UMovieGraphVariable*> ExpectedOrder(Graph->GetVariables());
	TestTrue(TEXT("The graph's variables were reordered"), ExpectedOrder == TArray<const UMovieGraphVariable*>{ VariableC, VariableB, VariableA });
	TestCanonicalLayout(*this, TEXT("Job refreshed after every change"), RefreshedOftenContainer, ExpectedOrder);
	TestCanonicalLayout(*this, TEXT("Job refreshed once"), RefreshedOnceContainer, ExpectedOrder);
	TestTrue(TEXT("Both jobs share a bag struct"), RefreshedOftenContainer->GetPropertyBagStruct() == RefreshedOnceContainer->GetPropertyBagStruct());

	TestEqual(TEXT("The override follows the renamed and moved variable"), GetInt32Value(RefreshedOftenContainer, VariableA), 5);
	TestTrue(TEXT("The override stays enabled"), GetEnableState(*this, RefreshedOftenContainer, VariableA));

	// Unchanged variables skip rebuilding the descs, so make sure a change to only the variable's description (and only its case) still
	// reaches them
	for (const TCHAR* Description : { TEXT("Updated description"), TEXT("updated description") })
	{
		VariableB->Description = Description;
		RefreshedOftenJob->GetGraphVariableAssignments();
		const FPropertyBagPropertyDesc* ValueDesc = GetDescs(RefreshedOftenContainer).FindByPredicate([VariableB](const FPropertyBagPropertyDesc& InDesc)
		{
			return InDesc.ID == VariableB->GetGuid();
		});
		TestTrue(FString::Printf(TEXT("The tooltip is updated to '%s'"), Description),
			ValueDesc && GetMetaDataValue(*ValueDesc, "ToolTip").Equals(Description, ESearchCase::CaseSensitive));
	}

	return true;
}

/**
* 1) Replace a job's assignments with ones laid out the way older versions did: random desc IDs and toggle names, a toggle ordered before
*    its value, and a desc for a variable that has since been renamed
* 2) Set values and enable states, then update the assignments
* 3) Verify the layout is now canonical and shared with a new job, the values and enable states are kept (including through the rename),
*    the overrides apply during evaluation, and that a second update changes nothing
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMultiJobVariableLegacyIdMigrationTest, "VirtualProduction.MovieGraph.MultiJobVariables.LegacyIdMigration", MultiJobVariableTestFlags);
bool FMultiJobVariableLegacyIdMigrationTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("MultiJobVariableLegacyIdMigrationTest");
	UMovieGraphVariable* IntVariable = Graph ? AddTypedVariable(Graph, "IntVariable", EMovieGraphValueType::Int32) : nullptr;
	UMovieGraphVariable* StringVariable = Graph ? AddTypedVariable(Graph, "StringVariable", EMovieGraphValueType::String) : nullptr;
	UMovieGraphVariable* RenamedVariable = Graph ? AddTypedVariable(Graph, "RenamedVariable", EMovieGraphValueType::Int32) : nullptr;
	UMovieGraphVariable* DisabledVariable = Graph ? AddTypedVariable(Graph, "DisabledVariable", EMovieGraphValueType::Int32) : nullptr;
	UMovieGraphVariable* PrefixedVariable = Graph ? AddTypedVariable(Graph, "bOverride_Samples", EMovieGraphValueType::Int32) : nullptr;
	const FName ToggleNamedVariableName(FString(OverrideTogglePrefix) + FGuid::NewGuid().ToString());
	UMovieGraphVariable* ToggleNamedVariable = Graph ? AddTypedVariable(Graph, ToggleNamedVariableName, EMovieGraphValueType::Bool) : nullptr;
	if (!IntVariable || !StringVariable || !RenamedVariable || !DisabledVariable || !PrefixedVariable || !ToggleNamedVariable)
	{
		AddError(TEXT("Unable to create the graph or its variables."));
		return false;
	}

	// Wire the renamed variable into a node, so that evaluation resolves it
	UMovieGraphDeferredRenderPassNode* DeferredNode = Graph->ConstructRuntimeNode<UMovieGraphDeferredRenderPassNode>();
	Graph->AddLabeledEdge(DeferredNode, FName(), Graph->GetOutputNode(), UMovieGraphNode::GlobalsPinName);
	const FName WiredPropertyName = GET_MEMBER_NAME_CHECKED(UMovieGraphDeferredRenderPassNode, SpatialSampleCount);
	DeferredNode->PromotePropertyToPin(WiredPropertyName);
	UMovieGraphVariableNode* VariableNode = Graph->ConstructRuntimeNode<UMovieGraphVariableNode>();
	VariableNode->SetVariable(RenamedVariable);
	Graph->AddLabeledEdge(VariableNode, FName(RenamedVariable->GetMemberName()), DeferredNode, WiredPropertyName);

	UMoviePipelineExecutorJob* Job = CreateJob(Graph);
	UMovieJobVariableAssignmentContainer* Container = Job->FindJobVariableAssignmentsForGraph(Graph);
	const FStructProperty* ValueProperty = FindFProperty<FStructProperty>(UMovieJobVariableAssignmentContainer::StaticClass(), TEXT("Value"));
	if (!TestNotNull(TEXT("Job has assignments"), Container) || !TestNotNull(TEXT("Assignments have a Value property"), ValueProperty))
	{
		return false;
	}

	// Build the descs the way older versions did. "RenamedVariable" was called "OldName" when the container was last updated.
	TArray<FPropertyBagPropertyDesc> LegacyDescs;
	TMap<const UMovieGraphVariable*, FName> LegacyToggleNames;
	auto AddLegacyDescs = [&LegacyDescs, &LegacyToggleNames](const UMovieGraphVariable* InVariable, const FName InStoredName, const bool bToggleFirst)
	{
		FPropertyBagPropertyDesc ValueDesc(InStoredName, static_cast<EPropertyBagPropertyType>(InVariable->GetValueType()));
		ValueDesc.ID = FGuid::NewGuid();
		const FName ToggleName(FString(OverrideTogglePrefix) + ValueDesc.ID.ToString());
		ValueDesc.MetaData.Add(FPropertyBagPropertyDescMetaData("VariableGUID", InVariable->GetGuid().ToString()));
		ValueDesc.MetaData.Add(FPropertyBagPropertyDescMetaData("ToolTip", InVariable->Description));
		ValueDesc.MetaData.Add(FPropertyBagPropertyDescMetaData("Category", InVariable->GetCategory()));
		ValueDesc.MetaData.Add(FPropertyBagPropertyDescMetaData("DisplayName", InStoredName.ToString()));
		ValueDesc.MetaData.Add(FPropertyBagPropertyDescMetaData("EditCondition", ToggleName.ToString()));

		FPropertyBagPropertyDesc ToggleDesc(ToggleName, EPropertyBagPropertyType::Bool);
		ToggleDesc.ID = FGuid::NewGuid();
		ToggleDesc.MetaData.Add(FPropertyBagPropertyDescMetaData("VariableGUID", InVariable->GetGuid().ToString()));
		ToggleDesc.MetaData.Add(FPropertyBagPropertyDescMetaData("InlineEditConditionToggle", "true"));

		if (bToggleFirst)
		{
			LegacyDescs.Add(ToggleDesc);
			LegacyDescs.Add(ValueDesc);
		}
		else
		{
			LegacyDescs.Add(ValueDesc);
			LegacyDescs.Add(ToggleDesc);
		}
		LegacyToggleNames.Add(InVariable, ToggleName);
	};

	AddLegacyDescs(IntVariable, "IntVariable", /*bToggleFirst=*/ false);
	AddLegacyDescs(StringVariable, "StringVariable", /*bToggleFirst=*/ true);
	AddLegacyDescs(RenamedVariable, "OldName", /*bToggleFirst=*/ false);
	AddLegacyDescs(DisabledVariable, "DisabledVariable", /*bToggleFirst=*/ false);
	AddLegacyDescs(PrefixedVariable, "bOverride_Samples", /*bToggleFirst=*/ false);
	AddLegacyDescs(ToggleNamedVariable, ToggleNamedVariableName, /*bToggleFirst=*/ false);

	FInstancedPropertyBag& Bag = *ValueProperty->ContainerPtrToValuePtr<FInstancedPropertyBag>(Container);
	Bag.Reset();
	Bag.MigrateToNewBagStruct(UPropertyBag::GetOrCreateFromDescs(LegacyDescs));
	TestTrue(TEXT("Legacy int value is set"), Bag.SetValueInt32("IntVariable", 5) == EPropertyBagResult::Success);
	TestTrue(TEXT("Legacy string value is set"), Bag.SetValueString("StringVariable", TEXT("Legacy")) == EPropertyBagResult::Success);
	TestTrue(TEXT("Legacy renamed value is set"), Bag.SetValueInt32("OldName", 9) == EPropertyBagResult::Success);
	TestTrue(TEXT("Legacy disabled value is set"), Bag.SetValueInt32("DisabledVariable", 4) == EPropertyBagResult::Success);
	TestTrue(TEXT("Legacy value of the variable named like a toggle is set"), Bag.SetValueInt32("bOverride_Samples", 6) == EPropertyBagResult::Success);
	TestTrue(TEXT("Legacy value of the variable named exactly like a toggle is set"), Bag.SetValueBool(ToggleNamedVariableName, true) == EPropertyBagResult::Success);
	for (const UMovieGraphVariable* EnabledVariable : { IntVariable, StringVariable, RenamedVariable, PrefixedVariable, ToggleNamedVariable })
	{
		TestTrue(TEXT("Legacy toggle is set"), Bag.SetValueBool(LegacyToggleNames.FindChecked(EnabledVariable), true) == EPropertyBagResult::Success);
	}

	const UPropertyBag* LegacyBagStruct = Container->GetPropertyBagStruct();
	Container->UpdateGraphVariableOverrides();

	TestTrue(TEXT("Updating rewrites the legacy layout"), Container->GetPropertyBagStruct() != LegacyBagStruct);
	TestCanonicalLayout(*this, TEXT("Migrated"), Container, TArray<const UMovieGraphVariable*>{ IntVariable, StringVariable, RenamedVariable, DisabledVariable, PrefixedVariable, ToggleNamedVariable });
	TestTrue(TEXT("Migrated assignments share a bag struct with a new job's"),
		Container->GetPropertyBagStruct() == CreateJob(Graph)->FindJobVariableAssignmentsForGraph(Graph)->GetPropertyBagStruct());

	FString StringValue;
	TestEqual(TEXT("Int value is kept"), GetInt32Value(Container, IntVariable), 5);
	TestTrue(TEXT("String value is kept"), Container->GetValueString(StringVariable, StringValue) && (StringValue == TEXT("Legacy")));
	TestEqual(TEXT("Value of the renamed variable is kept"), GetInt32Value(Container, RenamedVariable), 9);
	TestEqual(TEXT("Value of the disabled override is kept"), GetInt32Value(Container, DisabledVariable), 4);
	TestTrue(TEXT("Int override stays enabled"), GetEnableState(*this, Container, IntVariable));
	TestTrue(TEXT("String override (toggle ordered first) stays enabled"), GetEnableState(*this, Container, StringVariable));
	TestTrue(TEXT("Override of the renamed variable stays enabled"), GetEnableState(*this, Container, RenamedVariable));
	TestFalse(TEXT("Disabled override stays disabled"), GetEnableState(*this, Container, DisabledVariable));
	TestEqual(TEXT("Value of the variable named like a toggle is kept"), GetInt32Value(Container, PrefixedVariable), 6);
	TestTrue(TEXT("Override of the variable named like a toggle stays enabled"), GetEnableState(*this, Container, PrefixedVariable));
	bool bToggleNamedValue = false;
	TestTrue(TEXT("Value of the variable named exactly like a toggle is kept"), Container->GetValueBool(ToggleNamedVariable, bToggleNamedValue) && bToggleNamedValue);
	TestTrue(TEXT("Override of the variable named exactly like a toggle stays enabled"), GetEnableState(*this, Container, ToggleNamedVariable));

	// The migrated override applies during evaluation, and so does its migrated enable state
	auto EvaluateWiredVariable = [this, Graph, Job](const FString& InWhat) -> int32
	{
		FMovieGraphTraversalContext Context;
		Context.RootGraph = Graph;
		Context.Job = Job;
		FString FlattenError;
		const UMovieGraphEvaluatedConfig* EvaluatedConfig = Graph->CreateFlattenedGraph(Context, FlattenError);
		UMovieGraphValueContainer* EvaluatedValue = nullptr;
		int32 EvaluatedInt = INDEX_NONE;
		if (!EvaluatedConfig || !EvaluatedConfig->GetVariableValueByName(TEXT("RenamedVariable"), EvaluatedValue) || !EvaluatedValue || !EvaluatedValue->GetValueInt32(EvaluatedInt))
		{
			AddError(FString::Printf(TEXT("%s: unable to evaluate the variable (%s)"), *InWhat, *FlattenError));
		}
		return EvaluatedInt;
	};

	TestEqual(TEXT("Evaluation uses the migrated override"), EvaluateWiredVariable(TEXT("Enabled")), 9);
	Container->SetVariableAssignmentEnableState(RenamedVariable, false);
	TestEqual(TEXT("Evaluation ignores the migrated override once disabled"), EvaluateWiredVariable(TEXT("Disabled")), 0);
	Container->SetVariableAssignmentEnableState(RenamedVariable, true);

	// A second update is a no-op
	const UPropertyBag* MigratedBagStruct = Container->GetPropertyBagStruct();
	Container->UpdateGraphVariableOverrides();
	TestTrue(TEXT("A second update keeps the bag struct"), Container->GetPropertyBagStruct() == MigratedBagStruct);
	TestEqual(TEXT("A second update keeps the value"), GetInt32Value(Container, RenamedVariable), 9);

	return true;
}

/**
* 1) Display two jobs that use the same graph, with differing override values and enable states, through the job details customization
* 2) Verify the variable's row reports multiple values and its override toggle is not reported as enabled
* 3) Set the value and the override toggle through the rows and verify both jobs change; undo and verify both jobs are restored
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMultiJobVariableMultiObjectEditTest, "VirtualProduction.MovieGraph.MultiJobVariables.MultiObjectEditViaHandle", MultiJobVariableTestFlags);
bool FMultiJobVariableMultiObjectEditTest::RunTest(const FString& Parameters)
{
	using UE::MovieRenderPipelineEditor::Private::IsOverrideEnabledInAllBags;
	using UE::MovieRenderPipelineEditor::Private::SetOverrideEnabledInAllBags;

	SetupTest(this);

	if (!GEditor || !GEditor->Trans)
	{
		AddError(TEXT("The editor transaction system is not available."));
		return false;
	}

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("MultiJobVariableMultiObjectEditTest");
	UMovieGraphVariable* Variable = Graph ? AddTypedVariable(Graph, "SampleCount", EMovieGraphValueType::Int32) : nullptr;
	if (!Variable)
	{
		AddError(TEXT("Unable to create the graph or its variable."));
		return false;
	}

	UMoviePipelineExecutorJob* JobA = CreateJob(Graph);
	UMoviePipelineExecutorJob* JobB = CreateJob(Graph);
	UMovieJobVariableAssignmentContainer* ContainerA = JobA->FindJobVariableAssignmentsForGraph(Graph);
	UMovieJobVariableAssignmentContainer* ContainerB = JobB->FindJobVariableAssignmentsForGraph(Graph);
	if (!TestNotNull(TEXT("Job A has assignments"), ContainerA) || !TestNotNull(TEXT("Job B has assignments"), ContainerB))
	{
		return false;
	}

	ContainerA->SetValueInt32(Variable, 5);
	ContainerA->SetVariableAssignmentEnableState(Variable, true);
	ContainerB->SetValueInt32(Variable, 7);
	ContainerB->SetVariableAssignmentEnableState(Variable, false);

	const TSharedRef<IPropertyRowGenerator> Generator = MakeJobRowGenerator({ JobA, JobB });
	const FName VariableName(Variable->GetMemberName());
	const FName ToggleName = GetOverrideToggleName(Variable);

	// Values
	{
		const TSharedPtr<IPropertyHandle> ValueHandle = FindPropertyHandle(*Generator, VariableName);
		if (!TestTrue(TEXT("The variable has a row"), ValueHandle.IsValid()))
		{
			return false;
		}

		TArray<UObject*> OuterObjects;
		ValueHandle->GetOuterObjects(OuterObjects);
		TestEqual(TEXT("The variable row edits both jobs' assignments"), OuterObjects.Num(), 2);

		int32 DisplayedValue = 0;
		TestEqual(TEXT("Differing values are reported as multiple values"), ValueHandle->GetValue(DisplayedValue), FPropertyAccess::MultipleValues);

		// Only undo if the edit made a transaction, otherwise the undo would revert an unrelated one
		if (!TestEqual(TEXT("The value is set through the row"), ValueHandle->SetValue(9), FPropertyAccess::Success))
		{
			return false;
		}

		TestEqual(TEXT("Setting the value changes job A"), GetInt32Value(ContainerA, Variable), 9);
		TestEqual(TEXT("Setting the value changes job B"), GetInt32Value(ContainerB, Variable), 9);
		TestTrue(TEXT("Setting the value leaves job A's override enabled"), GetEnableState(*this, ContainerA, Variable));
		TestFalse(TEXT("Setting the value does not enable job B's override"), GetEnableState(*this, ContainerB, Variable));
	}

	TestTrue(TEXT("Undo succeeds"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo restores job A's value"), GetInt32Value(ContainerA, Variable), 5);
	TestEqual(TEXT("Undo restores job B's value"), GetInt32Value(ContainerB, Variable), 7);

	// Override toggle. The toggle shows the override as enabled only if it is enabled for every job, and sets it for every job.
	{
		const TSharedRef<IPropertyRowGenerator> ToggleGenerator = MakeJobRowGenerator({ JobA, JobB });
		const TSharedPtr<IPropertyHandle> BagHandle = FindBagHandle(FindPropertyHandle(*ToggleGenerator, VariableName));
		if (!TestTrue(TEXT("The variable row belongs to the assignments bag"), BagHandle.IsValid()))
		{
			return false;
		}

		TestFalse(TEXT("Mixed override states show as not enabled"), IsOverrideEnabledInAllBags(BagHandle, ToggleName));

		SetOverrideEnabledInAllBags(BagHandle, ToggleName, true);
		TestTrue(TEXT("Enabling the override enables it on job A"), GetEnableState(*this, ContainerA, Variable));
		if (!TestTrue(TEXT("Enabling the override enables it on job B"), GetEnableState(*this, ContainerB, Variable)))
		{
			return false;
		}
		TestTrue(TEXT("The override shows as enabled"), IsOverrideEnabledInAllBags(BagHandle, ToggleName));
	}

	TestTrue(TEXT("Undo succeeds"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo restores job A's enable state"), GetEnableState(*this, ContainerA, Variable));
	TestFalse(TEXT("Undo restores job B's enable state"), GetEnableState(*this, ContainerB, Variable));

	return true;
}

/**
* 1) Display two Basic mode jobs with differing settings through the job details customization
* 2) Verify a differing setting reports multiple values, and that setting it changes both jobs
* 3) Undo and verify both jobs are restored
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMultiJobBasicConfigEditTest, "VirtualProduction.MovieGraph.MultiJobVariables.BasicConfigMultiObjectEdit", MultiJobVariableTestFlags);
bool FMultiJobBasicConfigEditTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	if (!GEditor || !GEditor->Trans)
	{
		AddError(TEXT("The editor transaction system is not available."));
		return false;
	}

	UMoviePipelineExecutorJob* JobA = CreateJob(nullptr);
	UMoviePipelineExecutorJob* JobB = CreateJob(nullptr);
	JobA->SetConfigMode(EMoviePipelineConfigMode::Basic);
	JobB->SetConfigMode(EMoviePipelineConfigMode::Basic);
	UMoviePipelineBasicConfig* ConfigA = JobA->GetBasicConfig();
	UMoviePipelineBasicConfig* ConfigB = JobB->GetBasicConfig();
	if (!TestNotNull(TEXT("Job A has a Basic config"), ConfigA) || !TestNotNull(TEXT("Job B has a Basic config"), ConfigB))
	{
		return false;
	}

	TestTrue(TEXT("Basic configs are created transactional, so edits to them can be undone"), ConfigA->HasAnyFlags(RF_Transactional));

	ConfigA->NumWarmUpFrames = 3;
	ConfigB->NumWarmUpFrames = 8;

	const TSharedRef<IPropertyRowGenerator> Generator = MakeJobRowGenerator({ JobA, JobB });
	const TSharedPtr<IPropertyHandle> WarmUpHandle = FindPropertyHandle(*Generator, GET_MEMBER_NAME_CHECKED(UMoviePipelineBasicConfig, NumWarmUpFrames));
	if (!TestTrue(TEXT("The Basic setting has a row"), WarmUpHandle.IsValid()))
	{
		return false;
	}

	TArray<UObject*> OuterObjects;
	WarmUpHandle->GetOuterObjects(OuterObjects);
	TestEqual(TEXT("The Basic setting row edits both jobs' configs"), OuterObjects.Num(), 2);

	int32 DisplayedValue = 0;
	TestEqual(TEXT("Differing values are reported as multiple values"), WarmUpHandle->GetValue(DisplayedValue), FPropertyAccess::MultipleValues);
	if (!TestEqual(TEXT("The value is set through the row"), WarmUpHandle->SetValue(12), FPropertyAccess::Success))
	{
		return false;
	}

	TestEqual(TEXT("Setting the value changes job A"), ConfigA->NumWarmUpFrames, 12);
	TestEqual(TEXT("Setting the value changes job B"), ConfigB->NumWarmUpFrames, 12);

	TestTrue(TEXT("Undo succeeds"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo restores job A"), ConfigA->NumWarmUpFrames, 3);
	TestEqual(TEXT("Undo restores job B"), ConfigB->NumWarmUpFrames, 8);

	return true;
}

/**
* 1) Display two jobs which use different graphs that share a subgraph through the job details customization
* 2) Verify only the subgraph's variables get a row, and that it edits both jobs
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMultiJobVariableSharedGraphsOnlyTest, "VirtualProduction.MovieGraph.MultiJobVariables.SharedGraphsOnly", MultiJobVariableTestFlags);
bool FMultiJobVariableSharedGraphsOnlyTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	UMovieGraphConfig* Subgraph = CreateNewMovieGraphConfig("MultiJobVariableSharedGraphsOnlyTest_Subgraph");
	UMovieGraphConfig* ParentGraphA = CreateNewMovieGraphConfig("MultiJobVariableSharedGraphsOnlyTest_ParentA");
	UMovieGraphConfig* ParentGraphB = CreateNewMovieGraphConfig("MultiJobVariableSharedGraphsOnlyTest_ParentB");
	if (!Subgraph || !ParentGraphA || !ParentGraphB
		|| !AddTypedVariable(Subgraph, "SubgraphVariable", EMovieGraphValueType::Int32)
		|| !AddTypedVariable(ParentGraphA, "ParentVariableA", EMovieGraphValueType::Int32)
		|| !AddTypedVariable(ParentGraphB, "ParentVariableB", EMovieGraphValueType::Int32))
	{
		AddError(TEXT("Unable to create the graphs or their variables."));
		return false;
	}

	AddSubgraph(ParentGraphA, Subgraph);
	AddSubgraph(ParentGraphB, Subgraph);

	const TSharedRef<IPropertyRowGenerator> Generator = MakeJobRowGenerator({ CreateJob(ParentGraphA), CreateJob(ParentGraphB) });

	const TSharedPtr<IPropertyHandle> SubgraphHandle = FindPropertyHandle(*Generator, "SubgraphVariable");
	if (TestTrue(TEXT("The shared subgraph's variable has a row"), SubgraphHandle.IsValid()))
	{
		TArray<UObject*> OuterObjects;
		SubgraphHandle->GetOuterObjects(OuterObjects);
		TestEqual(TEXT("The subgraph variable row edits both jobs' assignments"), OuterObjects.Num(), 2);
	}

	TestFalse(TEXT("The first job's own graph variable has no row"), FindPropertyHandle(*Generator, "ParentVariableA").IsValid());
	TestFalse(TEXT("The second job's own graph variable has no row"), FindPropertyHandle(*Generator, "ParentVariableB").IsValid());

	return true;
}

/**
* 1) Give a job's shot an override of the job graph's variable, then change the job's graph in a transaction
* 2) Undo and verify the shot's override of the original graph is restored, and the shot's override of the new graph is gone
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMultiJobVariableGraphChangeUndoTest, "VirtualProduction.MovieGraph.MultiJobVariables.GraphChangeUndoRestoresShotOverrides", MultiJobVariableTestFlags);
bool FMultiJobVariableGraphChangeUndoTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	if (!GEditor || !GEditor->Trans)
	{
		AddError(TEXT("The editor transaction system is not available."));
		return false;
	}

	UMovieGraphConfig* GraphA = CreateNewMovieGraphConfig("MultiJobVariableGraphChangeUndoTest_A");
	UMovieGraphConfig* GraphB = CreateNewMovieGraphConfig("MultiJobVariableGraphChangeUndoTest_B");
	UMovieGraphVariable* VariableA = GraphA ? AddTypedVariable(GraphA, "VariableA", EMovieGraphValueType::Int32) : nullptr;
	UMovieGraphVariable* VariableB = GraphB ? AddTypedVariable(GraphB, "VariableB", EMovieGraphValueType::Int32) : nullptr;
	if (!VariableA || !VariableB)
	{
		AddError(TEXT("Unable to create the graphs or their variables."));
		return false;
	}

	UMoviePipelineExecutorJob* Job = CreateJob(nullptr);
	UMoviePipelineExecutorShot* Shot = AddShot(Job);
	Job->SetGraphPreset(GraphA);

	constexpr bool bIsForPrimaryOverrides = true;
	UMovieJobVariableAssignmentContainer* ShotContainerA = Shot->FindJobVariableAssignmentsForGraph(GraphA, bIsForPrimaryOverrides);
	if (!TestNotNull(TEXT("The shot has overrides of the job's graph"), ShotContainerA))
	{
		return false;
	}

	ShotContainerA->SetValueInt32(VariableA, 5);
	ShotContainerA->SetVariableAssignmentEnableState(VariableA, true);

	{
		const FScopedTransaction Transaction(INVTEXT("Set Graph Preset"));
		Job->SetGraphPreset(GraphB);
	}

	TestNull(TEXT("Changing the graph removes the shot's overrides of the previous graph"), Shot->FindJobVariableAssignmentsForGraph(GraphA, bIsForPrimaryOverrides));
	TestNotNull(TEXT("Changing the graph adds shot overrides of the new graph"), Shot->FindJobVariableAssignmentsForGraph(GraphB, bIsForPrimaryOverrides));

	if (!TestTrue(TEXT("Undo succeeds"), GEditor->UndoTransaction()))
	{
		return false;
	}

	TestTrue(TEXT("Undo restores the job's graph"), Job->GetGraphPreset() == GraphA);
	TestTrue(TEXT("Undo restores the shot's overrides of the previous graph"), Shot->FindJobVariableAssignmentsForGraph(GraphA, bIsForPrimaryOverrides) == ShotContainerA);
	TestNull(TEXT("Undo removes the shot overrides of the new graph"), Shot->FindJobVariableAssignmentsForGraph(GraphB, bIsForPrimaryOverrides));
	TestEqual(TEXT("Undo keeps the shot's override value"), GetInt32Value(ShotContainerA, VariableA), 5);
	TestTrue(TEXT("Undo keeps the shot's override enabled"), GetEnableState(*this, ShotContainerA, VariableA));

	return true;
}

/**
* 1) Put a job in a queue, give its graph a subgraph, and mark the queue clean
* 2) Refresh the job's assignments outside of a transaction, which creates the subgraph's assignments
* 3) Verify the queue is still clean
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMultiJobVariableRefreshKeepsQueueCleanTest, "VirtualProduction.MovieGraph.MultiJobVariables.RefreshKeepsQueueClean", MultiJobVariableTestFlags);
bool FMultiJobVariableRefreshKeepsQueueCleanTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("MultiJobVariableRefreshKeepsQueueCleanTest");
	UMovieGraphConfig* Subgraph = CreateNewMovieGraphConfig("MultiJobVariableRefreshKeepsQueueCleanTest_Subgraph");
	if (!Graph || !Subgraph || !AddTypedVariable(Subgraph, "SubgraphVariable", EMovieGraphValueType::Int32))
	{
		AddError(TEXT("Unable to create the graphs or their variables."));
		return false;
	}

	UMoviePipelineQueue* Queue = NewObject<UMoviePipelineQueue>(GetTransientPackage());
	UMoviePipelineExecutorJob* Job = Queue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
	Job->SetGraphPreset(Graph);
	AddSubgraph(Graph, Subgraph);
	Queue->SetIsDirty(false);

	Job->GetGraphVariableAssignments();

	TestNotNull(TEXT("Refreshing creates the subgraph's assignments"), Job->FindJobVariableAssignmentsForGraph(Subgraph));
	TestFalse(TEXT("Refreshing outside of a transaction leaves the queue clean"), Queue->IsDirty());

	return true;
}

/**
* 1) Assign a preset with non-transactional settings to a job, and verify the job's config and copied settings are transactional
* 2) Assign another preset whose settings (and an operator instanced in one of them) have the same names but different values, in a
*    transaction
* 3) Undo and verify the job's preset and its setting's value are restored; redo and verify the second preset's value is back
*/
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMultiJobPresetChangeUndoTest, "VirtualProduction.MovieGraph.MultiJobVariables.PresetChangeUndo", MultiJobVariableTestFlags);
bool FMultiJobPresetChangeUndoTest::RunTest(const FString& Parameters)
{
	SetupTest(this);

	if (!GEditor || !GEditor->Trans)
	{
		AddError(TEXT("The editor transaction system is not available."));
		return false;
	}

	// Both presets' settings (and the operator instanced in one of them) get the same names, so the second preset's are duplicated over the
	// first one's in the job's config
	const FName RemapOperatorName("RemapOperator");
	auto MakePreset = [RemapOperatorName](const int32 InValue) -> UMoviePipelinePrimaryConfig*
	{
		UMoviePipelinePrimaryConfig* Preset = NewObject<UMoviePipelinePrimaryConfig>(GetTransientPackage(), NAME_None, RF_Transactional);
		if (UMoviePipelineAntiAliasingSetting* AntiAliasingSetting = Cast<UMoviePipelineAntiAliasingSetting>(Preset->FindOrAddSettingByClass(UMoviePipelineAntiAliasingSetting::StaticClass())))
		{
			AntiAliasingSetting->TemporalSampleCount = InValue;
		}

		constexpr bool bIncludeDisabledSettings = false;
		constexpr bool bExactMatch = true;
		if (UMoviePipelineDeferredPassBase* DeferredSetting = Cast<UMoviePipelineDeferredPassBase>(Preset->FindOrAddSettingByClass(UMoviePipelineDeferredPassBase::StaticClass(), bIncludeDisabledSettings, bExactMatch)))
		{
			UMovieGraphImageOperator_Remap* RemapOperator = NewObject<UMovieGraphImageOperator_Remap>(DeferredSetting, RemapOperatorName);
			RemapOperator->RangeMin = static_cast<float>(InValue);
			FMoviePipelinePostProcessPass& Pass = DeferredSetting->AdditionalPostProcessMaterials.AddDefaulted_GetRef();
			Pass.Operators.Add(RemapOperator);
		}

		return Preset;
	};

	auto GetTemporalSampleCount = [](const UMoviePipelineExecutorJob* InJob) -> int32
	{
		const UMoviePipelineAntiAliasingSetting* AntiAliasingSetting = InJob->GetConfiguration()->FindSetting<UMoviePipelineAntiAliasingSetting>();
		return AntiAliasingSetting ? AntiAliasingSetting->TemporalSampleCount : INDEX_NONE;
	};

	auto GetRemapRangeMin = [RemapOperatorName](const UMoviePipelineExecutorJob* InJob) -> float
	{
		const UMoviePipelineDeferredPassBase* DeferredSetting = Cast<UMoviePipelineDeferredPassBase>(InJob->GetConfiguration()->FindSettingByClass(UMoviePipelineDeferredPassBase::StaticClass(), false, true));
		if (DeferredSetting)
		{
			for (const FMoviePipelinePostProcessPass& Pass : DeferredSetting->AdditionalPostProcessMaterials)
			{
				for (const UMovieGraphImageOperator* Operator : Pass.Operators)
				{
					if (const UMovieGraphImageOperator_Remap* RemapOperator = Cast<UMovieGraphImageOperator_Remap>(Operator); RemapOperator && (RemapOperator->GetFName() == RemapOperatorName))
					{
						return RemapOperator->RangeMin;
					}
				}
			}
		}
		return -1.f;
	};

	UMoviePipelinePrimaryConfig* PresetA = MakePreset(3);
	UMoviePipelinePrimaryConfig* PresetB = MakePreset(9);
	TArray<UObject*> PresetAObjects;
	GetObjectsWithOuter(PresetA, PresetAObjects, EGetObjectsFlags::IncludeNestedObjects);
	for (UObject* PresetAObject : PresetAObjects)
	{
		PresetAObject->ClearFlags(RF_Transactional);
	}

	// Assigned outside of a transaction (as the default preset is), from a preset whose settings aren't transactional
	UMoviePipelineExecutorJob* Job = CreateJob(nullptr);
	Job->SetPresetOrigin(PresetA);
	if (!TestEqual(TEXT("The job uses the first preset's setting"), GetTemporalSampleCount(Job), 3) || !TestEqual(TEXT("The job uses the first preset's operator"), GetRemapRangeMin(Job), 3.f))
	{
		return false;
	}

	TestTrue(TEXT("The job's config is transactional"), Job->GetConfiguration()->HasAnyFlags(RF_Transactional));
	TArray<UObject*> CopiedObjects;
	GetObjectsWithOuter(Job->GetConfiguration(), CopiedObjects, EGetObjectsFlags::IncludeNestedObjects);
	for (const UObject* CopiedObject : CopiedObjects)
	{
		TestTrue(FString::Printf(TEXT("Copied object '%s' is transactional"), *CopiedObject->GetPathName()), CopiedObject->HasAnyFlags(RF_Transactional));
	}

	const UMoviePipelineConfigBase* ConfigOriginBefore = Job->GetConfiguration()->GetConfigOrigin();
	{
		const FScopedTransaction Transaction(INVTEXT("Set Preset"));
		Job->Modify();
		Job->SetPresetOrigin(PresetB);
	}

	if (!TestEqual(TEXT("The job uses the second preset's setting"), GetTemporalSampleCount(Job), 9) || !TestTrue(TEXT("Undo succeeds"), GEditor->UndoTransaction()))
	{
		return false;
	}

	TestTrue(TEXT("Undo restores the job's preset"), Job->GetPresetOrigin() == PresetA);
	TestEqual(TEXT("Undo restores the first preset's setting"), GetTemporalSampleCount(Job), 3);
	TestEqual(TEXT("Undo restores the first preset's operator, nested in a setting"), GetRemapRangeMin(Job), 3.f);
	TestTrue(TEXT("Undo restores the config's origin"), Job->GetConfiguration()->GetConfigOrigin() == ConfigOriginBefore);

	if (TestTrue(TEXT("Redo succeeds"), GEditor->RedoTransaction()))
	{
		TestTrue(TEXT("Redo restores the second preset"), Job->GetPresetOrigin() == PresetB);
		TestEqual(TEXT("Redo restores the second preset's setting"), GetTemporalSampleCount(Job), 9);
		TestEqual(TEXT("Redo restores the second preset's operator"), GetRemapRangeMin(Job), 9.f);
	}

	return true;
}
}

#endif // WITH_DEV_AUTOMATION_TESTS
