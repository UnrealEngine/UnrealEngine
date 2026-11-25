// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEventCollectionViews.h"

#include "Containers/ArrayView.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "Framework/Commands/UIAction.h"
#include "IDetailCustomNodeBuilder.h"
#include "IDetailPropertyRow.h"
#include "IPropertyUtilities.h"
#include "InstancedStructDetails.h"
#include "Internationalization/Internationalization.h"
#include "Layout/Visibility.h"
#include "Misc/Attribute.h"
#include "PropertyHandle.h"
#include "SSubsonicAudioObjectRow.h"
#include "SSubsonicAudioObjectTags.h"
#include "ScopedTransaction.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "StructUtils/StructView.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/StyleColors.h"
#include "SubsonicAudioHandleTypes.h"
#include "SubsonicCollectionUtilities.h"
#include "SubsonicDataStoreHandle.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicEditorUserSettings.h"
#include "SubsonicGeneratorSourceContextCustomization.h"
#include "SubsonicParameterStore.h"
#include "SubsonicParameterStoreCustomization.h"
#include "SubsonicPlayActionEventViewCustomization.h"
#include "SubsonicSoundContainer.h"
#include "Textures/SlateIcon.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubsonicEventCollectionViews)

#define LOCTEXT_NAMESPACE "SubsonicEditor"


namespace UE::Subsonic::Editor
{
	void FRowDiagnostic::Add(const Core::Validation::FSubsonicDataValidationContext& Finding)
	{
		if (Finding.Severity > Severity)
		{
			Severity = Finding.Severity;
		}

		if (!Finding.Message.IsEmpty())
		{
			Message = Message.IsEmpty()
				? Finding.Message
				: FText::Format(LOCTEXT("RowDiagnosticMessageJoin", "{0}\n{1}"), Message, Finding.Message);
		}
	}

	bool FRowDiagnostic::operator==(const FRowDiagnostic& Other) const
	{
		return Severity == Other.Severity && Message.ToString().Equals(Other.Message.ToString(), ESearchCase::CaseSensitive);
	}

	TMap<FName, FRowDiagnostic> CollectParameterDiagnostics(const USubsonicEventCollection& Collection)
	{
		using namespace Core::Validation;

		FPassContext PassContext;
		PassContext.bCheckInheritance = true;

		TArray<FSubsonicDataValidationContext> Findings;
		ValidateDefinition(Collection.GetDefinition(), PassContext, Findings);

		TMap<FName, FRowDiagnostic> Diagnostics;
		for (const FSubsonicDataValidationContext& Finding : Findings)
		{
			// An action's finding can name a parameter of its own, such as one a Delay Event forwards, and stays on the
			// action's row. So does an event's finding about a parameter of its own, which can share a collection
			// parameter's name. A namespace clash names an event and the collection parameter of its name, and shows on both.
			const bool bIsEventFinding = !Finding.EventName.IsNone() && Finding.ProducerId != Core::Validation::NamespaceProducerId;
			if (Finding.Severity != ESeverity::Info && !Finding.ParameterName.IsNone() && Finding.ActionIndex == INDEX_NONE && !bIsEventFinding)
			{
				Diagnostics.FindOrAdd(Finding.ParameterName).Add(Finding);
			}
		}

		return Diagnostics;
	}

	TSharedRef<SWidget> MakeDiagnosticIcon(const FRowDiagnostic& Diagnostic)
	{
		const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
		const FSlateBrush* AlertBrush = SubsonicStyle ? SubsonicStyle->GetBrush("SubsonicEditor.Alert.Triangle") : nullptr;
		const FSlateColor Color = Diagnostic.Severity == Core::Validation::ESeverity::Error
			? FSlateColor(FStyleColors::Error)
			: (SubsonicStyle ? FSlateColor(SubsonicStyle->GetColor("SubsonicEditor.Color.Warning")) : FSlateColor(FStyleColors::Warning));

		return SNew(SImage)
			.DesiredSizeOverride(FVector2D(16.f, 16.f))
			.Image(AlertBrush ? AlertBrush : FAppStyle::GetBrush("Icons.Warning"))
			.ColorAndOpacity(Color)
			.ToolTipText(Diagnostic.Message);
	}

	namespace CollectionViewsPrivate
	{
		FText GetCollectionName(const Core::FSubsonicEventCollectionDefinition& Definition, uint32 CollectionId)
		{
			const UObject* CollectionObject = Core::CollectionUtilities::FindReferencedCollectionObject(Definition, CollectionId);
			return CollectionObject ? FText::FromString(CollectionObject->GetName()) : FText::GetEmpty();
		}

		// Whether A and B read the same, case included.
		bool IsSameText(const FText& A, const FText& B)
		{
			return A.ToString().Equals(B.ToString(), ESearchCase::CaseSensitive);
		}

