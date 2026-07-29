// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "Variables/VariablePickerArgs.h"
#include "Delegates/IDelegateInstance.h"
#include "Param/ParamType.h"
#include "BindingPropertyUtils.h"
#include "PropertyHandle.h"
#include "BindableValue/UAFBindableTypes.h"
#include "Styling/SlateColor.h"

struct FAssetData;
struct FBindableValueBase;
struct FUAFPropertyBinding;
struct FSlateBrush;
class SWidget;
class UScriptStruct;
class UUAFRigVMAsset;
class URigVMGraph;
enum class ERigVMGraphNotifType : uint8;

namespace UE::Workspace { class IWorkspaceEditor; }

namespace UE::UAF::Editor
{

/**
 * Property type customization for FBindableValueBase subclasses 
 * (FBindableBool, FBindableFloat, FBindableDouble, etc.).
 */
class FBindableValueCustomization : public IPropertyTypeCustomization
{
public:
	FBindableValueCustomization() = default;
	explicit FBindableValueCustomization(TWeakPtr<UE::Workspace::IWorkspaceEditor> InWorkspaceEditor);
	virtual ~FBindableValueCustomization() override;

	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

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
	const FBindableValueBase* GetFirstBindable() const;

	template<typename T>
	const T* GetFirstTypedBindable() const
	{
		return GetBindableValueScriptStruct() == T::StaticStruct() ? static_cast<const T*>(GetFirstBindable()) : nullptr;
	}

	// Returns the FBindableValueBase subclass being customized
	const UScriptStruct* GetBindableValueScriptStruct() const;
	template<typename BindableType>
	bool IsBindableA() const
	{
		return GetBindableValueScriptStruct() == BindableType::StaticStruct();
	}
	
	const UScriptStruct* GetBindableStructType() const;
	bool HasValidBindableStructType() const;
	const UClass* GetBindableObjectClass() const;
	const UEnum* GetBindableEnumClass() const;

	// The first selected object's active binding, or null when unbound.
	const FUAFPropertyBinding* GetFirstBinding() const;
	// Whether the first selected object has an active binding (multi-select divergence is surfaced separately).
	bool HasBinding() const;
	bool IsBindingFunction() const;
	// Whether the first selected object's binding sources from a different asset than this bindable
	bool IsBindingExternal() const;

	// Whether the return type of the binding requires coercion to target value type
	bool IsBindingCoerced() const;

	template<typename T = FBindableValueBase, typename FuncType>
	static void ForEachBindableValue(const TSharedPtr<IPropertyHandle>& InHandle, FuncType&& Func)
	{
		if (InHandle.IsValid())
		{
			InHandle->EnumerateRawData([&Func](void* RawData, const int32, const int32) -> bool
			{
				if (RawData == nullptr)
				{
					return true;
				}
				return Func(*static_cast<T*>(RawData));
			});
		}
	}

	static bool FirstBindableHasBinding(const TSharedPtr<IPropertyHandle>& InHandle)
	{
		bool bResult = false;
		ForEachConstBindableValue(InHandle, [&bResult](const FBindableValueBase& Bindable) -> bool
		{
			bResult = Bindable.HasBinding();
			return false;
		});
		return bResult;
	}

	template<typename T = FBindableValueBase, typename FuncType>
	static void ForEachConstBindableValue(const TSharedPtr<IPropertyHandle>& InHandle, FuncType&& Func)
	{
		if (InHandle.IsValid())
		{
			InHandle->EnumerateConstRawData([&Func](const void* RawData, const int32, const int32) -> bool
			{
				if (RawData == nullptr)
				{
					return true;
				}
				return Func(*static_cast<const T*>(RawData));
			});
		}
	}

