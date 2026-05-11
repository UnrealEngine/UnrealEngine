// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicParameterStoreCustomization.h"

#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "IPropertyUtilities.h"
#include "PropertyBagDetails.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "StructUtils/PropertyBag.h"
#include "Styling/AppStyle.h"
#include "SubsonicParameterStore.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicParameterStoreCustomization"

namespace UE::Subsonic::Editor
{
	namespace SubsonicParameterStoreCustomizationPrivate
	{
		class FSubsonicParameterStoreInstanceDataDetails : public FPropertyBagInstanceDataDetails
		{
		public:
			FSubsonicParameterStoreInstanceDataDetails(
				TSharedPtr<IPropertyHandle> InStoreHandle,
				const FPropertyBagInstanceDataDetails::FConstructParams& InParams)
				: FPropertyBagInstanceDataDetails(InParams)
				, StoreHandle(InStoreHandle)
			{ }

			virtual void OnChildRowAdded(IDetailPropertyRow& ChildRow) override
			{
				// Let the base class build the name/value widgets first (rename field,
				// type selector, drag handle, warning icon, etc.).
				FPropertyBagInstanceDataDetails::OnChildRowAdded(ChildRow);

				const TSharedPtr<IPropertyHandle> ValueHandle = ChildRow.GetPropertyHandle();
				if (!ValueHandle.IsValid() || ValueHandle->GetProperty() == nullptr)
				{
					return;
				}

				FDetailWidgetDecl* const ExistingNameDecl = ChildRow.CustomNameWidget();
				FDetailWidgetDecl* const ExistingValueDecl = ChildRow.CustomValueWidget();
				if (ExistingNameDecl == nullptr || ExistingValueDecl == nullptr)
				{
					return;
				}

				const TSharedRef<SWidget> ExistingNameWidget = ExistingNameDecl->Widget;
				const TSharedRef<SWidget> ExistingValueWidget = ExistingValueDecl->Widget;

				const FName ParameterName = ValueHandle->GetProperty()->GetFName();
				const TWeakPtr<IPropertyHandle> WeakStoreHandle = StoreHandle;

				// Returns true only when EVERY edited store reports the parameter as Public.
				// In a multi-edit selection where some objects have it Public and others Private,
				// the toggle's displayed state must reflect the conservative (non-uniform → not
				// Public) reading; otherwise clicking would silently flip Private instances on
				// the way to Private and produce a no-op transaction on objects that were already
				// at the target state.
				auto IsParameterPublic = [WeakStoreHandle, ParameterName]() -> bool
				{
					const TSharedPtr<IPropertyHandle> StoreHandlePinned = WeakStoreHandle.Pin();
					if (!StoreHandlePinned.IsValid())
					{
						return false;
					}

					TArray<const void*> RawStoreData;
					StoreHandlePinned->AccessRawData(RawStoreData);
					if (RawStoreData.IsEmpty())
					{
						return false;
					}
					for (const void* RawStore : RawStoreData)
					{
						const FSubsonicParameterStore* ParameterStore =
							static_cast<const FSubsonicParameterStore*>(RawStore);
						if (ParameterStore == nullptr
							|| ParameterStore->GetParameterAccess(ParameterName) != ESubsonicParameterAccess::Public)
						{
							return false;
						}
					}
					return true;
				};

				// Re-customize the row so we can add an extension-content slot without
				// losing the base class's name/value widgets.
				ChildRow.CustomWidget(/*bShowChildren=*/true)
				.NameContent()
				.HAlign(HAlign_Fill)
				[
					ExistingNameWidget
				]
				.ValueContent()
				.HAlign(HAlign_Fill)
				[
					ExistingValueWidget
				]
				.ExtensionContent()
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ContentPadding(0)
					.IsFocusable(false)
					.ForegroundColor(FSlateColor::UseForeground())
					.ToolTipText_Lambda([IsParameterPublic]()
					{
						return IsParameterPublic()
							? LOCTEXT("ParameterIsPublic_Tooltip",
								"Parameter is public: accessible for mutation at runtime.")
							: LOCTEXT("ParameterIsPrivate_Tooltip",
								"Parameter is private: bindable at edit-time for default values only.");
					})
					.OnClicked_Lambda([WeakStoreHandle, ParameterName, IsParameterPublic]()
					{
						const TSharedPtr<IPropertyHandle> StoreHandlePinned = WeakStoreHandle.Pin();
						if (!StoreHandlePinned.IsValid())
						{
							return FReply::Handled();
						}

						FScopedTransaction Transaction(FText::Format(
							LOCTEXT("ToggleParameterAccess", "Toggle parameter '{0}' public access"),
							FText::FromName(ParameterName)));

						const TSharedPtr<IPropertyHandle> ParameterAccessHandle = StoreHandlePinned->GetChildHandle(FSubsonicParameterStore::GetParameterAccessPropertyName());
						if (ParameterAccessHandle.IsValid())
						{
							ParameterAccessHandle->NotifyPreChange();
						}

						const ESubsonicParameterAccess NewAccess = IsParameterPublic()
							? ESubsonicParameterAccess::Private
							: ESubsonicParameterAccess::Public;

						TArray<void*> RawStoreData;
						StoreHandlePinned->AccessRawData(RawStoreData);
						for (void* RawStore : RawStoreData)
						{
							if (FSubsonicParameterStore* ParameterStore =
								static_cast<FSubsonicParameterStore*>(RawStore))
							{
								ParameterStore->SetParameterAccess(ParameterName, NewAccess);
							}
						}

						if (ParameterAccessHandle.IsValid())
						{
							ParameterAccessHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
							ParameterAccessHandle->NotifyFinishedChangingProperties();
						}

						return FReply::Handled();
					})
					[
						SNew(SImage)
						.DesiredSizeOverride(FVector2D(16.f, 16.f))
						.ColorAndOpacity(FSlateColor::UseForeground())
						.Image_Lambda([IsParameterPublic]()
						{
							return FAppStyle::GetBrush(IsParameterPublic()
								? "Kismet.VariableList.ExposeForInstance"
								: "Kismet.VariableList.HideForInstance");
						})
					]
				]; // ExtensionContent
			}

