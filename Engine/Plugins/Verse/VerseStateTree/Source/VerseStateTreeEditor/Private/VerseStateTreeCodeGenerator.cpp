// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseStateTreeCodeGenerator.h"

#include "StateTreeState.h"
#include "StateTreeEditorData.h"
#include "VerseStateTreeSchema.h"
#include "VerseStateTreeTaskFunction.h"
#include "VerseStateTreeTaskFunctionDetail.h"

#define LOCTEXT_NAMESPACE "VerseStateTreeCodeGenerator"

namespace UE::VerseStateTree
{

namespace Private
{
	struct FCommonData
	{
		TStringBuilder<0> Builder;
		int32 TabCount = 0;
		const UStateTree* StateTree = nullptr;
		const UStateTreeEditorData* EditorData = nullptr;
		const USchema* Schema = nullptr;
		const FStateTreeEditorPropertyBindings* EditorBindings = nullptr;
	};

	void AddTab(FCommonData& Data)
	{
		int32 Count = Data.TabCount;
		while (Count > 0)
		{
			Data.Builder << TEXT("    ");
			--Count;
		}
	}

	bool HasCondition(TNotNull<const UStateTreeState*> State)
	{
		return State->EnterConditions.Num() > 0;
	}

	void GeneratePropertyPath(FCommonData& Data, const FGuid& TargetStateID, const FGuid& ID, const FInstancedPropertyBag& PropertyBag, FStringView PropertyPath, FName PropertyName)
	{
		//@todo output binding path

		// using custom find because path must be resolved to use
		FPropertyBindingPath BindingPath(ID);
		BindingPath.FromString(PropertyPath);
		//Data.EditorBindings->FindBinding(BindingPath, FPropertyBindingBindingCollection::ESearchMode::Exact);
		const FStateTreePropertyPathBinding* FoundBinding = nullptr;
		for (const FStateTreePropertyPathBinding& Binding : Data.EditorBindings->GetBindings())
		{
			if (ID == Binding.GetTargetPath().GetStructID()
				&& BindingPath.GetSegments().Num() == Binding.GetTargetPath().GetSegments().Num()
				&& Binding.GetTargetPath().GetSegments().Num() > 0)
			{
				int32 Index = 0;
				for (; Index < BindingPath.GetSegments().Num(); ++Index)
				{
					if (BindingPath.GetSegments()[Index].GetName() != Binding.GetTargetPath().GetSegments()[Index].GetName())
					{
						break;
					}
				}
				if (Index == BindingPath.GetSegments().Num())
				{
					FoundBinding = &Binding;
					break;
				}
			}
		}
		if (FoundBinding)
		{
			const FPropertyBagPropertyDesc* PropertyBagPropertyDesc = PropertyBag.FindPropertyDescByName(PropertyName);
			const FPropertyBindingPath& SourcePath = FoundBinding->GetSourcePath();
			TConstArrayView<FPropertyBindingPathSegment> Segments = SourcePath.GetSegments();
			const UStateTreeState* TargetStateTreeState = Data.EditorData->GetStateByID(TargetStateID);
			const UStateTreeState* SourceStateTreeState = Data.EditorData->GetStateByID(SourcePath.GetStructID());
			if (TargetStateTreeState == SourceStateTreeState && SourceStateTreeState != nullptr)
			{
				Data.Builder << Segments.Last().GetName();
			}
			else if (SourceStateTreeState != nullptr
				|| Data.EditorData->GetRootParametersGuid() == SourcePath.GetStructID())
			{
				// Maybe it's a task or the globals (tasks, evaluator, parameter, context) or from a parent parameters
				const UStateTreeState* CurentState = TargetStateTreeState;
				while (CurentState != nullptr)
				{
					Data.Builder << TEXT("Parent.");
					CurentState = CurentState->Parent;
				}
				Data.Builder << Segments.Last().GetName();
			}
			else
			{
				Data.Builder << TEXT("<missing>");
			}
		}
		else
		{
			TValueOrError<FString, EPropertyBagResult> Result = PropertyBag.GetValueSerializedString(PropertyName);
			if (Result.HasValue())
			{
				Data.Builder << Result.GetValue();
			}
			else
			{
				Data.Builder << TEXT("<missing>");
			}
		}
	}