	// Applies Mutate to a copy of the single bindable and, only when Mutate reports a change, writes it back via
	// formatted string so undo / pin-default text round-trip correctly (a direct raw-data write is silently re-imported).
	template <typename BindableType>
	void ApplyBindableViaFormattedString(TFunctionRef<bool(BindableType*)> Mutate)
	{
		if (!PropertyHandle.IsValid())
		{
			return;
		}
		
		check(IsBindableA<BindableType>());

		FString TextValue;
		bool bApply = false;
		ForEachConstBindableValue<BindableType>(PropertyHandle, [&Mutate, &TextValue, &bApply](const FBindableValueBase& Bindable) -> bool
		{
			UScriptStruct* StructType = BindableType::StaticStruct();
			FStructOnScope CopyBuf(BindableType::StaticStruct());
			StructType->CopyScriptStruct(CopyBuf.GetStructMemory(), &Bindable);

			if (Mutate(reinterpret_cast<BindableType*>(CopyBuf.GetStructMemory())))
			{
				FStructOnScope DefaultBuf(StructType);
				StructType->ExportText(TextValue, CopyBuf.GetStructMemory(), DefaultBuf.GetStructMemory(), nullptr, 0, nullptr, true);
				bApply = true;
			}
			return false;
		});

		if (bApply)
		{
			PropertyHandle->SetValueFromFormattedString(TextValue);
		}
	};
	
	// Stamps InEnumClass onto every selected FBindableEnum (write-all across a multi-object selection).
	void StampEnumClassOnSelection(UEnum* InEnumClass);

	FText GetBindingDisplayName() const;
	FText BuildBindingTooltip(const FUAFPropertyBinding& InBinding) const;
	const FSlateBrush* GetBindingTypeIconBrush() const;
	FSlateColor GetBindingTypeColor() const;
	const FSlateBrush* GetBindingIndicatorBrush() const;
	FSlateColor GetBindingIndicatorColor() const;
	FText GetBindingIndicatorTooltip() const;

	// Builds the per-type constant-value widget (enum combo / struct label / object picker / generic value)
	TSharedRef<SWidget> BuildConstantValueWidget();

	// Gathers the objects driving the binding context: the details' selected objects, or the handle's outer objects.
	void GatherContextObjects(TArray<TWeakObjectPtr<UObject>>& OutObjects) const;

	// Resolves the primary asset being edited — the first UAF asset (self or outer) among the context objects. Sticky: a no-op once set.
	void ResolveCurrentRigVMAsset();

	// Populates ContextFilterAssets from the context objects (self/outer assets) plus their referenced variable assets.
	void CollectContextFilterAssets();

	// Resolves underlying currently customized UAF parameter type 
	FAnimNextParamType GetBindableParamType() const;

	// Cached (perf costly) binding display state, recomputed on AR / RigVM updates
	UncookedOnly::EBindingValidationResult CachedValidationResult = UncookedOnly::EBindingValidationResult::Valid;
	FName CachedFunctionDisplayName;
	FAnimNextParamType CachedBindingSourceType;
	FString CachedSubPropertyDisplayPath;
	
	void RecomputeBindingDisplay();
	
	// Set from the "RequireBinding" UPROPERTY meta tag; hides the constant value widget and forces the user to pick a binding.
	bool bHasRequiredBindingMetadataTag = false;
	bool bMultipleValues = false;
	bool bIsContextSensitive = true;

	// Reacts to AR changes for the source asset to reflects deleted/renamed/retyped functions and variables
	void HandleAssetRegistryUpdated(const FAssetData& InAssetData);

	// Immediate (pre-save) refresh: reacts to using-asset graph edits (deleted/renamed function or variable) so the
	// warning updates without waiting for a save-time asset-registry retag.
	void HandleGraphModified(ERigVMGraphNotifType InNotifType, URigVMGraph* InGraph, UObject* InSubject);

	void RefreshDetailsView() const;
	void SubscribeToRigVMAssetChanges();
	FDelegateHandle OnAssetUpdatedHandle;

	// Owning Workspace editor for this details customization
	TWeakPtr<Workspace::IWorkspaceEditor> WeakWorkspaceEditor;
	
	void HandleGoToBinding() const;
	void HandleRemoveBinding();

	TSharedPtr<IPropertyHandle> PropertyHandle;
	TSharedPtr<IPropertyHandle> ConstantValueHandle;
	TSharedPtr<IPropertyUtilities> PropertyUtilities;
	TArray<TWeakObjectPtr<const UUAFRigVMAsset>> ContextFilterAssets;
	TWeakObjectPtr<UUAFRigVMAsset> CurrentRigVMAsset;
};

} // namespace UE::UAF::Editor
