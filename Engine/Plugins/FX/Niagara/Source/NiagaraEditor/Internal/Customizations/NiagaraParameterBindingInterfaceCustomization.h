// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EdGraph/EdGraphSchema.h"
#include "IPropertyTypeCustomization.h"
#include "Layout/Visibility.h"
#include "StructUtils/InstancedStruct.h"

class FDetailWidgetRow;
class IDetailChildrenBuilder;
class IPropertyTypeCustomizationUtils;
class SComboButton;
class SGraphActionMenu;
class SNiagaraParameterEditor;
class SWidget;
struct FGraphActionListBuilderBase;
struct FNiagaraParameterBindingInterface;

/** Details customization for any binding deriving FNiagaraParameterBindingInterface. Reads through the interface and edits through the parameter binding asset operations. */
class FNiagaraParameterBindingInterfaceCustomization : public IPropertyTypeCustomization
{
public:
	static NIAGARAEDITOR_API TSharedRef<IPropertyTypeCustomization> MakeInstance();

	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override {}

private:
	FNiagaraParameterBindingInterface* GetBinding() const;

	bool IsSetToConstant() const;
	bool IsBindingEnabled() const;
	bool IsConstantEnabled() const;
	EVisibility GetBindingVisibility() const;
	EVisibility GetConstantVisibility() const;

	FName GetBoundParameterName() const;
	FText GetTooltipText() const;

	void OnConstantValueChanged();
	void UpdateConstantEditor() const;
	void OnBindingValueChanged();
	void CommitEdit(const FText& TransactionText, bool bWillChange, TFunctionRef<bool(UObject& Owner, FNiagaraParameterBindingInterface& Binding)> Edit);

	TSharedRef<SWidget> OnGetMenuContent();
	void CollectAllActions(FGraphActionListBuilderBase& OutAllActions);
	TSharedRef<SWidget> OnCreateWidgetForAction(struct FCreateWidgetForActionData* const InCreateData);
	void OnActionSelected(const TArray<TSharedPtr<FEdGraphSchemaAction>>& SelectedActions, ESelectInfo::Type InSelectionType);

	EVisibility GetResetToDefaultVisibility() const;
	FReply OnResetToDefaultClicked();

	TSharedPtr<IPropertyHandle> PropertyHandle;
	TWeakObjectPtr<UObject> WeakOwner;
	TSharedPtr<SNiagaraParameterEditor> ConstantValueParameterEditor;
	TSharedPtr<SComboButton> ConstantComboButton;
	TSharedPtr<SComboButton> BindingComboButton;
	TSharedPtr<SGraphActionMenu> ActionMenu;

	/** The value the constant editor shows, compared with the binding each frame so an undo or scripted edit refreshes it. */
	mutable FInstancedStruct ConstantValueData;

	/** The owner's default for bindings that use one, resolved once: building it constructs a transient owner. */
	FInstancedStruct DefaultBinding;
	bool bIsRevertingIncompatibleBinding = false;
};
