// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "SubsonicCollectionUtilities.h"
#include "SubsonicDataStoreHandle.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicEventCollectionViews.h"
#include "SubsonicParameterStore.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicParameterStoreCustomization"

namespace UE::Subsonic::Editor
{
	namespace SubsonicParameterStoreCustomizationPrivate
	{
		// "NewProperty", or NewProperty_N with the lowest number no entry of PropertyDescs holds, as the property bag's
		// own add button names a new property. With Definition set, the name also skips what holds a name there, such as
		// an inherited audio handle, which a new parameter would otherwise shadow.
		FName MakeNewParameterName(TConstArrayView<FPropertyBagPropertyDesc> PropertyDescs, const Core::FSubsonicEventCollectionDefinition* Definition)
		{
			auto IsTaken = [PropertyDescs, Definition](FName Candidate)
			{
				const bool bIsInStore = PropertyDescs.ContainsByPredicate([Candidate](const FPropertyBagPropertyDesc& Desc)
				{
					return Desc.Name == Candidate;
				});
				return bIsInStore || (Definition && Core::CollectionUtilities::FindNameInUse(*Definition, Candidate).IsSet());
			};

			FName Candidate(TEXT("NewProperty"));
			for (int32 Number = 1; IsTaken(Candidate); ++Number)
			{
				Candidate = FName(*FString::Printf(TEXT("NewProperty_%d"), Number));
			}
			return Candidate;
		}

		// The collection whose own parameters StoreHandle edits, or null for any other store, such as an event's.
		const USubsonicEventCollection* FindCollectionOfStore(const IPropertyHandle& StoreHandle)
		{
			const TSharedPtr<IPropertyHandle> ParentHandle = StoreHandle.GetParentHandle();
			const FStructProperty* ParentProperty = ParentHandle.IsValid() ? CastField<FStructProperty>(ParentHandle->GetProperty()) : nullptr;
			if (!ParentProperty || ParentProperty->Struct != Core::FSubsonicEventCollectionDefinition::StaticStruct())
			{
				return nullptr;
			}

			TArray<UObject*> OuterObjects;
			StoreHandle.GetOuterObjects(OuterObjects);
			return OuterObjects.Num() == 1 ? Cast<USubsonicEventCollection>(OuterObjects[0]) : nullptr;
		}

		class FSubsonicParameterStoreInstanceDataDetails : public FPropertyBagInstanceDataDetails
		{
		public:
			FSubsonicParameterStoreInstanceDataDetails(
				TSharedPtr<IPropertyHandle> InStoreHandle,
				const FPropertyBagInstanceDataDetails::FConstructParams& InParams)
				: FPropertyBagInstanceDataDetails(InParams)
				, StoreHandle(InStoreHandle)
			{
				if (const USubsonicEventCollection* Collection = InStoreHandle.IsValid() ? FindCollectionOfStore(*InStoreHandle) : nullptr)
				{
					Diagnostics = CollectParameterDiagnostics(*Collection);
				}
			}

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

