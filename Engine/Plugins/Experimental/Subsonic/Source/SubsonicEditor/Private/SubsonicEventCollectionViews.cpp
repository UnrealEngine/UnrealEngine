// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEventCollectionViews.h"

#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailPropertyRow.h"
#include "IPropertyUtilities.h"
#include "InstancedStructDetails.h"
#include "Internationalization/Internationalization.h"
#include "ScopedTransaction.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "StructUtils/StructView.h"
#include "Styling/AppStyle.h"
#include "SubsonicCollectionUtilities.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicParameterStore.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubsonicEventCollectionViews)

#define LOCTEXT_NAMESPACE "SubsonicEditor"


namespace UE::Subsonic::Editor
{
	namespace CollectionViewsPrivate
	{
		void AddActionProperties(IDetailLayoutBuilder& LayoutBuilder, IDetailCategoryBuilder& CategoryBuilder, TSharedRef<IPropertyHandleArray> ActionArrayHandle, uint32 ActionIndex, bool bEnabled)
		{
			using namespace UE::Subsonic::Core;

			static const FName ShowOnlyInnerPropertiesName(TEXT("ShowOnlyInnerProperties"));

			TSharedRef<IPropertyHandle> ActionEntryHandle = ActionArrayHandle->GetElement(ActionIndex);
			uint32 NumDefinitionChildren = 0;
			if (ActionEntryHandle->GetNumChildren(NumDefinitionChildren) != FPropertyAccess::Success)
			{
				return;
			}

			for (uint32 DefinitionChildIndex = 0; DefinitionChildIndex < NumDefinitionChildren; ++DefinitionChildIndex)
			{
				TSharedPtr<IPropertyHandle> ActionHandle = ActionEntryHandle->GetChildHandle(DefinitionChildIndex);
				if (!ActionHandle.IsValid())
				{
					continue;
				}

				// Any editable member that is not the action instanced-struct keeps the default single-row layout.
				const FStructProperty* ActionStructProperty = CastField<FStructProperty>(ActionHandle->GetProperty());
				if (ActionStructProperty == nullptr || ActionStructProperty->Struct != FInstancedStruct::StaticStruct())
				{
					const FName FallbackCategory = ActionHandle->GetDefaultCategoryName();
					IDetailPropertyRow& FallbackRow = FallbackCategory.IsNone() ? CategoryBuilder.AddProperty(ActionHandle.ToSharedRef()) : LayoutBuilder.EditCategory(FallbackCategory).AddProperty(ActionHandle.ToSharedRef());
					FallbackRow.IsEnabled(bEnabled);
					continue;
				}

				// Render the selected action's own fields directly into the inspector's own category, dropping
				// the instanced-struct type row, the concrete action's struct-type group, and the action's
				// "Actions" category grouping, so the inspector reads straight from the action contents down. A
				// member marked ShowOnlyInnerProperties (a modifier-action shell's embedded modifier) is
				// flattened one level so its fields sit alongside the action's identifier and access rows rather
				// than behind an expander. Each field auto-expands.
				auto AddActionFieldRow = [&CategoryBuilder, bEnabled](const TSharedPtr<IPropertyHandle>& FieldHandle)
				{
					if (!FieldHandle.IsValid())
					{
						return;
					}
					IDetailPropertyRow& FieldRow = CategoryBuilder.AddProperty(FieldHandle.ToSharedRef());
					FieldRow.IsEnabled(bEnabled);
					FieldRow.ShouldAutoExpand(true);
				};

				TSharedRef<FInstancedStructProvider> ActionStructProvider = MakeShared<FInstancedStructProvider>(ActionHandle);
				ActionHandle->RemoveChildren();
				TArray<TSharedPtr<IPropertyHandle>> ActionMemberHandles = ActionHandle->AddChildStructure(ActionStructProvider);

				TArray<TSharedPtr<IPropertyHandle>> FlattenedShellHandles;
				for (const TSharedPtr<IPropertyHandle>& MemberHandle : ActionMemberHandles)
				{
					if (!MemberHandle.IsValid())
					{
						continue;
					}

					const FProperty* MemberProperty = MemberHandle->GetProperty();
					if (MemberProperty != nullptr && MemberProperty->HasMetaData(ShowOnlyInnerPropertiesName))
					{
						uint32 NumShellInner = 0;
						if (MemberHandle->GetNumChildren(NumShellInner) == FPropertyAccess::Success)
						{
							for (uint32 ShellInnerIndex = 0; ShellInnerIndex < NumShellInner; ++ShellInnerIndex)
							{
								FlattenedShellHandles.Add(MemberHandle->GetChildHandle(ShellInnerIndex));
							}
						}
						continue;
					}

					AddActionFieldRow(MemberHandle);
				}

				for (const TSharedPtr<IPropertyHandle>& FlattenedHandle : FlattenedShellHandles)
				{
					AddActionFieldRow(FlattenedHandle);
				}
			}
		}