	void GenerateTask(FCommonData& Data, const FGuid& StateID, const FStateTreeEditorNode& Node)
	{
		if (Node.GetNode().GetScriptStruct() == FTaskFunction::StaticStruct()
			&& Node.GetInstance().GetStruct() == FTaskFunctionInstanceData::StaticStruct())
		{
			const FTaskFunction& TaskFunction = Node.GetNode().Get<FTaskFunction>();
			const FTaskFunctionInstanceData& TaskFunctionInstanceData = Node.GetInstance().Get<FTaskFunctionInstanceData>();
			if (const UFunction* Function = TaskFunction.FindFunction())
			{
				AddTab(Data);
				for (TFieldIterator<FProperty> It(Function); It; ++It)
				{
					const FProperty* Property = *It;
					if (Property->HasAnyPropertyFlags(CPF_OutParm|CPF_ReturnParm))
					{
						//@todo requires bindings since it's an output.
						Data.Builder << TEXT("set ");
						GeneratePropertyPath(Data, StateID, Node.GetInstanceDataID(), TaskFunctionInstanceData.FunctionParam, *FString::Printf(TEXT("FunctionParam.Value.%s"), *Property->GetName()), Property->GetFName());
						Data.Builder << TEXT(" = ");
						break;
					}
				}

				if (!Function->HasAllFunctionFlags(FUNC_Static))
				{
					//@todo requires bindings since it's a self... maybe use context...
					GeneratePropertyPath(Data, StateID, Node.GetInstanceDataID(), TaskFunctionInstanceData.FunctionParam, TEXT("FunctionParam.Value.Self"), "Self");
					Data.Builder << TEXT('.');
				}

				Data.Builder << Internal::GetFunctionName(Function);
				Data.Builder << TEXT('(');

				bool bComma = false;
				for (TFieldIterator<FProperty> It(Function); It; ++It)
				{
					const FProperty* Property = *It;
					if (Property->HasAnyPropertyFlags(CPF_Parm) && !Property->HasAnyPropertyFlags(CPF_OutParm))
					{
						if (bComma)
						{
							Data.Builder << TEXT(", ");
						}
						GeneratePropertyPath(Data, StateID, Node.GetInstanceDataID(), TaskFunctionInstanceData.FunctionParam, *FString::Printf(TEXT("FunctionParam.Value.%s"), *Property->GetName()), Property->GetFName());
						bComma = true;
					}
				}

				Data.Builder << TEXT(")\n");
			}
		}
	}

	void GenerateTasks(FCommonData& Data, TNotNull<const UStateTreeState*> State)
	{
		if (State->Tasks.Num() > 0)
		{
			Data.Builder << TEXT("\n");
			AddTab(Data);
			Data.Builder << TEXT("OnEnter<override>() :void =\n");

			++Data.TabCount;
			{
				AddTab(Data);
				Data.Builder << TEXT("(super:)OnEnter()\n");
				for (int32 Index = 0; Index < State->Tasks.Num(); ++Index)
				{
					GenerateTask(Data, State->ID, State->Tasks[Index]);
				}
			}
			--Data.TabCount;
		}
	}

	void GenerateProperties(FCommonData& Data, const FGuid& ID, const FInstancedPropertyBag& Properties)
	{
		if (Properties.IsValid())
		{
			for (const FPropertyBagPropertyDesc& Desc : Properties.GetPropertyBagStruct()->GetPropertyDescs())
			{
				FPropertyBindingPath BindingPath(ID, Desc.Name);
				if (!Data.EditorBindings->HasBinding(BindingPath, FPropertyBindingBindingCollection::ESearchMode::Exact))
				{
					AddTab(Data);
					//@todo find if we want var or not...
					Data.Builder << TEXT("var ");
					Data.Builder << Desc.Name;
					Data.Builder << TEXT(':');
					//@todo use real type
					Data.Builder << TEXT("int");
					Data.Builder << TEXT(" = ");
					//@todo use real export
					GeneratePropertyPath(Data, ID, ID, Properties, Desc.Name.ToString(), Desc.Name);
					Data.Builder << TEXT('\n');
				}
			}
		}
	}

	void GenerateCondition(FCommonData& Data, const FStateTreeEditorNode& Node)
	{

	}

	void GenerateConditions(FCommonData& Data, TNotNull<const UStateTreeState*> State)
	{
		if (HasCondition(State))
		{
			//@todo generate the conditions
		}
	}

	void GenerateTransitions(FCommonData& Data, TNotNull<const UStateTreeState*> State)
	{
		if (State->Children.Num() > 0)
		{
			Data.Builder << TEXT("\n");
			AddTab(Data);
			Data.Builder << TEXT("TryMakeChildren<override>()<transacts><decides>:[]state=\n");
			++Data.TabCount;
			{
				for (int32 Index = 0; Index < State->Children.Num(); ++Index)
				{
					const UStateTreeState* Child = State->Children[Index];
					AddTab(Data);
					if (Index == 0)
					{
						Data.Builder << TEXT("if (New");
					}
					else
					{
						Data.Builder << TEXT("else if (New");
					}
					Data.Builder << Index;
					Data.Builder << TEXT(" := TryMake");
					Data.Builder << Child->Name.ToString().ToUpper();
					Data.Builder << TEXT("[]):\n");
					++Data.TabCount;
					{
						AddTab(Data);
						Data.Builder << TEXT("New");
						Data.Builder << Index;
						Data.Builder << TEXT("(1)\n");
					}
					--Data.TabCount;
				}

				AddTab(Data);
				Data.Builder << TEXT("else:\n");
				++Data.TabCount;
				{
					AddTab(Data);
					Data.Builder << TEXT("false?\n");
					AddTab(Data);
					Data.Builder << TEXT("array{}\n");
				}
				--Data.TabCount;
			}
			--Data.TabCount;

			for (int32 Index = 0; Index < State->Children.Num(); ++Index)
			{
				const UStateTreeState* Child = State->Children[Index];
				Data.Builder << TEXT("\n");
				AddTab(Data);
				Data.Builder << TEXT("TryMake");
				Data.Builder << Child->Name.ToString().ToUpper();
				Data.Builder << TEXT("()<transacts><decides>:tuple(");
				Data.Builder << Child->Name;
				Data.Builder << TEXT(", []state)=\n");
				++Data.TabCount;
				{
					AddTab(Data);
					Data.Builder << TEXT("NewState:= ");
					Data.Builder << Child->Name;
					Data.Builder << TEXT("{Parent: = Self}\n");

					AddTab(Data);
					Data.Builder << TEXT("(NewState, array{ NewState })\n");
				}
				--Data.TabCount;
			}
		}
	}

