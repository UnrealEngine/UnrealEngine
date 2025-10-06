// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularRigHierarchyElementDragDropOp.h"

#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<FModularRigModuleDragDropOp> FModularRigModuleDragDropOp::New(const TArray<FName>& InModuleNames)
{
	TSharedRef<FModularRigModuleDragDropOp> Operation = MakeShared<FModularRigModuleDragDropOp>();
	Operation->ModuleNames = InModuleNames;
	Operation->Construct();
	return Operation;
}

TSharedPtr<SWidget> FModularRigModuleDragDropOp::GetDefaultDecorator() const
{
	return SNew(SBorder)
		.Visibility(EVisibility::Visible)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		[
			SNew(STextBlock)
			.Text(FText::FromString(GetJoinedModuleNames()))
			//.Font(FAppStyle::Get().GetFontStyle("FontAwesome.10"))
		];
}

FString FModularRigModuleDragDropOp::GetJoinedModuleNames() const
{
	TArray<FString> ElementNameStrings;
	for (const FName& ModuleName: ModuleNames)
	{
		ElementNameStrings.Add(ModuleName.ToString());
	}
	return FString::Join(ElementNameStrings, TEXT(","));
}