		TSharedPtr<IPropertyHandle> GetEventHandleMatchingName(TSharedRef<IPropertyHandleMap> EventMapHandle, uint32 Index, FName Name)
		{
			using namespace UE::Subsonic::Core;

			TSharedRef<IPropertyHandle> EventEntryHandle = EventMapHandle->GetElement(Index);
			if (TSharedPtr<IPropertyHandle> EventKeyHandle = EventEntryHandle->GetKeyHandle(); EventKeyHandle.IsValid())
			{
				FName EventName;
				if (EventKeyHandle->GetValue(EventName) == FPropertyAccess::Success
					&& EventName == Name)
				{
					return EventEntryHandle;
				}
			}

			return { };
		}

		// Display text for an inherited parameter's value type, shown on its read-only row.
		FText GetParameterTypeText(const FPropertyBagPropertyDesc& Desc)
		{
			if (const UEnum* TypeEnum = StaticEnum<EPropertyBagPropertyType>())
			{
				return TypeEnum->GetDisplayNameTextByValue(static_cast<int64>(Desc.ValueType));
			}

			return FText::GetEmpty();
		}

		// First effective ancestor store that defines ParameterName, or nullptr. Sources the
		// descriptor + value when overriding an inherited collection parameter into local storage.
		const UE::Subsonic::FSubsonicParameterStore* FindInheritedParameterSource(const UE::Subsonic::Core::FSubsonicEventCollectionDefinition& Definition, FName ParameterName)
		{
			for (const UE::Subsonic::Core::FSubsonicEventCollectionDefinition* Ancestor : Definition.GetEffectiveAncestors())
			{
				if (Ancestor && Ancestor->GetParameters().FindPropertyDescByName(ParameterName))
				{
					return &Ancestor->GetParameters();
				}
			}

			return nullptr;
		}

		// Builds an FStructOnScope copy of a parameter store's bag value so an individual inherited
		// parameter can be bound as a disabled property row. A property bag stores its value as an
		// FInstancedStruct whose dynamic UPropertyBag layout is NOT exposed through the bag handle's
		// child handles, so the inherited value is bound via an external structure copy
		// (IDetailLayoutBuilder::AddStructurePropertyData), which surfaces each parameter as a real
		// typed property handle. Returns nullptr if the store has no bag value.
		TSharedPtr<FStructOnScope> MakeParameterStoreStructScope(const UE::Subsonic::FSubsonicParameterStore& Store)
		{
			const FConstStructView BagView = Store.GetConstParameters().GetValue();
			const UScriptStruct* BagStruct = BagView.GetScriptStruct();
			if (!BagStruct || !BagView.GetMemory())
			{
				return nullptr;
			}

			TSharedRef<FStructOnScope> Scope = MakeShared<FStructOnScope>(BagStruct);
			BagStruct->CopyScriptStruct(Scope->GetStructMemory(), BagView.GetMemory());
			return Scope;
		}

