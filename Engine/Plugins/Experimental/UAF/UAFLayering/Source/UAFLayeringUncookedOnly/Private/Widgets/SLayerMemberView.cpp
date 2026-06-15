// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SLayerMemberView.h"

#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "Layers/UAFLayer.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "Widgets/SBoxPanel.h"

namespace UE::UAF::Layering
{

TSharedRef<IPropertyRowGenerator> MakeLayerRowGenerator(UUAFLayer* Layer)
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	const TSharedRef<IPropertyRowGenerator> Generator = PropertyEditorModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
	if (Layer)
	{
		Generator->SetObjects({ Layer });
	}
	return Generator;
}

void SLayerMemberView::Construct(const FArguments& InArgs)
{
	RowGenerator = InArgs._RowGenerator;
	const TSharedPtr<IPropertyHandle> Handle = RowGenerator.IsValid() ? FindMemberInNodes(RowGenerator->GetRootTreeNodes(), InArgs._Member) : nullptr;
	if (Handle.IsValid())
	{
		const TSharedRef<SWidget> ValueWidget = Handle->CreatePropertyValueWidgetWithCustomization(nullptr);
		if (!InArgs._ToolTip.IsEmpty())
		{
			ValueWidget->SetToolTipText(InArgs._ToolTip);
		}

		if (InArgs._bShowName)
		{
			ChildSlot
			[
				SNew(SHorizontalBox)
				// Name and value insets match the property editor's default so rows align with standard property rows.
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 0.0f)
				[
					Handle->CreatePropertyNameWidget(InArgs._NameOverride, InArgs._ToolTip)
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				.Padding(4.0f, 0.0f)
				[
					ValueWidget
				]
			];
		}
		else
		{
			// Match the property editor's default value-widget inset so rows align with standard property rows.
			ChildSlot
			.Padding(4.0f, 0.0f)
			[
				ValueWidget
			];
		}
	}
}

TSharedPtr<IPropertyHandle> SLayerMemberView::FindMemberInNodes(const TArray<TSharedRef<IDetailTreeNode>>& Nodes, FName MemberName)
{
	for (const TSharedRef<IDetailTreeNode>& Node : Nodes)
	{
		if (const TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle())
		{
			if (Handle->GetProperty() && Handle->GetProperty()->GetFName() == MemberName)
			{
				return Handle;
			}
		}

		TArray<TSharedRef<IDetailTreeNode>> Children;
		Node->GetChildren(Children, true);
		if (const TSharedPtr<IPropertyHandle> Found = FindMemberInNodes(Children, MemberName))
		{
			return Found;
		}
	}
	return nullptr;
}

}
