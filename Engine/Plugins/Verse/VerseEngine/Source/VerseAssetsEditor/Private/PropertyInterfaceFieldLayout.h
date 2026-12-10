// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "EdGraphSchema_K2.h"
#include "IDetailCustomNodeBuilder.h"

#include "PropertyInterfaceFieldLayout.generated.h"

class FDetailWidgetRow;
class IDetailChildrenBuilder;
class SVerseTypeSelector;
enum class ECheckBoxState : uint8;

/** */
UENUM()
enum class EPropertyInterfaceBindingMode : uint8
{
	OneWay = 0,
	TwoWay,
};

namespace UE::PropertyInterface::Private
{

//Represents single field
class FPropertyInterfaceFieldLayout : public IDetailCustomNodeBuilder, public TSharedFromThis<FPropertyInterfaceFieldLayout>
{
public:
	FPropertyInterfaceFieldLayout(TWeakPtr<class FPropertyInterfaceDetails> InPropertyInterfaceDetails, TWeakPtr<class FPropertyInterfaceLayout> InPropertyInterfaceLayout, const FName& InFieldName);

	void OnChanged();

	FText OnGetNameText() const;

	bool OnVerifyNameTextChanged(const FText& InText, FText& OutErrorMessage);

	void OnNameTextCommitted(const FText& NewText, ETextCommit::Type InTextCommit);

	FEdGraphPinType OnGetPinInfo() const;

	void PinInfoChanged(const FEdGraphPinType& PinType);

	void OnPrePinInfoChange(const FEdGraphPinType& PinType);

	void OnRemoveField();

	bool IsRemoveButtonEnabled();

	FText OnGetDocumentationText() const;

	void OnDocumentationCommitted(const FText& NewText, ETextCommit::Type InTextCommit);

	/** IDetailCustomNodeBuilder Interface*/
	virtual void SetOnRebuildChildren(FSimpleDelegate InOnRegenerateChildren) override;

	void GetFilteredVariableTypeTree(TArray< TSharedPtr<UEdGraphSchema_K2::FPinTypeTreeInfo> >& TypeTree, ETypeTreeFilter TypeTreeFilter, TArray< TSharedPtr<UEdGraphSchema_K2::FPinTypeTreeInfo> >& DefaultExpandedPins) const;

	virtual void GenerateHeaderRowContent(FDetailWidgetRow& NodeRow) override;
	
	virtual void Tick(float DeltaTime) override {}
	virtual bool RequiresTick() const override { return false; }
	virtual FName GetName() const override { return FieldName; }
	virtual bool InitiallyCollapsed() const override { return false; }

private:

	const FSlateBrush* GetCurrentBindingModeBrush() const;
	const FSlateBrush* GetBindingModeBrush(EPropertyInterfaceBindingMode BindingMode) const;
	FText GetBindingModeLabel(EPropertyInterfaceBindingMode BindingMode) const;
	TSharedRef<SWidget> GenerateBindingModeWidget(FName ValueName) const;
	void OnBindingModeSelectionChanged(FName ValueName, ESelectInfo::Type);
	bool IsSubscribableAvailable() const;
	bool IsSubscribableOn() const;
	FText GetBindingModeToolTipText() const;

	TSharedPtr<SVerseTypeSelector> TypeSelector;

	TWeakPtr<class FPropertyInterfaceDetails> PropertyInterfaceDetails;

	TWeakPtr<class FPropertyInterfaceLayout> PropertyInterfaceLayout;

	FName FieldName;

	FSimpleDelegate OnRegenerateChildren;
};

}