		// Adds the handle-driven property rows for the View's selection (event row or a selected action),
		// bound to OwningObject -- this collection for a local selection, or the authoring ancestor
		// collection for an inherited one. Rows are disabled when bEnabled is false, so an inherited
		// selection renders the same widgets as a local one, just non-interactive. Auto-audition is added
		// separately (it is no longer a child property of FSubsonicEvent).
		void AddEventDetailRows(IDetailLayoutBuilder& LayoutBuilder, IDetailCategoryBuilder& CategoryBuilder, UObject& OwningObject, const USubsonicEventTreeDetailsView& View, bool bEnabled)
		{
			using namespace UE::Subsonic::Core;

			TSharedPtr<IPropertyHandle> DefinitionHandle = LayoutBuilder.AddObjectPropertyData(TArray<UObject*> { &OwningObject }, USubsonicEventCollection::GetDefinitionPropertyName());
			if (!DefinitionHandle.IsValid())
			{
				return;
			}

			TSharedPtr<IPropertyHandle> EventsHandle = DefinitionHandle->GetChildHandle(FSubsonicEventCollectionDefinition::GetEventsPropertyName());
			TSharedPtr<IPropertyHandleMap> EventMapHandle = EventsHandle.IsValid() ? EventsHandle->AsMap() : nullptr;
			if (!EventMapHandle.IsValid())
			{
				return;
			}

			uint32 NumEvents = 0;
			if (EventMapHandle->GetNumElements(NumEvents) != FPropertyAccess::Success)
			{
				return;
			}

			const FName ActionCollectionPropertyName = FSubsonicEvent::GetActionCollectionPropertyName();
			for (uint32 EventIndex = 0; EventIndex < NumEvents; ++EventIndex)
			{
				TSharedPtr<IPropertyHandle> EventHandle = GetEventHandleMatchingName(EventMapHandle.ToSharedRef(), EventIndex, View.Event);
				if (!EventHandle.IsValid())
				{
					continue;
				}

				// Event properties (View.ActionIndex < 0): every child except the action collection
				// (auto-audition is no longer a child and is added by AddAutoAuditionRow).
				if (View.ActionIndex < 0)
				{
					uint32 NumChildren = 0;
					EventHandle->GetNumChildren(NumChildren);
					for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
					{
						if (TSharedPtr<IPropertyHandle> ChildHandle = EventHandle->GetChildHandle(ChildIndex))
						{
							if (FProperty* Property = ChildHandle->GetProperty(); Property && Property->GetFName() != ActionCollectionPropertyName)
							{
								const FName Category = ChildHandle->GetDefaultCategoryName();
								IDetailPropertyRow& Row = Category.IsNone() ? CategoryBuilder.AddProperty(ChildHandle) : LayoutBuilder.EditCategory(Category).AddProperty(ChildHandle);
								Row.IsEnabled(bEnabled);
							}
						}
					}
				}
				// Selected action properties.
				else
				{
					if (TSharedPtr<IPropertyHandle> ActionCollectionHandle = EventHandle->GetChildHandle(ActionCollectionPropertyName, false /* bRecurse */))
					{
						if (TSharedPtr<IPropertyHandleArray> ArrayHandle = ActionCollectionHandle->AsArray())
						{
							uint32 NumActions = 0;
							if (ArrayHandle->GetNumElements(NumActions) == FPropertyAccess::Success && static_cast<int32>(NumActions) > View.ActionIndex)
							{
								AddActionProperties(LayoutBuilder, CategoryBuilder, ArrayHandle.ToSharedRef(), View.ActionIndex, bEnabled);
							}
						}
					}
				}

				return;
			}
		}

