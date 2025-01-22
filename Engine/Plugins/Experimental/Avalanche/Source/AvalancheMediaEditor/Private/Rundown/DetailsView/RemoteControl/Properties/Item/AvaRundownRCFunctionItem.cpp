// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaRundownRCFunctionItem.h"
#include "RemoteControlField.h"
#include "ScopedTransaction.h"
#include "UObject/Script.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "AvaRundownRCFunctionItem"

TSharedPtr<SWidget> FAvaRundownRCFunctionItem::GetValueWidget() const
{
	return SNew(SButton)
		.VAlign(VAlign_Center)
		.OnClicked(this, &FAvaRundownRCFunctionItem::OnFunctionButtonClicked)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("CallFunctionLabel", "Call Function"))
		];
}

FReply FAvaRundownRCFunctionItem::OnFunctionButtonClicked() const
{
	TSharedPtr<FRemoteControlEntity> Entity = GetEntity();
	if (!Entity.IsValid())
	{
		return FReply::Unhandled();
	}

	const UScriptStruct* EntityStruct = Entity->GetStruct();
	if (!EntityStruct || !EntityStruct->IsChildOf<FRemoteControlFunction>())
	{
		return FReply::Unhandled();
	}

	TSharedRef<FRemoteControlFunction> FunctionEntity = StaticCastSharedRef<FRemoteControlFunction>(Entity.ToSharedRef());

	FScopedTransaction Transaction(LOCTEXT("CallExposedFunction", "Called a function through Rundown."));
	FEditorScriptExecutionGuard ScriptGuard;

	bool bObjectsModified = false;

	for (UObject* Object : FunctionEntity->GetBoundObjects())
	{
		if (FunctionEntity->FunctionArguments && FunctionEntity->FunctionArguments->IsValid())
		{
			Object->Modify();
			Object->ProcessEvent(FunctionEntity->GetFunction(), FunctionEntity->FunctionArguments->GetStructMemory());
			bObjectsModified = true;
		}
		else
		{
			ensureAlwaysMsgf(false, TEXT("Function default arguments could not be resolved."));
		}
	}

	if (!bObjectsModified)
	{
		Transaction.Cancel();
	}

	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