				// Returns true only when EVERY edited store reports the parameter as 'Public'
				// (true only with all reporting to support multi-edit).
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
							|| ParameterStore->GetMemberAccess(ParameterName) != ESubsonicMemberAccess::Public)
						{
							return false;
						}
					}
					return true;
				};

				const FRowDiagnostic* Diagnostic = Diagnostics.Find(ParameterName);
				const TSharedRef<SWidget> DiagnosticWidget = Diagnostic ? MakeDiagnosticIcon(*Diagnostic) : SNullWidget::NullWidget;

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
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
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

							const ESubsonicMemberAccess NewAccess = IsParameterPublic()
								? ESubsonicMemberAccess::Private
								: ESubsonicMemberAccess::Public;

							TArray<void*> RawStoreData;
							StoreHandlePinned->AccessRawData(RawStoreData);
							for (void* RawStore : RawStoreData)
							{
								if (FSubsonicParameterStore* ParameterStore =
									static_cast<FSubsonicParameterStore*>(RawStore))
								{
									ParameterStore->SetMemberAccess(ParameterName, NewAccess);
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
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.f, 0.f, 0.f, 0.f)
					[
						DiagnosticWidget
					]
				]; // ExtensionContent
			}

		protected:
			virtual void AddChildRow(IDetailChildrenBuilder& ChildBuilder, TSharedPtr<IPropertyHandle> ChildHandle, IDetailGroup* PropertyGroup) override
			{
				// Names are collection parameters too, but the Variables tab lists them under their handle type instead (see
				// SubsonicDataStoreHandle.h). They get no row rather than a collapsed one: rows that are all collapsed hide
				// their category, and the Parameters category's add button with it.
				const FStructProperty* ChildStructProperty = ChildHandle.IsValid() ? CastField<FStructProperty>(ChildHandle->GetProperty()) : nullptr;
				if (ChildStructProperty && Core::DataStoreNames::IsAudioHandleType(ChildStructProperty->Struct))
				{
					return;
				}

				FPropertyBagInstanceDataDetails::AddChildRow(ChildBuilder, ChildHandle, PropertyGroup);
			}

		private:
			TWeakPtr<IPropertyHandle> StoreHandle;

			// The findings about each of the collection's own parameters, when the store is its parameters.
			TMap<FName, FRowDiagnostic> Diagnostics;
		};
	} // namespace SubsonicParameterStoreCustomizationPrivate

	TSharedPtr<SWidget> MakeParameterStoreButtons(const TSharedRef<IPropertyHandle>& StoreHandle)
	{
		const TSharedPtr<IPropertyHandle> ParametersHandle = StoreHandle->GetChildHandle(FSubsonicParameterStore::GetParametersPropertyName());
		if (!ParametersHandle.IsValid() || !ParametersHandle->IsValidHandle())
		{
			return nullptr;
		}

		// Disabled while several collections are edited at once: the engine hands the buttons one list for all of them,
		// empty when their parameters differ, so Remove All would drop every audio handle, and Add couldn't check each
		// collection's event names.
		TArray<UObject*> OuterObjects;
		StoreHandle->GetOuterObjects(OuterObjects);
		const bool bEditsOneObject = OuterObjects.Num() <= 1;

		// The property bag's own add and remove-all buttons (see FPropertyBagDetails::MakeAddPropertyWidget), except that
		// remove-all keeps the audio handle entries, which the collection's actions bind and the rows don't show.
		return SNew(SHorizontalBox)
			.IsEnabled(bEditsOneObject)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Center)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ToolTipText(bEditsOneObject
					? LOCTEXT("AddProperty_Tooltip", "Add new property")
					: LOCTEXT("AddPropertyMultipleObjects_Tooltip", "Add a property to one collection at a time"))
				.OnClicked_Lambda([StoreHandle, ParametersHandle]()
				{
					const USubsonicEventCollection* Collection = SubsonicParameterStoreCustomizationPrivate::FindCollectionOfStore(*StoreHandle);
					const Core::FSubsonicEventCollectionDefinition* Definition = Collection ? &Collection->GetDefinition() : nullptr;
					UE::StructUtils::ApplyChangesToPropertyDescs(LOCTEXT("OnPropertyAdded", "Add Property"), ParametersHandle, [Definition](TArray<FPropertyBagPropertyDesc>& PropertyDescs)
					{
						PropertyDescs.Emplace(SubsonicParameterStoreCustomizationPrivate::MakeNewParameterName(PropertyDescs, Definition), EPropertyBagPropertyType::Float);
					});
					return FReply::Handled();
				})
				.Content()
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.PlusCircle"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(FMargin(0.0f, 0.0f, 4.0f, 0.0f))
			[
				PropertyCustomizationHelpers::MakeEmptyButton(FSimpleDelegate::CreateLambda([ParametersHandle]()
				{
					UE::StructUtils::ApplyChangesToPropertyDescs(LOCTEXT("OnRemoveAllProperties", "Remove all Properties"), ParametersHandle, [](TArray<FPropertyBagPropertyDesc>& PropertyDescs)
					{
						PropertyDescs.RemoveAll([](const FPropertyBagPropertyDesc& Desc)
						{
							return !Core::DataStoreNames::IsAudioHandleParameter(Desc);
						});
					});
				}), bEditsOneObject
					? LOCTEXT("OnRemoveAllProperties", "Remove all Properties")
					: LOCTEXT("RemoveAllPropertiesMultipleObjects_Tooltip", "Remove the properties of one collection at a time"))
			];
	}

	TSharedPtr<IDetailCustomNodeBuilder> MakeParameterStoreRows(const TSharedRef<IPropertyHandle>& StoreHandle, const TSharedPtr<IPropertyUtilities>& PropertyUtilities)
	{
		using namespace SubsonicParameterStoreCustomizationPrivate;

		const TSharedPtr<IPropertyHandle> ParametersHandle = StoreHandle->GetChildHandle(FSubsonicParameterStore::GetParametersPropertyName());
		if (!ParametersHandle.IsValid() || !ParametersHandle->IsValidHandle())
		{
			return nullptr;
		}

		FPropertyBagInstanceDataDetails::FConstructParams InstanceParams
		{
			.BagStructProperty = ParametersHandle,
			.PropUtils = PropertyUtilities,
			.bAllowContainers = true,
			.ChildRowFeatures = EPropertyBagChildRowFeatures::Default
		};

		return MakeShared<FSubsonicParameterStoreInstanceDataDetails>(StoreHandle, InstanceParams);
	}

	TSharedRef<IPropertyTypeCustomization> FSubsonicParameterStoreCustomization::MakeInstance()
	{
		return MakeShareable(new FSubsonicParameterStoreCustomization());
	}

	void FSubsonicParameterStoreCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils)
	{
		// Place the property-bag Add/Remove-All buttons directly on the struct's
		// header row (mirroring FPropertyBagDetails::CustomizeHeader) so they sit
		// next to the struct name instead of taking up a dedicated child row.
		TSharedRef<SHorizontalBox> ValueWidget = SNew(SHorizontalBox);
		if (const TSharedPtr<SWidget> StoreButtons = MakeParameterStoreButtons(PropertyHandle))
		{
			ValueWidget->AddSlot()
				.AutoWidth()
				[
					StoreButtons.ToSharedRef()
				];
		}

		HeaderRow
		.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.VAlign(VAlign_Center)
		[
			ValueWidget
		];
	}

	void FSubsonicParameterStoreCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils)
	{
		if (const TSharedPtr<IDetailCustomNodeBuilder> StoreRows = MakeParameterStoreRows(PropertyHandle, Utils.GetPropertyUtilities()))
		{
			ChildBuilder.AddCustomBuilder(StoreRows.ToSharedRef());
		}
	}
} // namespace UE::Subsonic::Editor
#undef LOCTEXT_NAMESPACE