		// Adds a custom Auto-Audition checkbox for an event selection. Auto-audition lives in the
		// definition's EventMetadata sidecar (not on FSubsonicEvent), so it is not a handle-driven row.
		// As a per-collection editor preference the checkbox stays editable for both local and inherited
		// events; it is disabled only for Private events, which cannot auto-audition (the audition pass
		// fires Public events only). A Private event still shows the row, unchecked, so the Inspector
		// consistently surfaces Access, Auto-Audition and Parameters.
		void AddAutoAuditionRow(IDetailCategoryBuilder& CategoryBuilder, USubsonicEventCollection& Collection, FName EventName, bool bEnabled)
		{
			using namespace UE::Subsonic::Core;

			const FSubsonicEvent* EffectiveEvent = Collection.GetDefinition().FindEffectiveEvent(EventName);
			if (!EffectiveEvent)
			{
				return;
			}

			const bool bRowEnabled = bEnabled && EffectiveEvent->GetAccess() == ESubsonicMemberAccess::Public;

			USubsonicEventCollection* CollectionPtr = &Collection;
			CategoryBuilder.AddCustomRow(LOCTEXT("AutoAuditionRow_Filter", "Auto Audition"))
			.NameContent()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("AutoAuditionRow_Label", "Auto Audition"))
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.ColorAndOpacity(bRowEnabled ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground())
			]
			.ValueContent()
			[
				SNew(SCheckBox)
				.IsEnabled(bRowEnabled)
				.IsChecked_Lambda([CollectionPtr, EventName]()
				{
					return CollectionPtr->GetDefinition().GetAutoAudition(EventName) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([CollectionPtr, EventName](ECheckBoxState NewState)
				{
					FScopedTransaction Transaction(LOCTEXT("ToggleAutoAuditionInspector", "Toggle event auto audition"));
					CollectionPtr->Modify();
					CollectionPtr->GetMutableDefinition().SetAutoAudition(EventName, NewState == ECheckBoxState::Checked);
				})
			];
		}
	} // ViewsPrivate

