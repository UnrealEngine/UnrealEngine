// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "Variables/VariablePickerArgs.h"

class UUAFRigVMAsset;

namespace UE::UAF::Editor
{

/**
 * Property type customization for FBindableValueBase subclasses
 * (FBindableBool, FBindableFloat, FBindableDouble, etc.).
 *
 * Lays out the constant-value widget and an SComboButton that opens an
 * SVariablePicker (Variables | Functions tabs) side-by-side in the value
 * content area. Reads/writes FBindableValueBase::Binding directly via
 * EnumerateRawData -- Binding is a plain TUniquePtr (not a UPROPERTY) so it
 * never appears in the property tree and cannot be reached via GetChildHandle.
 */
class FBindableValueCustomization : public IPropertyTypeCustomization
{
public:
	virtual void CustomizeHeader(
		TSharedRef<IPropertyHandle>      InPropertyHandle,
		FDetailWidgetRow&                HeaderRow,
		IPropertyTypeCustomizationUtils& CustomizationUtils) override;

	virtual void CustomizeChildren(
		TSharedRef<IPropertyHandle>      InPropertyHandle,
		IDetailChildrenBuilder&          ChildBuilder,
		IPropertyTypeCustomizationUtils& CustomizationUtils) override;

private:
	TSharedPtr<IPropertyHandle> PropertyHandle;
	TSharedPtr<IPropertyHandle> ConstantValueHandle;
	TSharedPtr<IPropertyUtilities> PropertyUtilities;
	const UScriptStruct* ResolvedStructClass = nullptr;
	bool bIsBindableStruct = false;
	bool bIsBindableTransform = false;

	// Set from the "RequireBinding" UPROPERTY meta tag; hides the constant value widget and forces the user to pick a binding.
	bool bRequireBinding = false;

	bool bIsContextSensitive = true;
	TArray<TWeakObjectPtr<const UUAFRigVMAsset>> FilterAssets;
	TWeakObjectPtr<const UUAFRigVMAsset> CurrentRigVMAsset;
	FOnIsContextSensitive OnIsContextSensitiveDelegate;
};

} // namespace UE::UAF::Editor
