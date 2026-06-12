// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "Variables/VariablePickerArgs.h"

struct FAnimNextParamType;
class UScriptStruct;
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

	/**
	 * Returns true if the picker should restrict results to the bindable's
	 * currently-resolved type. Returns false for RequireBinding polymorphic
	 * bindables (FBindableEnum / FBindableStruct / FBindableObject) so the
	 * user can switch to a different enum / struct / object class without
	 * first clearing the binding (which isn't possible when binding is required).
	 * Null BindableStruct returns true via an early return.
	 */
	static UAFEDITOR_API bool ShouldApplyPickerTypeFilter(const UScriptStruct* BindableStruct, bool bRequireBinding);

	/**
	 * Returns true if a variable of InType is a valid target for an FBindableEnum picker.
	 * Accepts any enum variable regardless of specific UEnum class; rejects everything
	 * else so implicit type promotion (e.g. float -> enum) cannot sneak in. Wired as
	 * OnFilterVariableType for every FBindableEnum picker. For RequireBinding=true
	 * fields (where CompatibleTypes is deliberately unset so the user can switch enum
	 * class freely) this is the sole type gate; for RequireBinding=false fields it is
	 * redundant with CompatibleTypes but harmless.
	 */
	static UAFEDITOR_API bool IsEnumBindableCompatibleVariableType(const FAnimNextParamType& InType);

	/**
	 * Meta tag keys that restrict the element type of a TArray<FBindableStruct> /
	 * TArray<FBindableObject>. Array elements are default-constructed, so unlike single
	 * properties they cannot have their StructClass/ObjectClass set from a node constructor.
	 * These keys carry the path of the allowed type (e.g. "/Script/Engine.TransformTrajectory")
	 * and the customization stamps it onto each element. The lookup transparently reads the tag
	 * from the parent array property (see FPropertyNode::GetMetaDataProperty).
	 */
	static UAFEDITOR_API const FName BindableStructTypeMetaKey;
	static UAFEDITOR_API const FName BindableObjectTypeMetaKey;

private:
	TSharedPtr<IPropertyHandle> PropertyHandle;
	TSharedPtr<IPropertyHandle> ConstantValueHandle;
	TSharedPtr<IPropertyUtilities> PropertyUtilities;
	const UScriptStruct* ResolvedStructClass = nullptr;
	bool bIsBindableStruct = false;
	bool bIsBindableTransform = false;

	// FBindableStruct with no StructClass, no BindableStructType tag, and empty ConstantValue:
	// non-functional, so the header shows an error row.
	bool bHasUnresolvedStructType = false;

	// Element-type restriction resolved from the BindableStructType/BindableObjectType meta tag
	// (used for array elements, whose StructClass/ObjectClass are otherwise null). Null when no tag.
	const UScriptStruct* TagStructClass = nullptr;
	const UClass* TagObjectClass = nullptr;

	// Set from the "RequireBinding" UPROPERTY meta tag; hides the constant value widget and forces the user to pick a binding.
	bool bRequireBinding = false;

	bool bIsContextSensitive = true;
	TArray<TWeakObjectPtr<const UUAFRigVMAsset>> FilterAssets;
	TWeakObjectPtr<const UUAFRigVMAsset> CurrentRigVMAsset;
	FOnIsContextSensitive OnIsContextSensitiveDelegate;
};

} // namespace UE::UAF::Editor
