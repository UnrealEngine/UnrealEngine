// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodeCore/UAFAssetParameterBindingsDetails.h"

#include "AnimNextRigVMAsset.h"
#include "BindableValue/UAFBindableTypes.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "IPropertyUtilities.h"
#include "PropertyBagDetails.h"
#include "PropertyHandle.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAssetParameterBindings.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasAsset.h"
#include "UObject/StructOnScope.h"

namespace UE::UAF::AnimNodeEditor
{
	namespace Private
	{
		// Shows the bag's entries, each with the reset of the owning customization.
		class FParameterBindingsBagDetails : public FPropertyBagInstanceDataDetails
		{
		public:
			FParameterBindingsBagDetails(TSharedPtr<IPropertyHandle> InBagHandle, const TSharedPtr<IPropertyUtilities>& InPropertyUtilities, bool bInFixedLayout, const FResetToDefaultOverride& InEntryReset,
				TSharedPtr<IPropertyHandle> InParametersHandle)
				: FPropertyBagInstanceDataDetails(InBagHandle, InPropertyUtilities, bInFixedLayout)
				, EntryReset(InEntryReset)
				, ParametersHandle(MoveTemp(InParametersHandle))
			{
			}

			virtual void OnChildRowAdded(IDetailPropertyRow& ChildRow) override
			{
				FPropertyBagInstanceDataDetails::OnChildRowAdded(ChildRow);
				ChildRow.OverrideResetToDefault(EntryReset);

				const TSharedPtr<IPropertyHandle> EntryHandle = ChildRow.GetPropertyHandle();
				const FProperty* EntryProperty = EntryHandle.IsValid() ? EntryHandle->GetProperty() : nullptr;
				if (EntryProperty != nullptr && IsPinAuthored(EntryProperty->GetFName()))
				{
					// Authored as a pin connection instead.
					ChildRow.Visibility(EVisibility::Collapsed);
				}
			}

		private:
			// True if the owner authors the entry InName as a pose pin, in any selected value.
			// The owner's flag is read here, when the rows are built, because the owner sets it as it adds the Parameters row.
			bool IsPinAuthored(FName InName) const
			{
				if (!ParametersHandle.IsValid() || ParametersHandle->GetInstanceMetaData(FAssetParameterBindingsDetails::PinAuthoredSubTreeInputsMetaName) == nullptr)
				{
					return false;
				}

				bool bIsSubTreeInput = false;
				ParametersHandle->EnumerateConstRawData([InName, &bIsSubTreeInput](const void* RawData, const int32, const int32) -> bool
				{
					bIsSubTreeInput = RawData != nullptr && static_cast<const FUAFAssetParameterBindings*>(RawData)->IsSubTreeInput(InName);
					return !bIsSubTreeInput;
				});
				return bIsSubTreeInput;
			}

			FResetToDefaultOverride EntryReset;

			// The FUAFAssetParameterBindings handle whose bag this shows.
			TSharedPtr<IPropertyHandle> ParametersHandle;
		};

		// The asset that the desc in InMemory plays, or null when InStruct is not a desc that plays a UAF asset.
		static const UUAFRigVMAsset* FindPlayedAsset(const UScriptStruct* InStruct, const void* InMemory)
		{
			if (InStruct == nullptr || InMemory == nullptr || !InStruct->IsChildOf(FUAFAnimNodeDesc::StaticStruct()))
			{
				return nullptr;
			}

			const IUAFAnimNodeDescHasAsset* HasAsset = UE::UAF::Cast<IUAFAnimNodeDescHasAsset>(static_cast<const FUAFAnimNodeDesc*>(InMemory));
			return HasAsset != nullptr ? ::Cast<UUAFRigVMAsset>(HasAsset->GetAsset()) : nullptr;
		}
	}

	const FName FAssetParameterBindingsDetails::PinAuthoredSubTreeInputsMetaName("PinAuthoredSubTreeInputs");

	TSharedRef<IPropertyTypeCustomization> FAssetParameterBindingsDetails::MakeInstance()
	{
		return MakeShared<FAssetParameterBindingsDetails>();
	}

	void FAssetParameterBindingsDetails::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
	{
		InHeaderRow
			.NameContent()
			[
				InPropertyHandle->CreatePropertyNameWidget()
			];
	}