		bool AreSameNames(TConstArrayView<FName> A, TConstArrayView<FName> B)
		{
			if (A.Num() != B.Num())
			{
				return false;
			}

			for (int32 Index = 0; Index < A.Num(); ++Index)
			{
				if (!A[Index].IsEqual(B[Index], ENameCase::CaseSensitive))
				{
					return false;
				}
			}
			return true;
		}

		// Asks the action ActionHandle holds whether it shows its member PropertyName (see
		// FSubsonicEventActionBase::IsPropertyVisible). True while the handle resolves no single action.
		bool IsActionPropertyVisible(const IPropertyHandle& ActionHandle, FName PropertyName)
		{
			void* ActionData = nullptr;
			if (!ActionHandle.IsValidHandle() || ActionHandle.GetValueData(ActionData) != FPropertyAccess::Success || !ActionData)
			{
				return true;
			}

			const UE::Subsonic::Core::FSubsonicEventActionBase* Action = static_cast<const FInstancedStruct*>(ActionData)->GetPtr<UE::Subsonic::Core::FSubsonicEventActionBase>();
			return !Action || Action->IsPropertyVisible(PropertyName);
		}

		// Whether the card edits the member PropertyName of the action ActionHandle holds in place of the Inspector, as a
		// lane's Loop toggle edits the playback mode (see FSoundContainerConsumer::PlaybackModePath) while the card has a lane
		// and the action's type is not viewed in the Details panel.
		bool IsActionPropertyOnCard(const IPropertyHandle& ActionHandle, FName PropertyName)
		{
			void* ActionData = nullptr;
			if (PropertyName.IsNone() || !ActionHandle.IsValidHandle() || ActionHandle.GetValueData(ActionData) != FPropertyAccess::Success || !ActionData)
			{
				return false;
			}

			const FInstancedStruct& ActionInstance = *static_cast<const FInstancedStruct*>(ActionData);
			const UScriptStruct* ActionStruct = ActionInstance.GetScriptStruct();
			const UE::Subsonic::Core::FSubsonicEventActionBase* Action = ActionInstance.GetPtr<UE::Subsonic::Core::FSubsonicEventActionBase>();
			const TOptional<PlayActionCardModel::FCardAction> CardAction = ActionStruct && Action
				? PlayActionCardModel::FindCardAction(*Action, *ActionStruct)
				: TOptional<PlayActionCardModel::FCardAction>();
			return CardAction && CardAction->Consumer.PlaybackModePath == PropertyName && PlayActionCardModel::HasLane(*CardAction)
				&& !GetDefault<USubsonicEditorUserSettings>()->AdvancedActionEventViewStructs.Contains(CardAction->ActionStruct.GetFName());
		}

		// Whether a binding drives the whole member PropertyName of the action ActionHandle holds.
		bool IsActionPropertyBound(const IPropertyHandle& ActionHandle, FName PropertyName)
		{
			void* ActionData = nullptr;
			if (!ActionHandle.IsValidHandle() || ActionHandle.GetValueData(ActionData) != FPropertyAccess::Success || !ActionData)
			{
				return false;
			}

			const UE::Subsonic::Core::FSubsonicEventActionBase* Action = static_cast<const FInstancedStruct*>(ActionData)->GetPtr<UE::Subsonic::Core::FSubsonicEventActionBase>();
			return Action && !Action->GetBoundParameterForProperty(PropertyName).IsNone();
		}

		void AddActionProperties(IDetailLayoutBuilder& LayoutBuilder, IDetailCategoryBuilder& CategoryBuilder, TSharedRef<IPropertyHandleArray> ActionArrayHandle, uint32 ActionIndex, bool bEnabled
			, TArray<TSharedRef<IPropertyTypeCustomization>>& OutInlineCustomizations)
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
				auto AddActionFieldRow = [&CategoryBuilder, bEnabled](const TSharedPtr<IPropertyHandle>& FieldHandle) -> IDetailPropertyRow*
				{
					if (!FieldHandle.IsValid())
					{
						return nullptr;
					}
					IDetailPropertyRow& FieldRow = CategoryBuilder.AddProperty(FieldHandle.ToSharedRef());
					FieldRow.IsEnabled(bEnabled);
					FieldRow.ShouldAutoExpand(true);
					return &FieldRow;
				};

				// Asks the action whether it shows MemberName, and leaves a member the card edits to the card. A flattened
				// shell's fields ask about the shell member they came from, so hiding the member hides all of them.
				auto BindMemberVisibility = [ActionHandle](IDetailPropertyRow* Row, FName MemberName)
				{
					if (Row)
					{
						Row->Visibility(TAttribute<EVisibility>::CreateLambda([ActionHandle, MemberName]()
						{
							return IsActionPropertyVisible(*ActionHandle, MemberName) && !IsActionPropertyOnCard(*ActionHandle, MemberName)
								? EVisibility::Visible
								: EVisibility::Collapsed;
						}));
					}
				};

