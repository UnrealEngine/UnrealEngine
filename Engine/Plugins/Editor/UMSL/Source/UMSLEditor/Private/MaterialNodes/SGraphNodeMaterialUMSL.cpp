// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialNodes/SGraphNodeMaterialUMSL.h"

#include "Materials/MaterialExpressionEditorFunctions.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Images/SImage.h"
#include "MaterialGraph/MaterialGraphNode.h"
#include "Materials/MaterialExpressionUMSL.h"
#include "MaterialUMSLCodeHighlighter.h"
#include "MaterialUMSLCodeTabs.h"
#include "MaterialUMSLEditingLibrary.h"
#include "GraphEditorSettings.h"

#define LOCTEXT_NAMESPACE "SGraphNodeMaterialUMSL"

void SGraphNodeMaterialUMSL::Construct(const FArguments& InArgs, class UMaterialGraphNode* InNode)
{
	this->GraphNode = InNode;
	this->MaterialNode = InNode;

	SyntaxHighlighter = UE::MaterialEditor::CreateUMSLCodeHighlighter();

	this->SetCursor(EMouseCursor::CardinalCross);
	this->UpdateGraphNode();
}

void SGraphNodeMaterialUMSL::CreateBelowPinControls(TSharedPtr<SVerticalBox> MainBox)
{
	SAssignNew(ShaderTextBox, SMultiLineEditableTextBox)
		.AutoWrapText(false)
		.Margin(FMargin(5, 5, 5, 5))
		.Text(this, &SGraphNodeMaterialUMSL::GetCodeText)
		.Visibility(this, &SGraphNodeMaterialUMSL::CodeVisibility)
		// E.g. in the read-only graphs of a material diff.
		.IsReadOnly_Lambda([this]() { return !IsNodeEditable(); })
		.OnTextChanged(this, &SGraphNodeMaterialUMSL::OnCodeTextChanged)
		.OnTextCommitted(this, &SGraphNodeMaterialUMSL::OnCodeTextCommitted)
		.Marshaller(SyntaxHighlighter);

	TSharedPtr<SVerticalBox> PreviewBox;
	SAssignNew(PreviewBox, SVerticalBox);

	SGraphNodeMaterialBase::CreateBelowPinControls(PreviewBox);

	MainBox->AddSlot()
	.Padding(Settings->GetNonPinNodeBodyPadding())
	.AutoHeight()
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.Padding(FMargin(10.f, 5.f, 10.f, 10.f))
		[
			ShaderTextBox.ToSharedRef()
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			PreviewBox.ToSharedRef()
		]
	];
}

FText SGraphNodeMaterialUMSL::GetCodeText() const
{
	UMaterialExpressionUMSL* Expression = Cast<UMaterialExpressionUMSL>(MaterialNode->MaterialExpression.Get());
	if (Expression)
	{
		return FText::FromString(Expression->Code);
	}
	return FText::GetEmpty();
}

void SGraphNodeMaterialUMSL::OnCodeTextChanged(const FText& InText)
{
	// The text also changes when the unfocused text box reads the code again, which is no edit.
	if (ShaderTextBox && ShaderTextBox->HasKeyboardFocus())
	{
		bCodeEdited = true;
	}
}

void SGraphNodeMaterialUMSL::OnCodeTextCommitted(const FText& InText, ETextCommit::Type InType)
{
	// The text box commits whenever it loses the focus. Unedited, its text isn't applied: it may be older than the code,
	// which the text box doesn't follow while it has the focus.
	if (!bCodeEdited)
	{
		return;
	}
	bCodeEdited = false;

	UMaterialExpressionUMSL* Expression = Cast<UMaterialExpressionUMSL>(MaterialNode->MaterialExpression.Get());
	if (!Expression || !IsNodeEditable())
	{
		return;
	}

	// The text also changes when the text box reads the code again, so it may still be the code but for its line breaks.
	using UE::MaterialEditor::NormalizeCodeLineBreaks;
	const FString NewCode = NormalizeCodeLineBreaks(InText.ToString());
	if (NewCode.Equals(NormalizeCodeLineBreaks(Expression->Code), ESearchCase::CaseSensitive))
	{
		return;
	}

	UMaterialUMSLEditingLibrary::SetCode(Expression, NewCode);
}

EVisibility SGraphNodeMaterialUMSL::CodeVisibility() const
{
	UMaterialExpressionUMSL* Expression = Cast<UMaterialExpressionUMSL>(MaterialNode->MaterialExpression.Get());
	if (!Expression)
	{
		return EVisibility::Collapsed;
	}

	return Expression->ShowCode ? EVisibility::Visible : EVisibility::Collapsed;
}

void SGraphNodeMaterialUMSL::CreateAdvancedViewArrow(TSharedPtr<SVerticalBox> MainBox)
{
	if (!MaterialNode)
	{
		return;
	}

	MainBox->AddSlot()
	.AutoHeight()
	.HAlign(HAlign_Fill)
	.VAlign(VAlign_Top)
	.Padding(3, 0, 3, 3)
	[
		SNew(SCheckBox)
		.Visibility(this, &SGraphNodeMaterialUMSL::AdvancedViewArrowVisibility)
		.OnCheckStateChanged(this, &SGraphNodeMaterialUMSL::OnAdvancedViewChanged)
		.IsChecked(this, &SGraphNodeMaterialUMSL::IsAdvancedViewChecked)
		.Cursor(EMouseCursor::Default)
		.Style(FAppStyle::Get(), "Graph.Node.AdvancedView")
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Center)
			[
				SNew(SImage)
				.Image(this, &SGraphNodeMaterialUMSL::GetAdvancedViewArrow)
			]
		]
	];
}

