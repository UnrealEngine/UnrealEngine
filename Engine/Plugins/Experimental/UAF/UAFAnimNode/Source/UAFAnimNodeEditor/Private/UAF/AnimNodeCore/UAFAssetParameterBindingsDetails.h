// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IPropertyTypeCustomization.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/Function.h"

class IPropertyHandle;
class IPropertyUtilities;
class UUAFRigVMAsset;
struct FBindableValueBase;

namespace UE::UAF::AnimNodeEditor
{
	// Shows the FUAFAssetParameterBindings entries under the owning property's row, rather than the struct row with the bag row nested inside it.
	// ShowOnlyInnerProperties would do the same, but custom builders (e.g. the base node rows of FUAFAnimNodeDescEx) do not honor it.
	// Reset to Default on an entry gives the entry that FUAFAssetParameterBindings::MakeDefaultEntry makes from the played asset's variable.
	class FAssetParameterBindingsDetails : public IPropertyTypeCustomization
	{
	public:
		static TSharedRef<IPropertyTypeCustomization> MakeInstance();

		// Instance metadata that an owner sets on a FUAFAssetParameterBindings handle when it authors the sub tree inputs as pose pins.
		// The customization then hides the sub tree input entries, and shows every entry otherwise.
		static const FName PinAuthoredSubTreeInputsMetaName;

		// IPropertyTypeCustomization interface
		virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils) override;
		virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& InChildBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils) override;

	private:
		// The asset that the desc holding the bindings plays, for each selected object, or null where there is none.
		TArray<const UUAFRigVMAsset*> FindPlayedAssets() const;

		// Calls InFunc with each selected value of the entry InEntryHandle and its default entry, until InFunc returns false.
		// Returns false when a selected value has no data or no default entry of the same type.
		bool ForEachEntryDefault(const TSharedPtr<IPropertyHandle>& InEntryHandle,
			TFunctionRef<bool(const FBindableValueBase& InEntry, const TInstancedStruct<FBindableValueBase>& InDefault)> InFunc) const;

		bool IsEntryResetToDefaultVisible(TSharedPtr<IPropertyHandle> InEntryHandle) const;
		void ResetEntryToDefault(TSharedPtr<IPropertyHandle> InEntryHandle) const;

		TSharedPtr<IPropertyHandle> ParametersHandle;
		TSharedPtr<IPropertyUtilities> PropertyUtilities;
	};
}