				TSharedRef<FInstancedStructProvider> ActionStructProvider = MakeShared<FInstancedStructProvider>(ActionHandle);
				ActionHandle->RemoveChildren();
				TArray<TSharedPtr<IPropertyHandle>> ActionMemberHandles = ActionHandle->AddChildStructure(ActionStructProvider);

				// Each flattened field, with the shell member it came from.
				TArray<TPair<TSharedPtr<IPropertyHandle>, FName>> FlattenedShellHandles;
				for (const TSharedPtr<IPropertyHandle>& MemberHandle : ActionMemberHandles)
				{
					if (!MemberHandle.IsValid())
					{
						continue;
					}

					// A play context lays its rows out as the action's own, with no row of its own. An inherited action's keeps
					// its row, disabled with everything under it, as the context's custom rows have no enabled state of their own,
					// and so does a context a binding drives whole, whose row offers the binding to change or remove.
					if (bEnabled && FGeneratorSourceContextCustomization::IsPlayContext(*MemberHandle)
						&& !IsActionPropertyBound(*ActionHandle, MemberHandle->GetProperty()->GetFName()))
					{
						const TSharedRef<FGeneratorSourceContextCustomization> InlineContext = MakeShared<FGeneratorSourceContextCustomization>();
						InlineContext->AddInlineRows(MemberHandle.ToSharedRef(), LayoutBuilder, CategoryBuilder);
						OutInlineCustomizations.Add(InlineContext);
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
								FlattenedShellHandles.Emplace(MemberHandle->GetChildHandle(ShellInnerIndex), MemberProperty->GetFName());
							}
						}
						continue;
					}