	void GenerateStates(FCommonData& Data, TConstArrayView<const UStateTreeState*> States);
	void GenerateState(FCommonData& Data, TNotNull<const UStateTreeState*> State)
	{
		Data.Builder << TEXT("\n");
		AddTab(Data);
		Data.Builder << State->Name;
		Data.Builder << TEXT(":=class<final_super>(state):\n");
		++Data.TabCount;
		{
			AddTab(Data);
			Data.Builder << TEXT("Parent<override>:");
			if (State->Parent)
			{
				Data.Builder << State->Parent->Name;
			}
			else
			{
				Data.Builder << Data.StateTree->GetFName();
			}
			Data.Builder << TEXT("\n");
			GenerateProperties(Data, State->Parameters.ID, State->Parameters.Parameters);
			GenerateConditions(Data, State);
			GenerateTransitions(Data, State);
			GenerateTasks(Data, State);
		}
		--Data.TabCount;

		GenerateStates(Data, State->Children);
	}

	void GenerateStates(FCommonData& Data, TConstArrayView<const UStateTreeState*> States)
	{
		for (const UStateTreeState* State : States)
		{
			GenerateState(Data, State);
		}
	}

	void GenerateStartStopData(FCommonData& Data)
	{
		Data.Builder << TEXT("\n");
		AddTab(Data);
		Data.Builder << TEXT("Start<public>() :void =\n");
		++Data.TabCount;
		if (Data.EditorData->SubTrees.Num() > 0)
		{
			AddTab(Data);
			Data.Builder << TEXT("NewState : = ");
			Data.Builder << Data.EditorData->SubTrees[0]->Name;
			Data.Builder << TEXT("{ Parent: = Self }\n");
			AddTab(Data);
			Data.Builder << TEXT("if (Children : = NewState.TryMakeChildren[]) :\n");
			++Data.TabCount;
			{
				AddTab(Data);
				Data.Builder << TEXT("TransitionTo(Children)\n");
			}
			--Data.TabCount;
		}
		--Data.TabCount;
		
		Data.Builder << TEXT("\n");
		AddTab(Data);
		Data.Builder << TEXT("Stop<public>() :void =\n");
		++Data.TabCount;
		{
			AddTab(Data);
			Data.Builder << TEXT("TransitionTo(array{})\n");
		}
		--Data.TabCount;
	}

	void GenerateStateMachineClassDeclaration(FCommonData& Data)
	{
		AddTab(Data);
		Data.Builder << Data.StateTree->GetFName();
		Data.Builder << TEXT(":=class<final_super>(state_machine):\n");
	}

	void GenerateModule(FCommonData& Data)
	{
		Data.Builder << Data.StateTree->GetName();
		Data.Builder << TEXT("_module:=module:\n");
	}
}

FString FCodeGenerator::Generate(TNotNull<const UStateTree*> StateTree)
{
	Private::FCommonData Data;
	Data.StateTree = StateTree;
	Data.EditorData = CastChecked<UStateTreeEditorData>(StateTree->EditorData);
	Data.Schema = CastChecked<USchema>(Data.EditorData->Schema);
	Data.EditorBindings = Data.EditorData->GetPropertyEditorBindings();

	//@todo write using
	Private::GenerateModule(Data);
	++Data.TabCount;
	{
		Private::GenerateStateMachineClassDeclaration(Data);
		++Data.TabCount;
		{
			Private::GenerateProperties(Data, Data.EditorData->GetRootParametersGuid(), Data.EditorData->GetRootParametersPropertyBag());
			Private::GenerateStartStopData(Data);
			Private::GenerateStates(Data, Data.EditorData->SubTrees);
		}
		--Data.TabCount;
	}
	--Data.TabCount;

	return Data.Builder.ToString();
}

}

#undef LOCTEXT_NAMESPACE