	void FCollectionVariablesDetailCustomization::CustomizeDetails(IDetailLayoutBuilder& LayoutBuilder)
	{
		using namespace UE::Subsonic::Core;

		if (USubsonicEventCollectionViewBase* View = GetViewFromBuilder(LayoutBuilder))
		{
			// Inheritance: surface the collection's parent references at the top of the Parameters tab so
			// designers can compose collections. The nested CollectionReferences property is reached
			// through the embedded CollectionDefinition; cycle-creating edits are rejected by
			// USubsonicEventCollection::PostEditChangeChainProperty.
			const FName ReferencesPropertyName = FSubsonicEventCollectionDefinition::GetCollectionReferencesPropertyName();
			if (TSharedPtr<IPropertyHandle> ReferencesHandle = CacheCollectionPropertyHandle(LayoutBuilder, *View, ReferencesPropertyName))
			{
				IDetailCategoryBuilder& ReferencesCategory = LayoutBuilder.EditCategory("References", LOCTEXT("ReferencesCategory_DisplayName", "References"));
				ReferencesCategory.InitiallyCollapsed(false);
				ReferencesCategory.AddProperty(ReferencesHandle);
			}

			const FName ParametersPropertyName = FSubsonicEventCollectionDefinition::GetParametersPropertyName();
			TSharedPtr<IPropertyHandle> ChildHandle = CacheCollectionPropertyHandle(LayoutBuilder, *View, ParametersPropertyName);
			if (ChildHandle.IsValid())
			{
				const FText CategoryDisplayName = HeaderName.IsEmptyOrWhitespace() ? FText::FromName(ParametersPropertyName) : HeaderName;
				IDetailCategoryBuilder& CategoryBuilder = LayoutBuilder.EditCategory(ParametersPropertyName, CategoryDisplayName);
				CategoryBuilder.InitiallyCollapsed(false);

				const FName Category = ChildHandle->GetDefaultCategoryName();
				Category.IsNone() ? CategoryBuilder.AddProperty(ChildHandle) : LayoutBuilder.EditCategory(Category).AddProperty(ChildHandle);
			}

			// Inherited collection parameters are not present in the local bag handle above. Add a row per
			// inherited parameter that mirrors the authoring ancestor's real value, disabled, with a lock
			// button that overrides it into local storage (after which it renders as a normal editable bag
			// entry). Local and overridden params are rendered by the bag handle; reverting an overridden
			// param uses the bag's native remove affordance.
			if (USubsonicEventCollection* Collection = View->GetCollection())
			{
				IDetailCategoryBuilder& CategoryBuilder = LayoutBuilder.EditCategory(FSubsonicEventCollectionDefinition::GetParametersPropertyName());
				const TSharedRef<IPropertyUtilities> PropertyUtilities = LayoutBuilder.GetPropertyUtilities();

				// One external structure copy per authoring ancestor store, reused across its parameters so a
				// shared base is only copied once.
				TMap<const UE::Subsonic::FSubsonicParameterStore*, TSharedPtr<FStructOnScope>> AncestorParameterScopes;

				Collection->GetDefinition().ForEachEffectiveParameter([&LayoutBuilder, &CategoryBuilder, &AncestorParameterScopes, Collection, PropertyUtilities]
					(const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess /*Access*/, bool bIsInherited, const FEventCollectionAncestorMetadata&)
				{
					if (!bIsInherited)
					{
						return;
					}

					const FName ParameterName = Desc.Name;
					const FText ParameterText = FText::FromName(ParameterName);

					// Bind the inherited parameter's real value, disabled, from a copy of the authoring
					// ancestor's parameter bag; fall back to a value-type label if it cannot be resolved.
					TSharedPtr<IPropertyHandle> InheritedValueHandle;
					if (const UE::Subsonic::FSubsonicParameterStore* SourceStore = CollectionViewsPrivate::FindInheritedParameterSource(Collection->GetDefinition(), ParameterName))
					{
						TSharedPtr<FStructOnScope>& Scope = AncestorParameterScopes.FindOrAdd(SourceStore);
						if (!Scope.IsValid())
						{
							Scope = CollectionViewsPrivate::MakeParameterStoreStructScope(*SourceStore);
						}
						if (Scope.IsValid())
						{
							InheritedValueHandle = LayoutBuilder.AddStructurePropertyData(Scope, ParameterName);
						}
					}

					TSharedRef<SWidget> ValueWidget = SNullWidget::NullWidget;
					if (InheritedValueHandle.IsValid())
					{
						ValueWidget =
							SNew(SBox)
							.IsEnabled(false)
							[
								InheritedValueHandle->CreatePropertyValueWidget(false /* bDisplayDefaultPropertyButtons */)
							];
					}
					else
					{
						ValueWidget =
							SNew(STextBlock)
							.Text(CollectionViewsPrivate::GetParameterTypeText(Desc))
							.Font(IDetailLayoutBuilder::GetDetailFont())
							.ColorAndOpacity(FSlateColor::UseSubduedForeground());
					}

					CategoryBuilder.AddCustomRow(ParameterText)
					.NameContent()
					[
						SNew(STextBlock)
						.Text(ParameterText)
						.Font(IDetailLayoutBuilder::GetDetailFont())
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					]
					.ValueContent()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						.VAlign(VAlign_Center)
						[
							ValueWidget
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(4.f, 0.f, 0.f, 0.f)
						[
							SNew(SButton)
							.ButtonStyle(FAppStyle::Get(), "SimpleButton")
							.ToolTipText(FText::Format(LOCTEXT("OverrideParamToolTip_Format", "Override inherited parameter '{0}' to edit it locally"), ParameterText))
							.ContentPadding(0)
							.IsFocusable(false)
							.OnClicked_Lambda([Collection, ParameterName, PropertyUtilities]()
							{
								{
									FScopedTransaction Transaction(LOCTEXT("OverrideParamDesc", "Override inherited parameter"));
									Collection->Modify();
									FSubsonicEventCollectionDefinition& MutableDefinition = Collection->GetMutableDefinition();
									if (const UE::Subsonic::FSubsonicParameterStore* Source = CollectionViewsPrivate::FindInheritedParameterSource(MutableDefinition, ParameterName))
									{
										CollectionUtilities::CopyParameterInto(MutableDefinition.GetMutableParameters(), *Source, ParameterName);
									}
								}
								PropertyUtilities->ForceRefresh();
								return FReply::Handled();
							})
							[
								SNew(SImage)
								.Image(FAppStyle::GetBrush(TEXT("DetailsView.OverrideNone")))
								.ColorAndOpacity(FSlateColor::UseForeground())
							]
						]
					];
				});
			}
		}
	}

