// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MaterialEditor/MaterialNodes/SGraphNodeMaterialBase.h"
#include "Text/HLSLSyntaxHighlighterMarshaller.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"

template <>
struct TWidgetTypeTraits<class SGraphNodeMaterialUMSL>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

class SGraphNodeMaterialUMSL : public SGraphNodeMaterialBase
{
public:
	SLATE_BEGIN_ARGS(SGraphNodeMaterialUMSL){}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, class UMaterialGraphNode* InNode);

protected:
	// SGraphNode interface
	virtual void CreateBelowPinControls(TSharedPtr<SVerticalBox> MainBox) override;
	virtual void CreateAdvancedViewArrow(TSharedPtr<SVerticalBox> MainBox) override;
	virtual EVisibility AdvancedViewArrowVisibility() const override;
	virtual void OnAdvancedViewChanged(const ECheckBoxState NewCheckedState) override;
	virtual ECheckBoxState IsAdvancedViewChecked() const override;
	virtual const FSlateBrush* GetAdvancedViewArrow() const override;
	virtual void CreateInputSideAddButton(TSharedPtr<SVerticalBox> InputBox) override;
	virtual void CreateOutputSideAddButton(TSharedPtr<SVerticalBox> OutputBox) override;
	virtual EVisibility IsAddPinButtonVisible() const override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
	// End of SGraphNode interface

private:
	FText GetCodeText() const;
	void OnCodeTextChanged(const FText& InText);
	void OnCodeTextCommitted(const FText& InText, ETextCommit::Type InType);
	EVisibility CodeVisibility() const;
	FReply OnAddInputPinClicked();
	FReply OnAddOutputPinClicked();

	/** Whether the text of the code changed since it was last committed. */
	bool bCodeEdited = false;

protected:
	TSharedPtr<FHLSLSyntaxHighlighterMarshaller> SyntaxHighlighter;
	TSharedPtr<SMultiLineEditableTextBox> ShaderTextBox;
};

