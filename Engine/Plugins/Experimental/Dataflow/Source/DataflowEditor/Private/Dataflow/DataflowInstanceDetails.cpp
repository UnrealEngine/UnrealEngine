// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowInstanceDetails.h"

#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowInstance.h"

#include "IDetailChildrenBuilder.h"
#include "IPropertyUtilities.h"
#include "PropertyBagDetails.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "DataflowEditor"

namespace UE::Dataflow::Private
{
	// variables details ( using FInstancedPropertyBag )
	class FVariablesDetails : public FPropertyBagInstanceDataDetails
	{
	public:
		FVariablesDetails(const TSharedPtr<IPropertyHandle> InDataflowInstanceStructProperty, const TSharedPtr<IPropertyHandle> InVariableStructProperty, const TSharedPtr<IPropertyUtilities>& InPropUtils)
			: FPropertyBagInstanceDataDetails(InVariableStructProperty, InPropUtils, /*bInFixedLayout*/ true)
			, DataflowInstanceStructProperty(InDataflowInstanceStructProperty)
		{
		}

	protected:
		struct FVariablesOverrideProvider : public IPropertyBagOverrideProvider
		{
			FVariablesOverrideProvider(FDataflowInstance& InDataflowInstance)
				: DataflowInstance(InDataflowInstance)
			{
			}

			virtual bool IsPropertyOverridden(const FGuid PropertyID) const override
			{
				return DataflowInstance.IsVariableOverridden(PropertyID);
			}

			virtual void SetPropertyOverride(const FGuid PropertyID, const bool bIsOverridden) const override
			{
				DataflowInstance.SetVariableOverridden(PropertyID, bIsOverridden);
			}

		private:
			FDataflowInstance& DataflowInstance;
		};

		virtual bool HasPropertyOverrides() const override
		{
			return true;
		}

		virtual void PreChangeOverrides() override
		{
			check(DataflowInstanceStructProperty);
			DataflowInstanceStructProperty->NotifyPreChange();
		}

		virtual void PostChangeOverrides() override
		{
			check(DataflowInstanceStructProperty);
			DataflowInstanceStructProperty->NotifyPostChange(EPropertyChangeType::ValueSet);
			DataflowInstanceStructProperty->NotifyFinishedChangingProperties();
		}

		virtual void EnumeratePropertyBags(TSharedPtr<IPropertyHandle> PropertyBagHandle, const EnumeratePropertyBagFuncRef& Func) const override
		{
			check(DataflowInstanceStructProperty);
			DataflowInstanceStructProperty->EnumerateRawData([Func](void* RawData, const int32 /*DataIndex*/, const int32 /*NumDatas*/)
				{
					if (FDataflowInstance* DataflowInstance = static_cast<FDataflowInstance*>(RawData))
					{
						if (const UDataflow* DataflowAsset = DataflowInstance->GetDataflowAsset())
						{
							const FInstancedPropertyBag& DefaultParameters = DataflowAsset->Variables;
							FInstancedPropertyBag& Parameters = DataflowInstance->GetMutableVariables();
							FVariablesOverrideProvider OverrideProvider(*DataflowInstance);
							if (!Func(DefaultParameters, Parameters, OverrideProvider))
							{
								return false;
							}
						}
					}
					return true;
				});
		}

	private:

		TSharedPtr<IPropertyHandle> DataflowInstanceStructProperty;
	};
}

///=============================================================================================================
/// 
/// FDataflowVariablesDetails
/// 
///=============================================================================================================
/// 
TSharedRef<IPropertyTypeCustomization> FDataflowInstanceDetails::MakeInstance()
{
	return MakeShareable(new FDataflowInstanceDetails);
}

void FDataflowInstanceDetails::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InStructCustomizationUtils)
{
	// default header row
	InHeaderRow
		.NameContent()
		[
			InStructPropertyHandle->CreatePropertyNameWidget()
		];
}

void FDataflowInstanceDetails::CustomizeChildren(const TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& InChildrenBuilder, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	const TSharedPtr<IPropertyHandle> VariablesPropertyHandle = InStructPropertyHandle->GetChildHandle(FDataflowInstance::GetVariablePropertyName());
	check(VariablesPropertyHandle);

	uint32 NumChildren;
	if (InStructPropertyHandle->GetNumChildren(NumChildren) == FPropertyAccess::Success)
	{
		for (uint32 Index = 0; Index < NumChildren; Index++)
		{
			TSharedPtr<IPropertyHandle> ChildProperty = InStructPropertyHandle->GetChildHandle(Index);
			if (ChildProperty && ChildProperty->GetProperty() == VariablesPropertyHandle->GetProperty())
			{
				// customize the variables property
				const TSharedRef<UE::Dataflow::Private::FVariablesDetails> VariablesDetails = MakeShareable(new  UE::Dataflow::Private::FVariablesDetails(InStructPropertyHandle, VariablesPropertyHandle, InCustomizationUtils.GetPropertyUtilities()));
				InChildrenBuilder.AddCustomBuilder(VariablesDetails);
			}
			else
			{
				// add the child property untouched
				InChildrenBuilder.AddProperty(ChildProperty.ToSharedRef());
			}
		}
	}

}

#undef LOCTEXT_NAMESPACE