	TSharedPtr<IPropertyHandle> FCollectionPropertyCustomizationBase::CacheCollectionPropertyHandle(
		IDetailLayoutBuilder& LayoutBuilder,
		USubsonicEventCollectionViewBase& View,
		FName ChildPropertyName)
	{
		if (USubsonicEventCollection* ViewCollection = View.GetCollection())
		{
			TSharedPtr<IPropertyHandle> DefinitionHandle = LayoutBuilder.AddObjectPropertyData(
				TArray<UObject*> { ViewCollection },
				USubsonicEventCollection::GetDefinitionPropertyName());

			if (DefinitionHandle.IsValid())
			{
				return DefinitionHandle->GetChildHandle(ChildPropertyName);
			}
		}

		return { };
	}

	USubsonicEventCollectionViewBase* FCollectionPropertyCustomizationBase::GetViewFromBuilder(IDetailLayoutBuilder& LayoutBuilder)
	{
		// Only supports modifying a single collection view at a time
		TArray<TWeakObjectPtr<UObject>> Objects;
		LayoutBuilder.GetObjectsBeingCustomized(Objects);
		if (Objects.Num() == 1 && Objects.Last().IsValid())
		{
			return CastChecked<USubsonicEventCollectionViewBase>(Objects.Last());
		}

		return nullptr;
	}

	FCollectionVariablesDetailCustomization::FCollectionVariablesDetailCustomization()
	{
		HeaderName = LOCTEXT("VariablesDetails_DisplayName", "Variables");
	}

	FEventTreeSelectionDetailCustomization::FEventTreeSelectionDetailCustomization()
	{
		HeaderName = LOCTEXT("EventTreeDetails_DisplayName", "Details");
	}

	void FEventTreeSelectionDetailCustomization::CustomizeDetails(IDetailLayoutBuilder& LayoutBuilder)
	{
		using namespace UE::Subsonic::Core;

		USubsonicEventTreeDetailsView* View = Cast<USubsonicEventTreeDetailsView>(GetViewFromBuilder(LayoutBuilder));
		if (!View)
		{
			return;
		}

		USubsonicEventCollection* Collection = View->GetCollection();
		if (!Collection)
		{
			return;
		}

		if (!Collection->GetDefinition().FindEffectiveEvent(View->Event))
		{
			return;
		}

		const FText CategoryDisplayName = HeaderName.IsEmptyOrWhitespace() ? FText::FromName(FSubsonicEventCollectionDefinition::GetEventsPropertyName()) : HeaderName;
		IDetailCategoryBuilder& CategoryBuilder = LayoutBuilder.EditCategory(FSubsonicEventCollectionDefinition::GetEventsPropertyName(), CategoryDisplayName);
		CategoryBuilder.InitiallyCollapsed(false);

		const bool bIsLocal = Collection->GetDefinition().GetEvents().Contains(View->Event);
		if (bIsLocal)
		{
			// Local selection: handle-driven rows bound to this collection's own data, editable.
			CollectionViewsPrivate::AddEventDetailRows(LayoutBuilder, CategoryBuilder, *Collection, *View, /*bEnabled=*/true);
		}
		else if (UObject* SourceObject = Collection->GetDefinition().FindEffectiveEventSourceObject(View->Event))
		{
			// Inherited selection: the event / action lives in an ancestor asset. Bind the same property
			// handles into that authoring collection and render them disabled, so an inherited row looks
			// exactly like a local one but is non-interactive. Override it in the Event Tree to edit.
			CollectionViewsPrivate::AddEventDetailRows(LayoutBuilder, CategoryBuilder, *SourceObject, *View, /*bEnabled=*/false);
		}

		// Auto-audition is no longer a child of FSubsonicEvent, so add it as a custom checkbox for an
		// event-row selection. It is a per-collection editor preference, editable for any Public event
		// (local or inherited) and disabled only for Private events (handled inside AddAutoAuditionRow).
		if (View->ActionIndex < 0)
		{
			CollectionViewsPrivate::AddAutoAuditionRow(CategoryBuilder, *Collection, View->Event, /*bEnabled=*/true);
		}
	}
} // namespace UE::Subsonic::Editor
#undef LOCTEXT_NAMESPACE // "SubsonicEditor"