		private:
			TWeakPtr<IPropertyHandle> StoreHandle;
		};
	} // namespace SubsonicParameterStoreCustomizationPrivate

	TSharedRef<IPropertyTypeCustomization> FSubsonicParameterStoreCustomization::MakeInstance()
	{
		return MakeShareable(new FSubsonicParameterStoreCustomization());
	}

	void FSubsonicParameterStoreCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils)
	{
		HeaderRow
		.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		[
			PropertyHandle->CreatePropertyValueWidget()
		];
	}

	void FSubsonicParameterStoreCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils)
	{
		using namespace SubsonicParameterStoreCustomizationPrivate;

		const TSharedPtr<IPropertyHandle> ParametersHandle = PropertyHandle->GetChildHandle(
			FSubsonicParameterStore::GetParametersPropertyName());
		if (!ParametersHandle.IsValid() || !ParametersHandle->IsValidHandle())
		{
			return;
		}

		const TSharedPtr<IPropertyUtilities> PropertyUtils = Utils.GetPropertyUtilities();

		// Mirror FPropertyBagDetails' header: surface the Add-Property button as the
		// first child row so users can still add parameters to the underlying bag.
		ChildBuilder.AddCustomRow(LOCTEXT("AddParameter", "Add Parameter"))
		.WholeRowContent()
		.HAlign(HAlign_Left)
		[
			FPropertyBagDetails::MakeAddPropertyWidget(
				ParametersHandle,
				PropertyUtils,
				EPropertyBagPropertyType::Float).ToSharedRef()
		];

		FPropertyBagInstanceDataDetails::FConstructParams InstanceParams
		{
			.BagStructProperty = ParametersHandle,
			.PropUtils = PropertyUtils,
			.bAllowContainers = true,
			.ChildRowFeatures = EPropertyBagChildRowFeatures::Default
		};

		ChildBuilder.AddCustomBuilder(MakeShared<FSubsonicParameterStoreInstanceDataDetails>(PropertyHandle, InstanceParams));
	}
} // namespace UE::Subsonic::Editor
#undef LOCTEXT_NAMESPACE