	void FAssetParameterBindingsDetails::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& InChildBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils)
	{
		ParametersHandle = InPropertyHandle;
		PropertyUtilities = InCustomizationUtils.GetPropertyUtilities();

		const TSharedPtr<IPropertyHandle> BindingsHandle = InPropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FUAFAssetParameterBindings, Bindings));
		if (!BindingsHandle.IsValid())
		{
			return;
		}

		// The bag's entries become our children directly.
		// The FixedLayout meta on Bindings stops users adding or removing entries, because the layout mirrors the asset's Parameter variables.
		static const FName FixedLayoutMetaName("FixedLayout");
		const bool bFixedLayout = BindingsHandle->HasMetaData(FixedLayoutMetaName);
		const FResetToDefaultOverride EntryReset = FResetToDefaultOverride::Create(
			FIsResetToDefaultVisible::CreateSP(this, &FAssetParameterBindingsDetails::IsEntryResetToDefaultVisible),
			FResetToDefaultHandler::CreateSP(this, &FAssetParameterBindingsDetails::ResetEntryToDefault));
		InChildBuilder.AddCustomBuilder(MakeShared<Private::FParameterBindingsBagDetails>(BindingsHandle, PropertyUtilities, bFixedLayout, EntryReset, InPropertyHandle));
	}

	TArray<const UUAFRigVMAsset*> FAssetParameterBindingsDetails::FindPlayedAssets() const
	{
		TArray<const UUAFRigVMAsset*> Assets;
		if (!ParametersHandle.IsValid())
		{
			return Assets;
		}

		const TSharedPtr<IPropertyHandle> ParentHandle = ParametersHandle->GetParentHandle();
		const FProperty* ParentProperty = ParentHandle.IsValid() ? ParentHandle->GetProperty() : nullptr;
		if (const FStructProperty* ParentStructProperty = CastField<FStructProperty>(ParentProperty))
		{
			ParentHandle->EnumerateConstRawData([ParentStructProperty, &Assets](const void* RawData, const int32, const int32) -> bool
			{
				if (ParentStructProperty->Struct == FInstancedStruct::StaticStruct())
				{
					const FInstancedStruct* Instance = static_cast<const FInstancedStruct*>(RawData);
					Assets.Add(Instance != nullptr ? Private::FindPlayedAsset(Instance->GetScriptStruct(), Instance->GetMemory()) : nullptr);
				}
				else
				{
					Assets.Add(Private::FindPlayedAsset(ParentStructProperty->Struct, RawData));
				}
				return true;
			});
		}
		else if (ParentHandle.IsValid() && ParentProperty == nullptr)
		{
			// Inside an FInstancedStruct the parent row is the struct that the instance holds, which has no property.
			TArray<TSharedPtr<FStructOnScope>> OuterStructs;
			ParametersHandle->GetOuterStructs(OuterStructs);
			for (const TSharedPtr<FStructOnScope>& OuterStruct : OuterStructs)
			{
				Assets.Add(OuterStruct.IsValid() ? Private::FindPlayedAsset(::Cast<UScriptStruct>(OuterStruct->GetStruct()), OuterStruct->GetStructMemory()) : nullptr);
			}
		}
		return Assets;
	}

	bool FAssetParameterBindingsDetails::ForEachEntryDefault(const TSharedPtr<IPropertyHandle>& InEntryHandle,
		TFunctionRef<bool(const FBindableValueBase& InEntry, const TInstancedStruct<FBindableValueBase>& InDefault)> InFunc) const
	{
		const FStructProperty* EntryProperty = InEntryHandle.IsValid() ? CastField<FStructProperty>(InEntryHandle->GetProperty()) : nullptr;
		if (EntryProperty == nullptr)
		{
			return false;
		}

		const TArray<const UUAFRigVMAsset*> Assets = FindPlayedAssets();
		bool bHasAllDefaults = true;
		InEntryHandle->EnumerateConstRawData([EntryProperty, &Assets, &InFunc, &bHasAllDefaults](const void* RawData, const int32 DataIndex, const int32) -> bool
		{
			const UUAFRigVMAsset* Asset = Assets.IsValidIndex(DataIndex) ? Assets[DataIndex] : nullptr;
			const TInstancedStruct<FBindableValueBase> Default = FUAFAssetParameterBindings::MakeDefaultEntry(Asset, EntryProperty->GetFName());

			// An entry that a Refresh has yet to update holds another type than its variable.
			if (RawData == nullptr || Default.GetScriptStruct() != EntryProperty->Struct)
			{
				bHasAllDefaults = false;
				return false;
			}

			return InFunc(*static_cast<const FBindableValueBase*>(RawData), Default);
		});
		return bHasAllDefaults;
	}

	bool FAssetParameterBindingsDetails::IsEntryResetToDefaultVisible(TSharedPtr<IPropertyHandle> InEntryHandle) const
	{
		if (!InEntryHandle.IsValid() || InEntryHandle->IsEditConst())
		{
			return false;
		}

		bool bDiffersFromDefault = false;
		ForEachEntryDefault(InEntryHandle, [&bDiffersFromDefault](const FBindableValueBase& InEntry, const TInstancedStruct<FBindableValueBase>& InDefault) -> bool
		{
			bDiffersFromDefault = !InDefault.GetScriptStruct()->CompareScriptStruct(&InEntry, InDefault.GetMemory(), PPF_None);
			return !bDiffersFromDefault;
		});
		return bDiffersFromDefault;
	}

	void FAssetParameterBindingsDetails::ResetEntryToDefault(TSharedPtr<IPropertyHandle> InEntryHandle) const
	{
		TArray<FString> PerObjectValues;
		const bool bHasAllDefaults = ForEachEntryDefault(InEntryHandle, [&PerObjectValues](const FBindableValueBase&, const TInstancedStruct<FBindableValueBase>& InDefault) -> bool
		{
			// Passing the value as its own defaults writes every member, including an empty binding.
			FString& TextValue = PerObjectValues.AddDefaulted_GetRef();
			InDefault.GetScriptStruct()->ExportText(TextValue, InDefault.GetMemory(), InDefault.GetMemory(), nullptr, PPF_None, nullptr, /*bAllowNativeOverride=*/true);
			return true;
		});

		// SetPerObjectValues stops at an object without data, so write nothing rather than reset only some of the selected objects.
		if (!bHasAllDefaults)
		{
			return;
		}

		InEntryHandle->SetPerObjectValues(PerObjectValues);
		if (PropertyUtilities.IsValid())
		{
			PropertyUtilities->RequestForceRefresh();
		}
	}
}