					if (MemberProperty)
					{
						BindMemberVisibility(AddActionFieldRow(MemberHandle), MemberProperty->GetFName());
					}
					else
					{
						AddActionFieldRow(MemberHandle);
					}
				}

				for (const TPair<TSharedPtr<IPropertyHandle>, FName>& Flattened : FlattenedShellHandles)
				{
					BindMemberVisibility(AddActionFieldRow(Flattened.Key), Flattened.Value);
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

		TSharedRef<SWidget> MakeInheritedAccessIndicator(ESubsonicMemberAccess Access)
		{
			const bool bIsPublic = Access == ESubsonicMemberAccess::Public;

			return SNew(SImage)
				.DesiredSizeOverride(FVector2D(16.f, 16.f))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Image(FAppStyle::GetBrush(bIsPublic ? TEXT("Kismet.VariableList.ExposeForInstance") : TEXT("Kismet.VariableList.HideForInstance")))
				.ToolTipText(bIsPublic
					? LOCTEXT("InheritedParameterIsPublic_Tooltip", "Inherited parameter is public: accessible for mutation at runtime. Override it to change its access.")
					: LOCTEXT("InheritedParameterIsPrivate_Tooltip", "Inherited parameter is private: bindable at edit-time for default values only. Override it to change its access."));
		}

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

		void AddEventDetailRows(IDetailLayoutBuilder& LayoutBuilder, IDetailCategoryBuilder& CategoryBuilder, UObject& OwningObject, const USubsonicEventTreeDetailsView& View, bool bEnabled
			, TArray<TSharedRef<IPropertyTypeCustomization>>& OutInlineCustomizations)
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
								AddActionProperties(LayoutBuilder, CategoryBuilder, ArrayHandle.ToSharedRef(), View.ActionIndex, bEnabled, OutInlineCustomizations);
							}
						}
					}
				}

				return;
			}
		}

		void AddAutoAuditionRow(IDetailCategoryBuilder& CategoryBuilder, USubsonicEventCollection& Collection, FName EventName, bool bEnabled)
		{
			using namespace UE::Subsonic::Core;

			const FSubsonicEvent* EffectiveEvent = Collection.GetDefinition().FindEffectiveEvent(EventName);
			if (!EffectiveEvent)
			{
				return;
			}

			const bool bRowEnabled = bEnabled && EffectiveEvent->GetAccess() == ESubsonicMemberAccess::Public;

			const TWeakObjectPtr<USubsonicEventCollection> WeakCollection(&Collection);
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
				.IsChecked_Lambda([WeakCollection, EventName]()
				{
					const USubsonicEventCollection* CurrentCollection = WeakCollection.Get();
					if (!CurrentCollection)
					{
						return ECheckBoxState::Unchecked;
					}

					return CurrentCollection->GetDefinition().GetAutoAudition(EventName) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([WeakCollection, EventName](ECheckBoxState NewState)
				{
					USubsonicEventCollection* MutableCollection = WeakCollection.Get();
					if (!MutableCollection)
					{
						return;
					}

					FScopedTransaction Transaction(LOCTEXT("ToggleAutoAuditionInspector", "Toggle event auto audition"));
					MutableCollection->Modify();
					MutableCollection->GetMutableDefinition().SetAutoAudition(EventName, NewState == ECheckBoxState::Checked);
				})
			];
		}

		// What a search of the Variables tab finds an audio object's row by: its name, its handle type and its tags.
		FText MakeAudioObjectFilterText(const FAudioObject& AudioObject, const FText& TypeName, const FText& CategoryName)
		{
			// The category's heading too, so a search naming it with an object finds the object's row.
			TArray<FText> Words = { FText::FromName(AudioObject.Name), TypeName, CategoryName };
			for (const FName Tag : AudioObject.Tags)
			{
				Words.Add(FText::FromName(Tag));
			}
			return FText::Join(INVTEXT(" "), Words);
		}

		// Adds, after the Parameters category, a category per handle type the collection has audio objects of, headed by the
		// type's plural name and holding a row per audio object (see SSubsonicAudioObjectRow). Records what the rows show
		// in View.
		void AddAudioObjectCategories(IDetailLayoutBuilder& LayoutBuilder, USubsonicCollectionVariablesView& View, const USubsonicEventCollection& Collection)
		{
			View.ShownAudioObjects = CollectAudioObjects(Collection);

			const TWeakObjectPtr<USubsonicCollectionVariablesView> WeakView(&View);
			for (const FAudioObjectGroup& Group : View.ShownAudioObjects)
			{
				const FText TypeName = AudioHandleTypes::GetDisplayName(Group.HandleType);
				const FText CategoryName = AudioHandleTypes::GetPluralDisplayName(Group.HandleType);
				// Keyed by path: two modules can each declare a handle struct of the same name.
				IDetailCategoryBuilder& CategoryBuilder = LayoutBuilder.EditCategory(FName(*Group.HandleType->GetPathName()), CategoryName);
				CategoryBuilder.InitiallyCollapsed(false);
				CategoryBuilder.SetToolTip(LOCTEXT("AudioObjectsToolTip", "Audio engine handles representing objects processed by the client's audio engine, manipulated by actions"));

				for (const FAudioObject& AudioObject : Group.AudioObjects)
				{
					const FName Name = AudioObject.Name;
					const TSharedRef<SSubsonicAudioObjectRow> RowWidget = SNew(SSubsonicAudioObjectRow, Collection, AudioObject)
						.IsSelected_Lambda([WeakView, Name]()
						{
							const USubsonicCollectionVariablesView* SelectingView = WeakView.Get();
							return SelectingView && SelectingView->GetSelectedAudioObject() == Name;
						})
						.OnSelect_Lambda([WeakView](FName SelectedName)
						{
							if (USubsonicCollectionVariablesView* SelectingView = WeakView.Get())
							{
								SelectingView->SelectAudioObject(SelectedName);
							}
						})
						.OnRename_Lambda([WeakView](const UScriptStruct& HandleType, FName OldName, FName NewName)
						{
							if (const USubsonicCollectionVariablesView* EditingView = WeakView.Get())
							{
								EditingView->OnRenameAudioObject.ExecuteIfBound(HandleType, OldName, NewName);
							}
						});

					// The row spans both columns, so a selected row is tinted from its name to its end.
					CategoryBuilder.AddCustomRow(MakeAudioObjectFilterText(AudioObject, TypeName, CategoryName))
					.WholeRowContent()
					.HAlign(HAlign_Fill)
					.VAlign(VAlign_Fill)
					[
						RowWidget
					]
					.AddCustomContextMenuAction(
						FUIAction(FExecuteAction::CreateSP(RowWidget, &SSubsonicAudioObjectRow::BeginRename), FCanExecuteAction::CreateSP(RowWidget, &SSubsonicAudioObjectRow::CanRename)),
						LOCTEXT("RenameAudioObject", "Rename"),
						RowWidget->GetRenameToolTip(),
						FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Edit"));
				}
			}
		}
	} // ViewsPrivate

	bool FAudioObject::operator==(const FAudioObject& Other) const
	{
		using namespace CollectionViewsPrivate;

		const bool bIsSameDiagnostic = Diagnostic.IsSet() == Other.Diagnostic.IsSet()
			&& (!Diagnostic.IsSet() || *Diagnostic == *Other.Diagnostic);

		return Name.IsEqual(Other.Name, ENameCase::CaseSensitive)
			&& HandleType == Other.HandleType
			&& AreSameNames(Tags, Other.Tags)
			&& IsSameText(Description, Other.Description)
			&& Source == Other.Source
			&& IsSameText(SourceCollectionName, Other.SourceCollectionName)
			&& NumActions == Other.NumActions
			&& NumLocalActions == Other.NumLocalActions
			&& AreSameNames(EventNames, Other.EventNames)
			&& bIsSameDiagnostic;
	}

	bool FAudioObjectGroup::operator==(const FAudioObjectGroup& Other) const
	{
		return HandleType == Other.HandleType && AudioObjects == Other.AudioObjects;
	}

	TArray<FAudioObjectGroup> CollectAudioObjects(const USubsonicEventCollection& Collection)
	{
		const Core::FSubsonicEventCollectionDefinition& Definition = Collection.GetDefinition();
		const TMap<FName, FRowDiagnostic> Diagnostics = CollectParameterDiagnostics(Collection);

		struct FHandleUse
		{
			int32 NumActions = 0;
			int32 NumLocalActions = 0;
			TArray<FName> EventNames;
		};

		// Keyed by name and type: an action whose member names an entry of another type is a mismatch validation
		// reports, and doesn't use that entry.
		TMap<TPair<FName, const UScriptStruct*>, FHandleUse> Uses;
		Definition.ForEachEffectiveEvent([&Uses](FName EventName, const Core::FSubsonicEvent& Event, bool bIsInheritedEvent, const Core::FEventCollectionAncestorMetadata&)
		{
			for (const Core::FSubsonicEventActionDefinition& ActionDefinition : Event.GetActionCollection())
			{
				const UScriptStruct* ActionStruct = ActionDefinition.GetAction().GetScriptStruct();
				const Core::FSubsonicEventActionBase* Action = ActionDefinition.GetAction().GetPtr();
				if (!ActionStruct || !Action)
				{
					continue;
				}

				// An action counts once, however many of its members name the object.
				TArray<TPair<FName, const UScriptStruct*>> ActionKeys;
				for (const AudioHandleTypes::FAudioHandleSlot& Slot : AudioHandleTypes::FindUsedAudioHandleSlots(*ActionStruct, *Action))
				{
					const TPair<FName, const UScriptStruct*> Key(AudioHandleTypes::GetSlotName(*Action, Slot.MemberPath), Slot.HandleType);
					if (!Key.Key.IsNone() && !ActionKeys.Contains(Key))
					{
						ActionKeys.Add(Key);
						FHandleUse& Use = Uses.FindOrAdd(Key);
						++Use.NumActions;
						Use.NumLocalActions += bIsInheritedEvent ? 0 : 1;
						Use.EventNames.AddUnique(EventName);
					}
				}
			}
		});

		TArray<FAudioObjectGroup> Groups;
		Definition.ForEachEffectiveParameter([&Definition, &Diagnostics, &Uses, &Groups](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess, bool bIsInherited, const Core::FEventCollectionAncestorMetadata& Source)
		{
			const UScriptStruct* HandleType = Core::DataStoreNames::GetAudioHandleType(Desc);
			const FSubsonicParameterStore* SourceStore = nullptr;
			const FPropertyBagPropertyDesc* SourceDesc = HandleType ? Definition.FindEffectiveCollectionParameterDesc(Desc.Name, SourceStore) : nullptr;
			const Core::FDataStoreHandle* Value = SourceDesc && SourceStore ? Core::DataStoreNames::FindAudioHandle(*SourceStore, *SourceDesc) : nullptr;

			// Only the audio objects the actions of the collection's effective events use show, which leaves out an
			// ancestor's object that only an event this collection overrides uses.
			const FHandleUse* Use = Uses.Find(TPair<FName, const UScriptStruct*>(Desc.Name, HandleType));
			if (!Value || !Use)
			{
				return;
			}

			FAudioObject AudioObject;
			AudioObject.Name = Desc.Name;
			AudioObject.HandleType = HandleType;
			AudioObject.Tags = Value->Tags;
			AudioObject.Tags.Sort(FNameLexicalLess());
			AudioObject.Description = Value->Description;
			if (bIsInherited)
			{
				AudioObject.Source = FAudioObject::ESource::Inherited;
				AudioObject.SourceCollectionName = CollectionViewsPrivate::GetCollectionName(Definition, Source.CollectionId);
			}

			AudioObject.NumActions = Use->NumActions;
			AudioObject.NumLocalActions = Use->NumLocalActions;
			AudioObject.EventNames = Use->EventNames;

			if (const FRowDiagnostic* Diagnostic = Diagnostics.Find(Desc.Name))
			{
				AudioObject.Diagnostic = *Diagnostic;
			}

			FAudioObjectGroup* Group = Groups.FindByPredicate([HandleType](const FAudioObjectGroup& Candidate)
			{
				return Candidate.HandleType == HandleType;
			});
			if (!Group)
			{
				Group = &Groups.AddDefaulted_GetRef();
				Group->HandleType = HandleType;
			}
			Group->AudioObjects.Add(MoveTemp(AudioObject));
		});

		Groups.Sort([](const FAudioObjectGroup& A, const FAudioObjectGroup& B)
		{
			return AudioHandleTypes::GetDisplayName(A.HandleType).CompareTo(AudioHandleTypes::GetDisplayName(B.HandleType)) < 0;
		});
		for (FAudioObjectGroup& Group : Groups)
		{
			Group.AudioObjects.Sort([](const FAudioObject& A, const FAudioObject& B)
			{
				return A.Name.Compare(B.Name) < 0;
			});
		}

		return Groups;
	}

	void USubsonicCollectionVariablesView::SelectAudioObject(FName Name)
	{
		SelectedAudioObject = Name;
		OnAudioObjectSelectionChanged.ExecuteIfBound(Name);
	}

	void FCollectionVariablesDetailCustomization::CustomizeDetails(IDetailLayoutBuilder& LayoutBuilder)
	{
		using namespace UE::Subsonic::Core;

		if (USubsonicCollectionVariablesView* View = Cast<USubsonicCollectionVariablesView>(GetViewFromBuilder(LayoutBuilder)))
		{
			const FName ParametersPropertyName = FSubsonicEventCollectionDefinition::GetParametersPropertyName();
			IDetailCategoryBuilder& CategoryBuilder = LayoutBuilder.EditCategory(ParametersPropertyName, HeaderName);
			CategoryBuilder.InitiallyCollapsed(false);

			// The collection's own parameters list directly under the category, without the row of the store that holds
			// them, so they line up with the audio objects under theirs. The category's header takes that row's buttons.
			const TSharedRef<IPropertyUtilities> PropertyUtilities = LayoutBuilder.GetPropertyUtilities();
			TSharedPtr<IPropertyHandle> ChildHandle = CacheCollectionPropertyHandle(LayoutBuilder, *View, ParametersPropertyName);
			ParametersStoreHandle = ChildHandle;
			if (ChildHandle.IsValid())
			{
				if (const TSharedPtr<SWidget> StoreButtons = MakeParameterStoreButtons(ChildHandle.ToSharedRef()))
				{
					CategoryBuilder.HeaderContent(
						SNew(SBox)
						.HAlign(HAlign_Right)
						.VAlign(VAlign_Center)
						.Padding(FMargin(0.0f, 0.0f, 4.0f, 0.0f))
						[
							StoreButtons.ToSharedRef()
						]);
				}

				if (const TSharedPtr<IDetailCustomNodeBuilder> StoreRows = MakeParameterStoreRows(ChildHandle.ToSharedRef(), PropertyUtilities))
				{
					CategoryBuilder.AddCustomBuilder(StoreRows.ToSharedRef());
				}
			}

			// Inherited collection parameters are not present in the local bag handle above. Add a row per
			// inherited parameter that mirrors the authoring ancestor's real value, disabled, with a lock
			// button that overrides it into local storage (after which it renders as a normal editable bag
			// entry). Local and overridden params are rendered by the bag handle; reverting an overridden
			// param uses the bag's native remove affordance.
			if (USubsonicEventCollection* Collection = View->GetCollection())
			{
				// One external structure copy per authoring ancestor store, reused across its parameters so a
				// shared base is only copied once.
				TMap<const UE::Subsonic::FSubsonicParameterStore*, TSharedPtr<FStructOnScope>> AncestorParameterScopes;

				// Row widgets outlive this customization pass, so a deferred handler holds the collection
				// weakly and revalidates when invoked.
				const TWeakObjectPtr<USubsonicEventCollection> WeakCollection(Collection);
				const TWeakPtr<IPropertyHandle> WeakParametersHandle(ChildHandle);
				const TMap<FName, FRowDiagnostic> Diagnostics = CollectParameterDiagnostics(*Collection);
				View->ShownParameterDiagnostics = Diagnostics;

				Collection->GetDefinition().ForEachEffectiveParameter([&LayoutBuilder, &CategoryBuilder, &AncestorParameterScopes, &Diagnostics, Collection, WeakCollection, WeakParametersHandle, PropertyUtilities]
					(const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess Access, bool bIsInherited, const FEventCollectionAncestorMetadata&)
				{
					// Names list under their handle type's category instead.
					if (!bIsInherited || Core::DataStoreNames::IsAudioHandleParameter(Desc))
					{
						return;
					}

					const FName ParameterName = Desc.Name;
					const FText ParameterText = FText::FromName(ParameterName);

					// Bind the inherited parameter's real value, disabled, from a copy of the authoring
					// ancestor's parameter bag; fall back to a value-type label if it cannot be resolved.
					const UE::Subsonic::FSubsonicParameterStore* SourceStore = CollectionViewsPrivate::FindInheritedParameterSource(Collection->GetDefinition(), ParameterName);

					TSharedPtr<IPropertyHandle> InheritedValueHandle;
					if (SourceStore)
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

					// Overriding copies out of the authoring ancestor's store and writes through the local
					// parameters handle. Neither is guaranteed to resolve, and the row is offered for the
					// value it shows either way, so the button reports its own unavailability rather than
					// accepting a click it would drop.
					const bool bHasOverrideSource = SourceStore != nullptr;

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
						ValueWidget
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
							.IsEnabled_Lambda([WeakParametersHandle, bHasOverrideSource]()
							{
								return bHasOverrideSource && WeakParametersHandle.IsValid();
							})
							.ToolTipText_Lambda([WeakParametersHandle, bHasOverrideSource, ParameterText]()
							{
								if (bHasOverrideSource && WeakParametersHandle.IsValid())
								{
									return FText::Format(LOCTEXT("OverrideParamToolTip_Format", "Override inherited parameter '{0}' to edit it locally"), ParameterText);
								}

								return FText::GetEmpty();
							})
							.ContentPadding(0)
							.IsFocusable(false)
							.OnClicked_Lambda([WeakCollection, WeakParametersHandle, ParameterName, PropertyUtilities]()
							{
								USubsonicEventCollection* MutableCollection = WeakCollection.Get();
								const TSharedPtr<IPropertyHandle> ParametersHandle = WeakParametersHandle.Pin();
								if (!MutableCollection || !ParametersHandle.IsValid())
								{
									return FReply::Handled();
								}

								FSubsonicEventCollectionDefinition& MutableDefinition = MutableCollection->GetMutableDefinition();
								const UE::Subsonic::FSubsonicParameterStore* Source = CollectionViewsPrivate::FindInheritedParameterSource(MutableDefinition, ParameterName);
								if (!Source)
								{
									return FReply::Handled();
								}

								{
									// Notified through the store handle rather than mutated silently: the copy adds a
									// name to the local store, which is a structural change the collection rebinds
									// against and the views tracking authored names re-derive from.
									FScopedTransaction Transaction(LOCTEXT("OverrideParamDesc", "Override inherited parameter"));
									MutableCollection->Modify();
									ParametersHandle->NotifyPreChange();

									CollectionUtilities::CopyParameterInto(MutableDefinition.GetMutableParameters(), *Source, ParameterName);
									MutableDefinition.GetMutableParameters().SetMemberAccess(ParameterName, Source->GetMemberAccess(ParameterName));

									ParametersHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
									ParametersHandle->NotifyFinishedChangingProperties();
								}
								PropertyUtilities->ForceRefresh();
								return FReply::Handled();
							})
							[
								SNew(SImage)
								.DesiredSizeOverride(FVector2D(16.f, 16.f))
								.Image(FAppStyle::GetBrush(TEXT("DetailsView.OverrideNone")))
								.ColorAndOpacity(FSlateColor::UseForeground())
							]
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(4.f, 0.f, 0.f, 0.f)
						[
							CollectionViewsPrivate::MakeInheritedAccessIndicator(Access)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(4.f, 0.f, 0.f, 0.f)
						[
							Diagnostics.Contains(ParameterName) ? MakeDiagnosticIcon(Diagnostics.FindChecked(ParameterName)) : SNullWidget::NullWidget
						]
					];
				});

				CollectionViewsPrivate::AddAudioObjectCategories(LayoutBuilder, *View, *Collection);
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
		HeaderName = LOCTEXT("ParametersCategory_DisplayName", "Parameters");
	}

	FEventTreeSelectionDetailCustomization::FEventTreeSelectionDetailCustomization()
	{
		HeaderName = LOCTEXT("EventTreeDetails_DisplayName", "Details");
	}

	void FAudioObjectDetailCustomization::CustomizeDetails(IDetailLayoutBuilder& LayoutBuilder)
	{
		USubsonicAudioObjectDetailsView* View = Cast<USubsonicAudioObjectDetailsView>(GetViewFromBuilder(LayoutBuilder));
		USubsonicEventCollection* Collection = View ? View->GetCollection() : nullptr;
		if (!Collection)
		{
			return;
		}

		const Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetDefinition();
		const FName Name = View->Name;
		const FSubsonicParameterStore* SourceStore = nullptr;
		const FPropertyBagPropertyDesc* Desc = Name.IsNone() ? nullptr : Definition.FindEffectiveCollectionParameterDesc(Name, SourceStore);
		const UScriptStruct* HandleType = Desc ? Core::DataStoreNames::GetAudioHandleType(*Desc) : nullptr;
		const Core::FDataStoreHandle* Value = HandleType && SourceStore ? Core::DataStoreNames::FindAudioHandle(*SourceStore, *Desc) : nullptr;
		if (!Value)
		{
			return;
		}

		const bool bIsLocal = SourceStore == &Definition.GetParameters();
		const TWeakObjectPtr<USubsonicEventCollection> WeakCollection(Collection);

		// The header names the audio object, and shows its description when the pointer is over it, as its name does in
		// the Event Tree and the Variables tab.
		IDetailCategoryBuilder& CategoryBuilder = LayoutBuilder.EditCategory(
			"AudioObject",
			FText::Format(LOCTEXT("AudioObjectCategoryFormat", "{0} ({1})"), FText::FromName(Name), AudioHandleTypes::GetDisplayName(HandleType)));
		CategoryBuilder.InitiallyCollapsed(false);
		if (!Value->Description.IsEmpty())
		{
			CategoryBuilder.SetToolTip(Value->Description);
		}

		if (!bIsLocal)
		{
			FText SourceCollectionName;
			for (const Core::FSubsonicEventCollectionDefinition* Ancestor : Definition.GetEffectiveAncestors())
			{
				if (&Ancestor->GetParameters() == SourceStore)
				{
					SourceCollectionName = CollectionViewsPrivate::GetCollectionName(Definition, Ancestor->GetCollectionId());
					break;
				}
			}

			CategoryBuilder.AddCustomRow(LOCTEXT("AudioObjectInheritedFilter", "Inherited"))
			.WholeRowContent()
			[
				SNew(STextBlock)
				.Text(FText::Format(LOCTEXT("AudioObjectInheritedNote", "Inherited from {0}, which edits its description and tags."), SourceCollectionName))
				.Font(IDetailLayoutBuilder::GetDetailFontItalic())
				.AutoWrapText(true)
			];
		}

		CategoryBuilder.AddCustomRow(LOCTEXT("AudioObjectDescriptionFilter", "Description"))
		.NameContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("AudioObjectDescriptionLabel", "Description"))
			.Font(IDetailLayoutBuilder::GetDetailFont())
		]
		.ValueContent()
		.MinDesiredWidth(250.0f)
		[
			SNew(SMultiLineEditableTextBox)
			.Text(Value->Description)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.HintText(FText::Format(LOCTEXT("AudioObjectDescriptionHint", "What this {0} is for"), AudioHandleTypes::GetDisplayName(HandleType)))
			.ToolTipText(FText::Format(LOCTEXT("AudioObjectDescriptionToolTip", "Shown when the pointer is over this {0}, here, in the Event Tree and in the Variables tab. Shift+Enter starts a new line."), AudioHandleTypes::GetDisplayName(HandleType)))
			.IsReadOnly(!bIsLocal)
			.AutoWrapText(true)
			.ModiferKeyForNewLine(EModifierKey::Shift)
			.OnTextCommitted_Lambda([WeakCollection, Name](const FText& NewText, ETextCommit::Type)
			{
				if (USubsonicEventCollection* DescribedCollection = WeakCollection.Get())
				{
					AudioHandleTypes::SetHandleDescription(*DescribedCollection, Name, NewText);
				}
			})
		];

		CategoryBuilder.AddCustomRow(LOCTEXT("AudioObjectTagsFilter", "Tags"))
		.NameContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("AudioObjectTagsLabel", "Tags"))
			.Font(IDetailLayoutBuilder::GetDetailFont())
		]
		.ValueContent()
		.MinDesiredWidth(250.0f)
		[
			SNew(SSubsonicAudioObjectTags)
			.Tags(Value->Tags)
			.bIsReadOnly(!bIsLocal)
			.OnGetTagsToOffer_Lambda([WeakCollection]()
			{
				const USubsonicEventCollection* OfferingCollection = WeakCollection.Get();
				return OfferingCollection ? AudioHandleTypes::CollectTagsInUse(*OfferingCollection) : TArray<FName>();
			})
			.OnTagsChanged_Lambda([WeakCollection, Name](TArray<FName> NewTags)
			{
				if (USubsonicEventCollection* TaggedCollection = WeakCollection.Get())
				{
					AudioHandleTypes::SetHandleTags(*TaggedCollection, Name, MoveTemp(NewTags));
				}
			})
		];
	}

	void FEventTreeSelectionDetailCustomization::CustomizeDetails(IDetailLayoutBuilder& LayoutBuilder)
	{
		using namespace UE::Subsonic::Core;

		InlineCustomizations.Reset();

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
			CollectionViewsPrivate::AddEventDetailRows(LayoutBuilder, CategoryBuilder, *Collection, *View, /*bEnabled=*/true, InlineCustomizations);
		}
		else if (UObject* SourceObject = Collection->GetDefinition().FindEffectiveEventSourceObject(View->Event))
		{
			// Inherited selection: the event / action lives in an ancestor asset. Bind the same property
			// handles into that authoring collection and render them disabled, so an inherited row looks
			// exactly like a local one but is non-interactive. Override it in the Event Tree to edit.
			CollectionViewsPrivate::AddEventDetailRows(LayoutBuilder, CategoryBuilder, *SourceObject, *View, /*bEnabled=*/false, InlineCustomizations);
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
