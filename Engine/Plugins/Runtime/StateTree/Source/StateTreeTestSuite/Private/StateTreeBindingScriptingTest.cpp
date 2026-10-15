// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeTest.h"
#include "StateTreeTestBase.h"
#include "StateTreeTestTypes.h"

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Misc/ScopeExit.h"
#include "PropertyBindingDataView.h"
#include "PropertyBindingPath.h"
#include "PropertyBindingTypes.h"
#include "ScopedTransaction.h"
#include "StateTreeDelegate.h"
#include "StateTreeEditorData.h"
#include "StateTreeEditorResult.h"
#include "StateTreeEditorTypes.h"
#include "StateTreeState.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::StateTree::Tests
{

struct FStateTreeTest_BindingScripting_QueriesAndEdits : FStateTreeTestBase
{
	virtual bool InstantTest() override
	{
		UStateTree& StateTree = NewStateTree();
		UStateTreeEditorData* Original = Cast<UStateTreeEditorData>(StateTree.EditorData);
		AITEST_NOT_NULL(TEXT("The tree has editor data"), Original);
		UStateTreeTest_BindingEditorData& EditorData = *NewObject<UStateTreeTest_BindingEditorData>(&StateTree);
		EditorData.Schema = Original->Schema;
		StateTree.EditorData = &EditorData;
		AITEST_TRUE(TEXT("An empty tree has no bindings"), EditorData.GetBindings().IsEmpty());
		AITEST_TRUE(TEXT("An unknown owner has no properties"), EditorData.GetBindableProperties(FGuid::NewGuid()).IsEmpty());
		UStateTreeState& Root = EditorData.AddSubTree(FName("Root"));
		const FGuid SourceID = Root.AddTask<FTestTask_PrintValue>(FName("Source")).ID;
		const FGuid TargetID = Root.AddTask<FTestTask_PrintValue>(FName("Target")).ID;
		const FGuid LaterID = Root.AddTask<FTestTask_PrintValue>(FName("Later")).ID;
		UStateTreeState& Other = EditorData.AddSubTree(FName("Other"));
		const TArray<FStateTreeBindingEndpoint> Properties = EditorData.GetBindableProperties(SourceID);
		AITEST_TRUE(TEXT("Property addresses expose internal names and owner IDs"), Properties.ContainsByPredicate([SourceID](const FStateTreeBindingEndpoint& Endpoint)
		{
			return Endpoint.OwnerID == SourceID && Endpoint.Path == TEXT("Value");
		}));
		const TArray<FStateTreeBindingEndpoint> Targets = EditorData.GetBindableProperties(TargetID);
		const FStateTreeBindingEndpoint* Target = Targets.FindByPredicate([](const FStateTreeBindingEndpoint& Endpoint)
		{
			return Endpoint.Path == TEXT("Value");
		});
		AITEST_NOT_NULL(TEXT("The target property is discovered"), Target);
		AITEST_TRUE(TEXT("The typed target retains its owner"), Target->BindingPath.GetStructID() == TargetID);
		const TArray<FStateTreeBindingEndpoint> Options = EditorData.GetBindingOptions(Target->BindingPath, false, {});
		AITEST_TRUE(TEXT("Compatible sources are offered"), Options.ContainsByPredicate([SourceID](const FStateTreeBindingEndpoint& Endpoint)
		{
			return Endpoint.OwnerID == SourceID && Endpoint.Path == TEXT("Value");
		}));
		const FStateTreeBindingEndpoint* Source = Options.FindByPredicate([SourceID](const FStateTreeBindingEndpoint& Endpoint)
		{
			return Endpoint.OwnerID == SourceID && Endpoint.Path == TEXT("Value");
		});
		AITEST_NOT_NULL(TEXT("The source property is discovered"), Source);
		const TArray<FStateTreeBindingEndpoint> Exact = EditorData.GetBindingOptions(Target->BindingPath, true, 1);
		AITEST_TRUE(TEXT("Exact filtering removes numeric promotions"), !Exact.IsEmpty() && Exact.Num() < Options.Num());
		for (const FStateTreeBindingEndpoint& Endpoint : Exact)
		{
			AITEST_TRUE(TEXT("Only exact matches remain"), Endpoint.Compatibility == EPropertyCompatibility::Compatible);
			AITEST_FALSE(TEXT("Depth one excludes nested fields"), Endpoint.Path.Contains(TEXT(".")));
		}

		AITEST_TRUE(TEXT("The discovered binding validates"), EditorData.CanBind(Target->BindingPath, Source->BindingPath, {}).bSuccess);
		AITEST_EQUAL(TEXT("Queries do not mutate"), EditorData.BindingChangeCount, 0);
		AITEST_TRUE(TEXT("The discovered binding is set"), EditorData.SetBinding(Target->BindingPath, Source->BindingPath, {}).bSuccess);
		AITEST_EQUAL(TEXT("The shared edit notifies once"), EditorData.BindingChangeCount, 1);
		AITEST_TRUE(TEXT("Reapplying succeeds"), EditorData.SetBinding(Target->BindingPath, Source->BindingPath, {}).bSuccess);
		AITEST_EQUAL(TEXT("Reapplying does not notify again"), EditorData.BindingChangeCount, 1);
		const FStateTreeEditorResult Refusal = EditorData.SetBinding(Target->BindingPath, FPropertyBindingPath(LaterID, FName("Value")), {});
		AITEST_FALSE(TEXT("A later task is not accessible"), Refusal.bSuccess);
		AITEST_FALSE(TEXT("A refusal explains why"), Refusal.Messages.IsEmpty());
		AITEST_EQUAL(TEXT("Refusal does not notify"), EditorData.BindingChangeCount, 1);
		bool bFound = false;
		const FStateTreeBindingInfo Binding = EditorData.GetBinding(Target->BindingPath, bFound);
		AITEST_TRUE(TEXT("The original binding survives refusal"), bFound && Binding.Source.OwnerID == SourceID && Binding.Source.Path == TEXT("Value"));
		AITEST_FALSE(TEXT("A value binding has no completion condition"), Binding.CompletionCondition.IsSet());
		AITEST_TRUE(TEXT("Readback retains both typed addresses"), Binding.Source.BindingPath == Source->BindingPath && Binding.Target.BindingPath == Target->BindingPath);
		AITEST_EQUAL(TEXT("The target state lists its binding"), EditorData.GetBindings(&Root).Num(), 1);
		AITEST_TRUE(TEXT("Another state does not list that binding"), EditorData.GetBindings(&Other).IsEmpty());
		AITEST_TRUE(TEXT("The readback address can clear the binding"), EditorData.ClearBinding(Binding.Target.BindingPath).bSuccess);
		AITEST_EQUAL(TEXT("Removal notifies once"), EditorData.BindingChangeCount, 2);
		AITEST_TRUE(TEXT("No bindings remain"), EditorData.GetBindings().IsEmpty());
		AITEST_FALSE(TEXT("Removing an absent binding reports failure"), EditorData.ClearBinding(Target->BindingPath).bSuccess);
		return true;
	}
};
IMPLEMENT_STATE_TREE_INSTANT_TEST(FStateTreeTest_BindingScripting_QueriesAndEdits, "System.StateTree.BindingScripting.QueriesAndEdits");

struct FStateTreeTest_BindingScripting_InvalidAddresses : FStateTreeTestBase
{
	virtual bool InstantTest() override
	{
		UStateTree& StateTree = NewStateTree();
		UStateTreeEditorData* EditorData = Cast<UStateTreeEditorData>(StateTree.EditorData);
		AITEST_NOT_NULL(TEXT("The tree has editor data"), EditorData);
		UStateTreeState& Root = EditorData->AddSubTree(FName("Root"));
		const FGuid SourceID = Root.AddTask<FTestTask_PrintValue>(FName("Source")).ID;
		const FGuid TargetID = Root.AddTask<FTestTask_PrintValue>(FName("Target")).ID;
		const FPropertyBindingPath Source(SourceID, FName("Value"));
		const FPropertyBindingPath Target(TargetID, FName("Value"));
		AITEST_TRUE(TEXT("A binding exists before invalid requests"), EditorData->SetBinding(Target, Source, {}).bSuccess);
		for (const FString& Path : {FString(TEXT("Value.")), FString(TEXT("ArrayValue[-1]")), FString(TEXT("Missing"))})
		{
			FPropertyBindingPath InvalidPath = Target;
			const FStateTreeEditorResult InvalidAddress = EditorData->ResolveBindingPath(TargetID, Path, InvalidPath);
			AITEST_FALSE(TEXT("Invalid construction is refused"), InvalidAddress.bSuccess);
			AITEST_FALSE(TEXT("Invalid construction has diagnostics"), InvalidAddress.Messages.IsEmpty());
			AITEST_FALSE(TEXT("Failure clears the owner identity"), InvalidPath.GetStructID().IsValid());
			AITEST_FALSE(TEXT("An invalid source is refused"), EditorData->SetBinding(Target, InvalidPath, {}).bSuccess);
			AITEST_FALSE(TEXT("An invalid target is refused"), EditorData->CanBind(InvalidPath, Source, {}).bSuccess);
			AITEST_FALSE(TEXT("An invalid path cannot remove bindings"), EditorData->ClearBinding(InvalidPath).bSuccess);
			AITEST_TRUE(TEXT("An invalid target offers no options"), EditorData->GetBindingOptions(InvalidPath, false, {}).IsEmpty());
			bool bFound = true;
			EditorData->GetBinding(InvalidPath, bFound);
			AITEST_FALSE(TEXT("Invalid lookup resets the found flag"), bFound);
			AITEST_EQUAL(TEXT("Malformed removal preserves the original binding"), EditorData->GetBindings().Num(), 1);
		}

		AITEST_FALSE(TEXT("An unset owner is refused"), EditorData->SetBinding(FPropertyBindingPath(), Source, {}).bSuccess);
		AITEST_FALSE(TEXT("An unknown owner is refused"), EditorData->SetBinding(FPropertyBindingPath(FGuid::NewGuid(), FName("Value")), Source, {}).bSuccess);
		AITEST_FALSE(TEXT("An unresolved source is refused"), EditorData->SetBinding(Target, FPropertyBindingPath(SourceID, FName("Missing")), {}).bSuccess);
		bool bFound = true;
		EditorData->GetBinding(FPropertyBindingPath(TargetID, FName("OutputValue")), bFound);
		AITEST_FALSE(TEXT("An unbound lookup resets the found flag"), bFound);
		const FPropertyBindingPath StaleTarget(TargetID, FName("RemovedProperty"));
		EditorData->AddPropertyBinding(FPropertyBindingPath(SourceID, FName("Value")), StaleTarget);
		const FStateTreeBindingInfo StaleBinding = EditorData->GetBinding(StaleTarget, bFound);
		AITEST_TRUE(TEXT("A stale binding is readable"), bFound);
		AITEST_TRUE(TEXT("Its returned address remains removable"), EditorData->ClearBinding(StaleBinding.Target.BindingPath).bSuccess);
		AITEST_EQUAL(TEXT("Stale removal preserves unrelated bindings"), EditorData->GetBindings().Num(), 1);
		return true;
	}
};
IMPLEMENT_STATE_TREE_INSTANT_TEST(FStateTreeTest_BindingScripting_InvalidAddresses, "System.StateTree.BindingScripting.InvalidAddresses");

struct FStateTreeTest_BindingScripting_InstancePaths : FStateTreeTestBase
{
	virtual bool InstantTest() override
	{
		UStateTree& StateTree = NewStateTree();
		UStateTreeEditorData* EditorData = Cast<UStateTreeEditorData>(StateTree.EditorData);
		AITEST_NOT_NULL(TEXT("The tree has editor data"), EditorData);
		UStateTreeState& Root = EditorData->AddSubTree(FName("Root"));
		UStateTreeTest_PropertyObject* Object = NewObject<UStateTreeTest_PropertyObject>(&StateTree);
		Object->InstancedObject = NewObject<UStateTreeTest_PropertyObjectInstancedWithB>(Object);
		Object->InstancedStruct.InitializeAs<FStateTreeTest_PropertyStruct>();
		Object->ArrayOfInts = {11, 22};
		Root.Parameters.Parameters.AddProperty(FName("Object"), EPropertyBagPropertyType::Object, Object->GetClass());
		AITEST_TRUE(TEXT("The parameter holds the object"), Root.Parameters.Parameters.SetValueObject(FName("Object"), Object) == EPropertyBagResult::Success);
		const FGuid TargetID = Root.AddTask<FTestTask_PrintValue>(FName("Target")).ID;
		struct FPathCase
		{
			FString Path;
			const UStruct* ExpectedInstanceType;
		};

		const FPathCase PathCases[] =
		{
			{TEXT("Object.InstancedObject.B"), UStateTreeTest_PropertyObjectInstancedWithB::StaticClass()},
			{TEXT("Object.InstancedStruct.A"), FStateTreeTest_PropertyStruct::StaticStruct()},
			{TEXT("Object.ArrayOfInts[1]"), nullptr},
		};

		for (const FPathCase& PathCase : PathCases)
		{
			FPropertyBindingPath Source;
			AITEST_TRUE(*PathCase.Path, EditorData->ResolveBindingPath(Root.Parameters.ID, PathCase.Path, Source).bSuccess);
			const FPropertyBindingPath Target(TargetID, FName("Value"));
			AITEST_TRUE(TEXT("The resolved typed path can be bound"), EditorData->SetBinding(Target, Source, {}).bSuccess);
			bool bFound = false;
			const FStateTreeBindingInfo Binding = EditorData->GetBinding(Target, bFound);
			AITEST_TRUE(TEXT("The binding is readable"), bFound);
			AITEST_EQUAL(TEXT("The script path round-trips"), Binding.Source.Path, PathCase.Path);
			AITEST_TRUE(TEXT("The stored path retains its resolved instance type"), Binding.Binding.GetSourcePath().GetSegments()[1].GetInstanceStruct() == PathCase.ExpectedInstanceType);
			AITEST_TRUE(TEXT("A returned typed address can be reused"), EditorData->CanBind(Target, Binding.Source.BindingPath, {}).bSuccess);
			TArray<FPropertyBindingPathIndirection> Indirections;
			FPropertyBindingDataView SourceData;
			AITEST_TRUE(TEXT("The stored source has data"), EditorData->GetBindingDataViewByID(Binding.Source.OwnerID, SourceData));
			AITEST_TRUE(TEXT("The stored path resolves with its instance metadata"), Binding.Binding.GetSourcePath().ResolveIndirectionsWithValue(SourceData, Indirections));
		}

		return true;
	}
};
IMPLEMENT_STATE_TREE_INSTANT_TEST(FStateTreeTest_BindingScripting_InstancePaths, "System.StateTree.BindingScripting.InstancePaths");

struct FStateTreeTest_BindingScripting_OutputDirection : FStateTreeTestBase
{
	virtual bool InstantTest() override
	{
		UStateTree& StateTree = NewStateTree();
		UStateTreeEditorData* EditorData = Cast<UStateTreeEditorData>(StateTree.EditorData);
		AITEST_NOT_NULL(TEXT("The tree has editor data"), EditorData);
		UStateTreeState& Root = EditorData->AddSubTree(FName("Root"));
		Root.Parameters.Parameters.AddProperty(FName("Result"), EPropertyBagPropertyType::Int32);
		const FGuid SourceID = Root.AddTask<FTestTask_PrintValue>(FName("Source")).ID;
		const FGuid TargetID = Root.AddTask<FTestTask_PrintValue>(FName("Target")).ID;
		const FPropertyBindingPath Target(TargetID, FName("OutputValue"));
		const FPropertyBindingPath Parameter(Root.Parameters.ID, FName("Result"));
		AITEST_TRUE(TEXT("An output can write to a parameter"), EditorData->CanBind(Target, Parameter, {}).bSuccess);
		AITEST_TRUE(TEXT("The output binding is set"), EditorData->SetBinding(Target, Parameter, {}).bSuccess);
		bool bFound = false;
		const FStateTreeBindingInfo Binding = EditorData->GetBinding(Target, bFound);
		AITEST_TRUE(TEXT("Output direction is inferred"), bFound && Binding.Binding.IsOutputBinding());
		AITEST_TRUE(TEXT("The source address identifies the copy destination"), Binding.Source.OwnerID == Root.Parameters.ID && Binding.Source.Path == TEXT("Result"));
		AITEST_FALSE(TEXT("An output cannot write to a task"), EditorData->SetBinding(Target, FPropertyBindingPath(SourceID, FName("Value")), {}).bSuccess);
		return true;
	}
};
IMPLEMENT_STATE_TREE_INSTANT_TEST(FStateTreeTest_BindingScripting_OutputDirection, "System.StateTree.BindingScripting.OutputDirection");

struct FStateTreeTest_BindingScripting_FunctionLifecycle : FStateTreeTestBase
{
	virtual bool InstantTest() override
	{
		UStateTree& StateTree = NewStateTree();
		UStateTreeEditorData* Original = Cast<UStateTreeEditorData>(StateTree.EditorData);
		AITEST_NOT_NULL(TEXT("The tree has editor data"), Original);
		UStateTreeTest_BindingEditorData* EditorData = NewObject<UStateTreeTest_BindingEditorData>(&StateTree);
		EditorData->Schema = Original->Schema;
		StateTree.EditorData = EditorData;
		UStateTreeState& Root = EditorData->AddSubTree(FName("Root"));
		const FGuid TargetID = Root.AddTask<FTestTask_PrintValue>(FName("Target")).ID;
		const FPropertyBindingPath Target(TargetID, FName("Value"));
		const TArray<FStateTreeBindingEndpoint> Options = EditorData->GetBindingOptions(Target, false, {});
		const FStateTreeBindingEndpoint* Function = Options.FindByPredicate([](const FStateTreeBindingEndpoint& Endpoint)
		{
			return Endpoint.Owner.Struct == FStateTreeTest_MultipleOutputFunctionInstanceData::StaticStruct() && Endpoint.Path == TEXT("Result");
		});
		AITEST_NOT_NULL(TEXT("A test-owned function template is offered"), Function);
		AITEST_TRUE(TEXT("The function template can be bound"), EditorData->SetBinding(Target, Function->BindingPath, {}).bSuccess);
		bool bFound = false;
		const FStateTreeBindingInfo Binding = EditorData->GetBinding(Target, bFound);
		AITEST_TRUE(TEXT("The binding owns a new function instance"), bFound && Binding.Binding.GetPropertyFunctionNode().IsValid() && Binding.Source.OwnerID != Function->OwnerID);
		AITEST_TRUE(TEXT("Its script address can be reapplied"), EditorData->SetBinding(Target, Binding.Source.BindingPath, {}).bSuccess);
		const FStateTreeBindingInfo Reapplied = EditorData->GetBinding(Target, bFound);
		AITEST_TRUE(TEXT("Reapplication preserves instance identity"), bFound && Reapplied.Source.OwnerID == Binding.Source.OwnerID);
		AITEST_TRUE(TEXT("Clearing removes the binding"), EditorData->ClearBinding(Binding.Target.BindingPath).bSuccess);
		FPropertyBindingDataView DataView;
		AITEST_FALSE(TEXT("Clearing removes its function instance"), EditorData->GetBindingDataViewByID(Binding.Source.OwnerID, DataView));
		AITEST_FALSE(TEXT("A cleared instance cannot be rebound"), EditorData->SetBinding(Target, Binding.Source.BindingPath, {}).bSuccess);
		return true;
	}
};
IMPLEMENT_STATE_TREE_INSTANT_TEST(FStateTreeTest_BindingScripting_FunctionLifecycle, "System.StateTree.BindingScripting.FunctionLifecycle");

struct FStateTreeTest_BindingScripting_CompletionCondition : FStateTreeTestBase
{
	virtual bool InstantTest() override
	{
		UStateTree& StateTree = NewStateTree();
		UStateTreeEditorData* EditorData = Cast<UStateTreeEditorData>(StateTree.EditorData);
		AITEST_NOT_NULL(TEXT("The tree has editor data"), EditorData);
		UStateTreeState& Root = EditorData->AddSubTree(FName("Root"));
		const FGuid SourceID = Root.AddTask<FTestTask_PrintValue>(FName("Source")).GetNodeID();
		const FGuid TargetID = Root.AddTask<FTestTask_ListenDelegate>(FName("Listener")).ID;
		const FPropertyBindingPath Target(TargetID, FName("Listener"));
		const TArray<FStateTreeBindingEndpoint> Options = EditorData->GetBindingOptions(Target, false, {});
		const FStateTreeBindingEndpoint* Source = Options.FindByPredicate([SourceID](const FStateTreeBindingEndpoint& Endpoint)
		{
			return Endpoint.OwnerID == SourceID && Endpoint.Path.IsEmpty();
		});
		AITEST_NOT_NULL(TEXT("A whole-task completion source is offered"), Source);
		AITEST_FALSE(TEXT("Completion needs an explicit condition"), EditorData->CanBind(Target, Source->BindingPath, {}).bSuccess);
		AITEST_FALSE(TEXT("An unspecified condition cannot mutate"), EditorData->SetBinding(Target, Source->BindingPath, {}).bSuccess);
		AITEST_TRUE(TEXT("No binding was written"), EditorData->GetBindings().IsEmpty());
		for (const ETaskCompletionCondition Condition : {ETaskCompletionCondition::Succeeds, ETaskCompletionCondition::Fails, ETaskCompletionCondition::Completes})
		{
			AITEST_TRUE(TEXT("An explicit completion binding validates"), EditorData->CanBind(Target, Source->BindingPath, Condition).bSuccess);
			AITEST_TRUE(TEXT("The completion binding is written"), EditorData->SetBinding(Target, Source->BindingPath, Condition).bSuccess);
			bool bFound = false;
			const FStateTreeBindingInfo Binding = EditorData->GetBinding(Target, bFound);
			AITEST_TRUE(TEXT("The query exposes the chosen condition"), bFound && Binding.CompletionCondition == Condition);
			AITEST_TRUE(TEXT("The chosen condition is stored"), Binding.Binding.GetCompletionBinding() == Condition);
			AITEST_TRUE(TEXT("The source retains the whole-task address"), Binding.Source.OwnerID == SourceID && Binding.Source.Path.IsEmpty());
			AITEST_EQUAL(TEXT("Changing conditions replaces the binding"), EditorData->GetBindings().Num(), 1);
		}

		return true;
	}
};
IMPLEMENT_STATE_TREE_INSTANT_TEST(FStateTreeTest_BindingScripting_CompletionCondition, "System.StateTree.BindingScripting.CompletionCondition");

struct FStateTreeTest_BindingScripting_UndoRedo : FStateTreeTestBase
{
	virtual bool InstantTest() override
	{
		AITEST_NOT_NULL(TEXT("The editor exists"), GEditor);
		AITEST_NOT_NULL(TEXT("The transaction buffer exists"), GEditor->Trans.Get());
		AITEST_FALSE(TEXT("No user transaction is active"), GEditor->Trans->IsActive() || GIsTransacting);
		const TStrongObjectPtr<UTransactor> OriginalTransactions(GEditor->Trans.Get());
		const TStrongObjectPtr<UTransBuffer> TestTransactions(NewObject<UTransBuffer>());
		TestTransactions->Initialize(8 * 1024 * 1024);
		GEditor->Trans = TestTransactions.Get();
		ON_SCOPE_EXIT
		{
			GEditor->Trans = OriginalTransactions.Get();
		};
		UStateTree& StateTree = NewStateTree();
		UStateTreeEditorData* EditorData = Cast<UStateTreeEditorData>(StateTree.EditorData);
		AITEST_NOT_NULL(TEXT("The tree has editor data"), EditorData);
		EditorData->SetFlags(RF_Transactional);
		UStateTreeState& Root = EditorData->AddSubTree(FName("Root"));
		const FGuid SourceID = Root.AddTask<FTestTask_PrintValue>(FName("Source")).ID;
		const FGuid TargetID = Root.AddTask<FTestTask_PrintValue>(FName("Target")).ID;
		const FPropertyBindingPath Source(SourceID, FName("Value"));
		const FPropertyBindingPath Target(TargetID, FName("Value"));
		{
			FScopedTransaction Transaction(INVTEXT("Set binding"));
			AITEST_TRUE(TEXT("The scripting edit succeeds in a caller transaction"), EditorData->SetBinding(Target, Source, {}).bSuccess);
		}

		AITEST_TRUE(TEXT("The set transaction can be undone"), GEditor->UndoTransaction());
		AITEST_TRUE(TEXT("Undo removes the binding"), EditorData->GetBindings().IsEmpty());
		AITEST_TRUE(TEXT("The set transaction can be redone"), GEditor->RedoTransaction());
		AITEST_EQUAL(TEXT("Redo restores the binding"), EditorData->GetBindings().Num(), 1);
		{
			FScopedTransaction Transaction(INVTEXT("Clear binding"));
			AITEST_TRUE(TEXT("The scripting removal succeeds"), EditorData->ClearBinding(Target).bSuccess);
		}

		AITEST_TRUE(TEXT("The clear transaction can be undone"), GEditor->UndoTransaction());
		AITEST_EQUAL(TEXT("Undo restores the removed binding"), EditorData->GetBindings().Num(), 1);
		AITEST_TRUE(TEXT("The clear transaction can be redone"), GEditor->RedoTransaction());
		AITEST_TRUE(TEXT("Redo removes the binding again"), EditorData->GetBindings().IsEmpty());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FStateTreeTest_BindingScripting_UndoRedo, "System.StateTree.BindingScripting.UndoRedo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

} // namespace UE::StateTree::Tests