EVisibility SGraphNodeMaterialUMSL::AdvancedViewArrowVisibility() const
{
	return GraphNode ? EVisibility::Visible : EVisibility::Collapsed;
}

void SGraphNodeMaterialUMSL::OnAdvancedViewChanged(const ECheckBoxState NewCheckedState)
{
	UMaterialExpressionUMSL* Expression = Cast<UMaterialExpressionUMSL>(MaterialNode->MaterialExpression.Get());
	if (!Expression)
	{
		return;
	}

	// How the node is shown isn't an edit to undo, and the material doesn't depend on it, so the preview isn't updated.
	Expression->ShowCode = NewCheckedState == ECheckBoxState::Checked;
	Expression->GetPartial<FMaterialExpressionEditorFunctions>().ForcePropertyValueChanged(FindFProperty<FProperty>(UMaterialExpressionUMSL::StaticClass(), GET_MEMBER_NAME_CHECKED(UMaterialExpressionUMSL, ShowCode)), false);
}

ECheckBoxState SGraphNodeMaterialUMSL::IsAdvancedViewChecked() const
{
	UMaterialExpressionUMSL* Expression = Cast<UMaterialExpressionUMSL>(MaterialNode->MaterialExpression.Get());
	if (!Expression)
	{
		return ECheckBoxState::Checked;
	}

	return Expression->ShowCode ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

const FSlateBrush* SGraphNodeMaterialUMSL::GetAdvancedViewArrow() const
{
	UMaterialExpressionUMSL* Expression = Cast<UMaterialExpressionUMSL>(MaterialNode->MaterialExpression.Get());
	if (!Expression)
	{
		return FAppStyle::GetBrush(TEXT("Icons.ChevronUp"));
	}

	return FAppStyle::GetBrush(Expression->ShowCode ? TEXT("Icons.ChevronUp") : TEXT("Icons.ChevronDown"));
}

void SGraphNodeMaterialUMSL::CreateInputSideAddButton(TSharedPtr<SVerticalBox> InputBox)
{
	TSharedRef<SButton> AddPinButton = StaticCastSharedRef<SButton>(AddPinButtonContent(
		LOCTEXT("AddInputPin", "Add Input"),
		LOCTEXT("AddInputPin_Tooltip", "Add an input to this UMSL node."),
		false /* bRightSide */
	));

	AddPinButton->SetOnClicked(FOnClicked::CreateSP(this, &SGraphNodeMaterialUMSL::OnAddInputPinClicked));

	InputBox->AddSlot()
	.FillHeight(1.f)
	.Padding(5.f)
	.VAlign(VAlign_Bottom)
	.HAlign(HAlign_Left)
	[
		AddPinButton
	];
}

void SGraphNodeMaterialUMSL::CreateOutputSideAddButton(TSharedPtr<SVerticalBox> OutputBox)
{
	TSharedRef<SButton> AddPinButton = StaticCastSharedRef<SButton>(AddPinButtonContent(
		LOCTEXT("AddOutputPin", "Add Output"),
		LOCTEXT("AddOutputPin_Tooltip", "Add an output to this UMSL node."),
		true /* bRightSide */
	));

	AddPinButton->SetOnClicked(FOnClicked::CreateSP(this, &SGraphNodeMaterialUMSL::OnAddOutputPinClicked));

	OutputBox->AddSlot()
	.FillHeight(1.f)
	.Padding(5.f)
	.VAlign(VAlign_Bottom)
	.HAlign(HAlign_Right)
	[
		AddPinButton
	];
}

EVisibility SGraphNodeMaterialUMSL::IsAddPinButtonVisible() const
{
	return EVisibility::Visible;
}

FReply SGraphNodeMaterialUMSL::OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	// Opens the code in a tab next to the graph, rather than what the material editor opens for a node.
	UMaterialExpressionUMSL* Expression = Cast<UMaterialExpressionUMSL>(MaterialNode->MaterialExpression.Get());
	if (!Expression || !UE::MaterialUMSLCodeTabs::OpenCode(*Expression))
	{
		return SGraphNodeMaterialBase::OnMouseButtonDoubleClick(InMyGeometry, InMouseEvent);
	}
	return FReply::Handled();
}

FReply SGraphNodeMaterialUMSL::OnAddInputPinClicked()
{
	UMaterialExpressionUMSL* Expression = Cast<UMaterialExpressionUMSL>(MaterialNode->MaterialExpression.Get());
	if (!Expression)
	{
		return FReply::Handled();
	}

	UMaterialUMSLEditingLibrary::AddInput(Expression, NAME_None, EMaterialExpressionUMSLType::Unknown);
	return FReply::Handled();
}

FReply SGraphNodeMaterialUMSL::OnAddOutputPinClicked()
{
	UMaterialExpressionUMSL* Expression = Cast<UMaterialExpressionUMSL>(MaterialNode->MaterialExpression.Get());
	if (!Expression)
	{
		return FReply::Handled();
	}

	UMaterialUMSLEditingLibrary::SetNumOutputs(Expression, Expression->NumOutputs + 1);
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
