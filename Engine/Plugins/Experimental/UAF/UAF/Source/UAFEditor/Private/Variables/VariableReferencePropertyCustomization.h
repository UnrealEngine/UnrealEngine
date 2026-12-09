// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorUndoClient.h"
#include "IPropertyTypeCustomization.h"
#include "PropertyEditorModule.h"
#include "Param/ParamType.h"
#include "Variables/AnimNextSoftVariableReference.h"
#include "Variables/AnimNextVariableReference.h"
#include "Variables/VariablePickerArgs.h"

class UUAFRigVMAsset;

namespace UE::UAF::Editor
{

class SVariablePickerCombo;

class FVariableReferencePropertyCustomization : public IPropertyTypeCustomization, public FSelfRegisteringEditorUndoClient
{
protected:
	virtual void SetValue(const FAnimNextSoftVariableReference& InVariableReference, void* InValue) const;
	virtual FAnimNextSoftVariableReference GetValue(const void* InValue) const;

private:
	// IPropertyTypeCustomization interface
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

	// FSelfRegisteringEditorUndoClient interface
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override;

	void UpdateCachedData();

	// Re-reads the property and redraws the picker. Reset to default and undo change the value without a pick.
	void RefreshValue();

	void SetVariableReference(const FAnimNextSoftVariableReference& InVariableReference, const FText& InTransactionText);

	void ClearVariableReference();

	bool CanClearVariableReference() const;

	TSharedPtr<IPropertyHandle> PropertyHandle;

	TWeakPtr<SVariablePickerCombo> PickerCombo;

	FAnimNextSoftVariableReference CachedVariableReference;

	FAnimNextParamType CachedType;

	FAnimNextParamType FilterType;

	TArray<TWeakObjectPtr<const UUAFRigVMAsset>> FilterAssets;

	bool bIsContextSensitive = true;

	bool bMultipleValues = false;
};

}
