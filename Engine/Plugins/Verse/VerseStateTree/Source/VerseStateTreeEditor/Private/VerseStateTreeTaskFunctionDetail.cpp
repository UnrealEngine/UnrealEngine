// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseStateTreeTaskFunctionDetail.h"
#include "VerseStateTreeTaskFunction.h"
#include "StateTreeEditorData.h"
#include "StateTreeState.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "ScopedTransaction.h"

#include "UObject/UObjectIterator.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseFunction.h"

#include "Widgets/Input/SComboBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "VerseStateTreeTaskFunctionDetails"

namespace UE::VerseStateTree
{

namespace Internal
{
FString GetFunctionName(TNotNull<const UFunction*> Func)
{
	FString FunctionVerseName = Verse::Names::UEFuncToVerseName(Func->GetName());
	const int32 EndOfPath = FunctionVerseName.Find(TEXT(")"));
	if (EndOfPath == INDEX_NONE || EndOfPath == FunctionVerseName.Len())
	{
		return FString();
	}

	FunctionVerseName = FunctionVerseName.Mid(EndOfPath+1);

	const int32 StartOfParam = FunctionVerseName.Find(TEXT("("));
	if (StartOfParam == INDEX_NONE || StartOfParam == FunctionVerseName.Len())
	{
		return FString();
	}

	return FunctionVerseName.Left(StartOfParam);
}

FString GetFullFunctionName(TNotNull<const UFunction*> Func)
{
	FString FunctionVerseName = Verse::Names::UEFuncToVerseName(Func->GetName());
	const int32 EndOfClass = FunctionVerseName.Find(TEXT(":"));
	if (EndOfClass == INDEX_NONE || EndOfClass == FunctionVerseName.Len())
	{
		return FString();
	}

	const int32 EndOfFunction = FunctionVerseName.Find(TEXT("("), ESearchCase::IgnoreCase, ESearchDir::FromStart, EndOfClass);
	if (EndOfFunction == INDEX_NONE || EndOfFunction == FunctionVerseName.Len())
	{
		return FString();
	}
	return FunctionVerseName.Left(EndOfFunction);
}
}

FInstancedPropertyBag MakeBag(const UFunction* Function)
{
	static const FName NAME_Category = "Category";

	FInstancedPropertyBag Result;
	if (Function != nullptr)
	{
		TArray<FPropertyBagPropertyDesc> Descs;
		if (!Function->HasAllFunctionFlags(FUNC_Static))
		{
			Descs.Emplace("Self", EPropertyBagPropertyType::Object, Function->GetOwnerClass());
		}
		for (TFieldIterator<FProperty> It(Function); It; ++It)
		{
			const FProperty* Property = *It;
			if (Property->HasAnyPropertyFlags(CPF_Parm | CPF_OutParm | CPF_ReturnParm))
			{
				FPropertyBagPropertyDesc& Desc = Descs.Emplace_GetRef(Property->GetFName(), Property);
				if (Property->HasAnyPropertyFlags(CPF_OutParm | CPF_ReturnParm))
				{
					Desc.SetMetaData(NAME_Category, TEXT("Output"));
				}
			}
		}
		Result.AddProperties(Descs);
	}
	return Result;
}

void FTaskFunctionTypeCustomization::BuildFunctionList()
{
	static FName Attribute_editable_state_tree_task = "editable_state_tree_task";

	Functions.Empty();
	for (TObjectIterator<UVerseFunction> It; It; ++It)
	{
		const UVerseFunction* CurrentFunction = *It;
		const bool bIsBlueprintCallable = CurrentFunction->HasAnyFunctionFlags(FUNC_BlueprintCallable);
		const bool IsDelegate = CurrentFunction->HasAnyFunctionFlags(FUNC_Delegate | FUNC_MulticastDelegate);
		if (bIsBlueprintCallable && !IsDelegate)
		{
			if (CurrentFunction->HasMetaData(Attribute_editable_state_tree_task))
			{
				Functions.Add(CurrentFunction);
			}
		}
	}

	FTaskFunction* TaskFunction = GetStruct();
	UFunction* Function = TaskFunction ? TaskFunction->FindFunction() : nullptr;
	SelectedText = Function ? FText::FromString(Internal::GetFullFunctionName(Function)) : FText::GetEmpty();

	Picker->RefreshOptions();
	Picker->SetSelectedItem(Function);
}

FTaskFunction* FTaskFunctionTypeCustomization::GetStruct()
{
	TArray<void*> RawData;
	StructPropertyHandle->AccessRawData(RawData);
	for (void* RawPtr : RawData)
	{
		if (RawPtr)
		{
			return static_cast<FTaskFunction*>(RawPtr);
		}
	}
	return nullptr;
}

FText FTaskFunctionTypeCustomization::GetSelectedText() const
{
	return SelectedText;
}

void FTaskFunctionTypeCustomization::HandleOptionSelectionChanged(const UFunction* InSelectedOption, ESelectInfo::Type InSelectInfo)
{
	FTaskFunction* TaskFunction = GetStruct();
	UFunction* CurrentFunction = TaskFunction ? TaskFunction->FindFunction() : nullptr;
	if (TaskFunction && CurrentFunction != InSelectedOption)
	{
		FScopedTransaction Transaction(LOCTEXT("SetFunction", "Set Function"));
		StructPropertyHandle->NotifyPreChange();

		SelectedText = InSelectedOption ? FText::FromString(Internal::GetFullFunctionName(InSelectedOption)) : FText::GetEmpty();
		TaskFunction->SetFunction(InSelectedOption);

		StructPropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
		StructPropertyHandle->NotifyFinishedChangingProperties();


		const FArrayProperty* PropertyTasks = CastField<const FArrayProperty>(UStateTreeState::StaticClass()->FindPropertyByName("Tasks"));
		const FProperty* TasksProperty = PropertyTasks ? PropertyTasks->Inner : nullptr;
		const FArrayProperty* PropertyGlobalTasks = CastField<const FArrayProperty>(UStateTreeEditorData::StaticClass()->FindPropertyByName("GlobalTasks"));
		const FProperty* GlobalTasksProperty = PropertyGlobalTasks ? PropertyGlobalTasks->Inner : nullptr;
		TSharedPtr<IPropertyHandle> Parent = StructPropertyHandle->GetParentHandle();
		while (Parent)
		{
			if (Parent->GetProperty() == GlobalTasksProperty || Parent->GetProperty() == TasksProperty)
			{
				break;
			}
			Parent = Parent->GetParentHandle();
		}
		if (Parent)
		{
			Parent->NotifyPreChange();

			TArray<void*> RawData;
			Parent->AccessRawData(RawData);
			for (void* RawPtr : RawData)
			{
				if (RawPtr)
				{
					FStateTreeEditorNode* EditorNode = static_cast<FStateTreeEditorNode*>(RawPtr);
					FTaskFunctionInstanceData* IntanceData = EditorNode->Instance.GetMutablePtr<FTaskFunctionInstanceData>();
					check(IntanceData);
					FInstancedPropertyBag NewBag = MakeBag(InSelectedOption);
					IntanceData->FunctionParam.MigrateToNewBagInstance(NewBag);
					break;
				}
			}

			Parent->NotifyPostChange(EPropertyChangeType::ValueSet);
			Parent->NotifyFinishedChangingProperties();
		}
	}
}

TSharedRef<SWidget> FTaskFunctionTypeCustomization::GenerateOptionWidget(const UFunction* InOption)
{
	return SNew(STextBlock)
		.Text(InOption->GetDisplayNameText())
		.Font(IDetailLayoutBuilder::GetDetailFont());
}

void FTaskFunctionTypeCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	StructPropertyHandle = InStructPropertyHandle;

	FTaskFunction* TaskFunction = GetStruct();
	if (TaskFunction == nullptr)
	{
		return;
	}

	UFunction* Function = TaskFunction->FindFunction();
	SelectedText = Function ? FText::FromString(Internal::GetFullFunctionName(Function)) : FText::GetEmpty();

	HeaderRow.NameContent()
	[
		StructPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		SAssignNew(Picker, SComboBox<const UFunction*>)
			.OptionsSource(&Functions)
			.InitiallySelectedItem(Function)
			.OnGenerateWidget(this, &FTaskFunctionTypeCustomization::GenerateOptionWidget)
			.OnComboBoxOpening(this, &FTaskFunctionTypeCustomization::BuildFunctionList)
			.OnSelectionChanged(this, &FTaskFunctionTypeCustomization::HandleOptionSelectionChanged)
			[
				SNew(STextBlock)
				.Text(this, &FTaskFunctionTypeCustomization::GetSelectedText)
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
	];
}

void FTaskFunctionTypeCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
}

TSharedRef<IPropertyTypeCustomization> FTaskFunctionTypeCustomization::MakeInstance()
{
    return MakeShareable(new FTaskFunctionTypeCustomization());
}

}

#undef LOCTEXT_NAMESPACE
