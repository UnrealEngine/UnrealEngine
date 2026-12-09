// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SNiagaraUnusedParameterPicker.h"

#if WITH_EDITORONLY_DATA

#include "NiagaraSystem.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "NiagaraUnusedParameterPicker"

void SNiagaraUnusedParameterPicker::Construct(const FArguments& InArgs)
{
	for (const FNiagaraUnusedParameterSelection& Candidate : InArgs._Candidates)
	{
		if (Candidate.Usages.IsEmpty())
		{
			continue;
		}

		TArray<TSharedPtr<FNode>> GroupNodes;
		for (const FNiagaraParameterUsage& Usage : Candidate.Usages)
		{
			const FText GroupName = Usage.GetGroupDisplayName();
			TSharedPtr<FNode>* ExistingGroup = GroupNodes.FindByPredicate(
				[&GroupName](const TSharedPtr<FNode>& Group) { return Group->DisplayName.EqualTo(GroupName); });

			TSharedPtr<FNode> Group;
			if (ExistingGroup != nullptr)
			{
				Group = *ExistingGroup;
			}
			else
			{
				Group = MakeShared<FNode>();
				Group->Type = FNode::EType::Group;
				Group->DisplayName = GroupName;
				Group->System = Candidate.System;
				GroupNodes.Add(Group);
			}

			TSharedPtr<FNode> Parameter = MakeShared<FNode>();
			Parameter->Type = FNode::EType::Parameter;
			Parameter->DisplayName = FText::FromName(Usage.Parameter.GetName());
			Parameter->System = Candidate.System;
			Parameter->Usage = Usage;
			Group->Children.Add(Parameter);
		}

		GroupNodes.Sort([](const TSharedPtr<FNode>& Lhs, const TSharedPtr<FNode>& Rhs) { return Lhs->DisplayName.CompareTo(Rhs->DisplayName) < 0; });
		for (const TSharedPtr<FNode>& Group : GroupNodes)
		{
			Group->Children.Sort([](const TSharedPtr<FNode>& Lhs, const TSharedPtr<FNode>& Rhs) { return Lhs->DisplayName.CompareTo(Rhs->DisplayName) < 0; });
		}

		if (InArgs._ShowSystemNames)
		{
			TSharedPtr<FNode> SystemNode = MakeShared<FNode>();
			SystemNode->Type = FNode::EType::System;
			SystemNode->DisplayName = FText::FromString(Candidate.System.IsValid() ? Candidate.System->GetPathName() : FString());
			SystemNode->System = Candidate.System;
			SystemNode->Children = MoveTemp(GroupNodes);
			RootNodes.Add(SystemNode);
		}
		else
		{
			RootNodes.Append(GroupNodes);
		}
	}

	ChildSlot
	[
		SAssignNew(TreeView, STreeView<TSharedPtr<FNode>>)
		.TreeItemsSource(&RootNodes)
		.OnGenerateRow(this, &SNiagaraUnusedParameterPicker::OnGenerateRow)
		.OnGetChildren(this, &SNiagaraUnusedParameterPicker::OnGetChildren)
		.SelectionMode(ESelectionMode::None)
	];

	TArray<TSharedPtr<FNode>> ToExpand = RootNodes;
	while (ToExpand.IsEmpty() == false)
	{
		TSharedPtr<FNode> Node = ToExpand.Pop();
		if (Node->Children.IsEmpty() == false)
		{
			TreeView->SetItemExpansion(Node, true);
			ToExpand.Append(Node->Children);
		}
	}
}

void SNiagaraUnusedParameterPicker::OnGetChildren(TSharedPtr<FNode> Node, TArray<TSharedPtr<FNode>>& OutChildren) const
{
	OutChildren = Node->Children;
}

TSharedRef<ITableRow> SNiagaraUnusedParameterPicker::OnGenerateRow(TSharedPtr<FNode> Node, const TSharedRef<STableViewBase>& OwnerTable)
{
	TSharedPtr<SHorizontalBox> Row = SNew(SHorizontalBox);

	Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 4.0f, 0.0f)
	[
		SNew(SCheckBox)
		.IsChecked(this, &SNiagaraUnusedParameterPicker::GetCheckState, Node)
		.OnCheckStateChanged(this, &SNiagaraUnusedParameterPicker::OnCheckStateChanged, Node)
	];

	Row->AddSlot().AutoWidth().VAlign(VAlign_Center)
	[
		SNew(STextBlock).Text(Node->DisplayName)
	];

	if (Node->Type == FNode::EType::Parameter && Node->Usage.ReferencedBy.IsEmpty() == false)
	{
		Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(8.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(STextBlock).Text(Node->Usage.ReferencedBy).ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
	}

	return SNew(STableRow<TSharedPtr<FNode>>, OwnerTable)[ Row.ToSharedRef() ];
}

ECheckBoxState SNiagaraUnusedParameterPicker::GetCheckState(TSharedPtr<FNode> Node) const
{
	if (Node->Children.IsEmpty())
	{
		return Node->bIsChecked ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}

	bool bAnyChecked = false;
	bool bAnyUnchecked = false;
	for (const TSharedPtr<FNode>& Child : Node->Children)
	{
		const ECheckBoxState ChildState = GetCheckState(Child);
		bAnyChecked |= ChildState != ECheckBoxState::Unchecked;
		bAnyUnchecked |= ChildState != ECheckBoxState::Checked;
	}

	if (bAnyChecked && bAnyUnchecked)
	{
		return ECheckBoxState::Undetermined;
	}

	return bAnyChecked ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraUnusedParameterPicker::OnCheckStateChanged(ECheckBoxState NewState, TSharedPtr<FNode> Node)
{
	// A partially checked group checks everything, rather than clearing it.
	const bool bChecked = NewState != ECheckBoxState::Unchecked;

	TArray<TSharedPtr<FNode>> Pending;
	Pending.Add(Node);
	while (Pending.IsEmpty() == false)
	{
		TSharedPtr<FNode> Current = Pending.Pop();
		Current->bIsChecked = bChecked;
		Pending.Append(Current->Children);
	}
}

TArray<FNiagaraUnusedParameterSelection> SNiagaraUnusedParameterPicker::GetCheckedParameters() const
{
	TArray<FNiagaraUnusedParameterSelection> Result;

	TArray<TSharedPtr<FNode>> Pending = RootNodes;
	while (Pending.IsEmpty() == false)
	{
		TSharedPtr<FNode> Node = Pending.Pop();
		if (Node->Type == FNode::EType::Parameter)
		{
			if (Node->bIsChecked == false)
			{
				continue;
			}

			FNiagaraUnusedParameterSelection* Selection = Result.FindByPredicate(
				[&Node](const FNiagaraUnusedParameterSelection& Candidate) { return Candidate.System == Node->System; });

			if (Selection == nullptr)
			{
				Selection = &Result.AddDefaulted_GetRef();
				Selection->System = Node->System;
			}

			Selection->Usages.Add(Node->Usage);
			continue;
		}

		Pending.Append(Node->Children);
	}

	return Result;
}

int32 SNiagaraUnusedParameterPicker::GetCheckedCount() const
{
	int32 Count = 0;
	for (const FNiagaraUnusedParameterSelection& Selection : GetCheckedParameters())
	{
		Count += Selection.Usages.Num();
	}

	return Count;
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITORONLY_DATA
