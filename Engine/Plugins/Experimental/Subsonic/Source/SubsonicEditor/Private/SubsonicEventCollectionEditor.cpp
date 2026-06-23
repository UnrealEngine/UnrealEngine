// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEventCollectionEditor.h"

#include "AudioDevice.h"
#include "AudioDeviceHandle.h"
#include "AudioDeviceManager.h"
#include "Engine/Engine.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GameplayTagContainer.h"
#include "ISinglePropertyView.h"
#include "Input/DragAndDrop.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SGameplayTagCombo.h"
#include "SSubsonicEventCard.h"
#include "ScopedTransaction.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StandardEventSubscribers/SubsonicGeneratorSourceSubscriber.h"
#include "Styling/StyleColors.h"
#include "Styling/SlateStyleRegistry.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicCollectionUtilities.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicEditorSubsystem.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicEventCollectionEditorCommands.h"
#include "SubsonicExecutor.h"
#include "SubsonicPropertyBindingExtension.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchableComboBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SubsonicEditor"


namespace UE::Subsonic::Editor
{
	void TransactEventCollection(FText Description, USubsonicEventCollection& Collection, TFunctionRef<void(Core::FSubsonicEventCollectionDefinition&)> TransactionFunc)
	{
		FScopedTransaction Transaction(Description);
		Collection.Modify();
		TransactionFunc(Collection.GetMutableDefinition());
	}

	namespace EventCollectionEditorPrivate
	{
		const FName TabName_EventTree = "SubsonicEventCollectionEditor_EventTree";
		const FName TabName_Inspector = "SubsonicEventCollectionEditor_Inspector";
		const FName TabName_Variables = "SubsonicEventCollectionEditor_Variables";

		constexpr double IconLerpDuration = 0.5;

		class FActionDragDropOp : public FDragDropOperation
		{
		public:
			DRAG_DROP_OPERATOR_TYPE(FActionDragDropOp, FDragDropOperation)

			Core::FActionHandle SourceAction;

			static TSharedRef<FActionDragDropOp> New(Core::FActionHandle InAction)
			{
				TSharedRef<FActionDragDropOp> Op = MakeShared<FActionDragDropOp>();
				Op->SourceAction = MoveTemp(InAction);
				Op->MouseCursor = EMouseCursor::GrabHandClosed;
				Op->Construct();
				return Op;
			}
		};

		Audio::FDeviceId GetPreviewDeviceId()
		{
			if (FAudioDeviceManager* DeviceManager = GEngine->GetAudioDeviceManager())
			{
				if (FAudioDeviceHandle ActiveDevice = DeviceManager->GetActiveAudioDevice(); ActiveDevice.IsValid())
				{
					return ActiveDevice->DeviceID;
				}
			}

			return INDEX_NONE;
		}

		const FSlateBrush& GetSlateBrushSafe(FName InName)
		{
			const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
			if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
			{
				const FSlateBrush* Brush = SubsonicStyle->GetBrush(InName);
				if (ensureMsgf(Brush, TEXT("Missing brush '%s'"), *InName.ToString()))
				{
					return *Brush;
				}
			}

			if (const FSlateBrush* NoBrush = FAppStyle::GetBrush("NoBrush"))
			{
				return *NoBrush;
			}

			static const FSlateBrush NullBrush;
			return NullBrush;
		}

		// Shared row style for action rows: transparent normal rows over the card body, rounded Hover /
		// Primary on hover / select. Returns nullptr when the style is absent so the table row falls back
		// to its engine default.
		const FTableRowStyle* GetDataRowStyle()
		{
			if (const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
			{
				static const FName DataRowStyleName("SubsonicEventCollection.DataRow");
				if (SubsonicStyle->HasWidgetStyle<FTableRowStyle>(DataRowStyleName))
				{
					return &SubsonicStyle->GetWidgetStyle<FTableRowStyle>(DataRowStyleName);
				}
			}

			return nullptr;
		}

		TSharedPtr<IPropertyHandle> GetEventTagPropertyHandle(TSharedRef<ISinglePropertyView> CollectionView, FName EventName)
		{
			TSharedPtr<IPropertyHandle> CollectionProperty = CollectionView->GetPropertyHandle();
			if (!CollectionProperty)
			{
				return { };
			}

			TSharedPtr<IPropertyHandle> EventsHandle = CollectionProperty->GetChildHandle(Core::FSubsonicEventCollectionDefinition::GetEventsPropertyName());
			if (!EventsHandle)
			{
				return { };
			}

			TSharedPtr<IPropertyHandleMap> EventMapHandle = EventsHandle->AsMap();
			if (!EventMapHandle)
			{
				return { };
			}

			uint32 NumEvents = 0;
			if (EventMapHandle->GetNumElements(NumEvents) != FPropertyAccess::Success || NumEvents <= 0)
			{
				return { };
			}

			for (uint32 EventIndex = 0; EventIndex < NumEvents; ++EventIndex)
			{
				TSharedRef<IPropertyHandle> EventEntryHandle = EventMapHandle->GetElement(EventIndex);
				if (TSharedPtr<IPropertyHandle> EventKeyHandle = EventEntryHandle->GetKeyHandle(); EventKeyHandle.IsValid())
				{
					FName Name;
					TSharedPtr<IPropertyHandle> TagNameHandle = EventKeyHandle->GetChildHandle("TagName");
					if (TagNameHandle.IsValid()
						&& TagNameHandle->GetValue(Name) == FPropertyAccess::Success
						&& EventName == Name)
					{
						return EventKeyHandle;
					}
				}
			}

			return { };
		}

		// Resolves an event from the effective set (local first, then ancestors). Unlike the
		// definition's local-only FindEvent, this returns inherited events too, so inherited tree
		// rows can render their content.
		const Core::FSubsonicEvent* FindEffectiveEvent(const USubsonicEventCollection& Collection, FName EventName)
		{
			const FGameplayTag EventTag = FGameplayTag::RequestGameplayTag(EventName, false /* ErrorIfNotFound */);
			return Collection.GetDefinition().FindEffectiveEvent(EventTag);
		}

		// Resolves an action by handle from the effective event set, so inherited action rows can
		// display their type and info (the definition's FindAction is local-only).
		const Core::FSubsonicEventActionDefinition* FindEffectiveAction(const USubsonicEventCollection& Collection, const Core::FActionHandle& ActionHandle)
		{
			if (const Core::FSubsonicEvent* Event = FindEffectiveEvent(Collection, ActionHandle.Event.EventName))
			{
				const TArray<Core::FSubsonicEventActionDefinition>& Actions = Event->GetActionCollection();
				if (Actions.IsValidIndex(ActionHandle.Index))
				{
					return &Actions[ActionHandle.Index];
				}
			}

			return nullptr;
		}

		// Tooltip for an action row: the reflected comment on the action's concrete struct, or a
		// placeholder when no action type has been set on the row yet.
		FText GetActionTooltipText(const USubsonicEventCollection& Collection, const Core::FActionHandle& ActionHandle)
		{
			if (const Core::FSubsonicEventActionDefinition* Action = FindEffectiveAction(Collection, ActionHandle))
			{
				if (const UScriptStruct* ActionStruct = Action->GetAction().GetScriptStruct())
				{
					return ActionStruct->GetToolTipText();
				}
			}

			return LOCTEXT("ActionNotSet_Tooltip", "Action not set");
		}

		// An event is considered enabled while any of its actions is enabled; an event with no actions
		// is enabled. The event-enable checkbox derives its state from this and cascades to the actions.
		bool IsEventEnabled(const USubsonicEventCollection& Collection, FName EventName)
		{
			if (const Core::FSubsonicEvent* Event = FindEffectiveEvent(Collection, EventName))
			{
				const TArray<Core::FSubsonicEventActionDefinition>& Actions = Event->GetActionCollection();
				if (Actions.IsEmpty())
				{
					return true;
				}

				for (const Core::FSubsonicEventActionDefinition& Action : Actions)
				{
					if (Action.IsEnabled())
					{
						return true;
					}
				}

				return false;
			}

			return true;
		}
	} // namespace EventCollectionEditorPrivate

	const FName FEventCollectionEditor::EditorName = "SubsonicEventCollectionEditor";

	TSharedRef<FEventCollectionEditor::SHandleVariantTableRow> FEventCollectionEditor::InitDraggableEventRow(TSharedPtr<FEventCollectionEditor::FHandleVariant> HandleVariant, const TSharedRef<STableViewBase>& TableView)
	{
		using namespace EventCollectionEditorPrivate;

		if (!HandleVariant.IsValid())
		{
			return SNew(SHandleVariantTableRow, TableView);
		}

		const FTableRowStyle* RowStyle = GetDataRowStyle();
		if (!RowStyle)
		{
			RowStyle = &FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row");
		}

		return SNew(SHandleVariantTableRow, TableView)
		.Style(RowStyle)
		.OnDragDetected_Lambda([this, HandleVariant](const FGeometry& Geometry, const FPointerEvent& MouseEvent)
		{
			using namespace UE::Subsonic::Core;

			if (const USubsonicEventCollection* Collection = GetEventCollection())
			{
				if (HandleVariant->IsAction())
				{
					FActionHandle ActionHandle = HandleVariant->GetAction();
					if (const FSubsonicEventActionDefinition* Action = Collection->GetDefinition().FindAction(ActionHandle))
					{
						return FReply::Handled().BeginDragDrop(FActionDragDropOp::New(MoveTemp(ActionHandle)));
					}
				}
			}
			return FReply::Unhandled();
		})
		.OnCanAcceptDrop_Lambda([this](const FDragDropEvent& DragDropEvent, EItemDropZone InitZone, TSharedPtr<FHandleVariant> TargetVariant)
		{
			using namespace UE::Subsonic::Core;

			TOptional<EItemDropZone> ToReturn;
			if (TargetVariant.IsValid())
			{
				// Reject drops onto inherited rows: the owning event is not local, so the move would
				// have no local target (and could drop the source action). Override the event first.
				if (InheritedEventNames.Contains(TargetVariant->GetEvent().EventName))
				{
					return ToReturn;
				}

				TSharedPtr<FDragDropOperation> Op = DragDropEvent.GetOperation();
				if (Op.IsValid() && Op->IsOfType<FActionDragDropOp>())
				{
					// If event, add to end of event
					if (TargetVariant->IsEvent())
					{
						ToReturn = EItemDropZone::OntoItem;
					}
					else
					{
						// Reject only a self-drop (same parent event, same index).  Cross-event drops are allowed.
						const FActionHandle& SourceAction = StaticCastSharedRef<FActionDragDropOp>(Op.ToSharedRef())->SourceAction;
						if (SourceAction != TargetVariant->GetAction())
						{
							ToReturn = InitZone;
						}
					}
				}
			}
			return ToReturn;
		})
		.OnAcceptDrop_Lambda([this](const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, TSharedPtr<FHandleVariant> HandleVariant)
		{
			TSharedPtr<FDragDropOperation> Op = DragDropEvent.GetOperation();
			if (Op.IsValid() && Op->IsOfType<FActionDragDropOp>())
			{
				if (HandleVariant.IsValid())
				{
					const FActionHandle& SourceAction = StaticCastSharedRef<FActionDragDropOp>(Op.ToSharedRef())->SourceAction;
					MoveDroppedAction(SourceAction, *HandleVariant.Get(), DropZone);
				}
			}
			return FReply::Handled();
		});
	}

	TSharedRef<ITableRow> FEventCollectionEditor::OnEventTree_GenerateRow(TSharedPtr<FEventCollectionEditor::FHandleVariant> HandleVariant, const TSharedRef<STableViewBase>& TableView)
	{
		using namespace UE::Subsonic::Core;

		TSharedRef<SHandleVariantTableRow> NewRow = InitDraggableEventRow(HandleVariant, TableView);

		const USubsonicEventCollection* Collection = GetEventCollection();
		if (!HandleVariant.IsValid() || !Collection)
		{
			return NewRow;
		}

		// Tri-state for this row's event tag (for action rows, the parent event tag). Inherited rows
		// render the same widgets but disabled; the trash-icon slot becomes a lock (override) toggle,
		// or an unlock (revert) toggle on an overridden row.
		const FName RowEventName = HandleVariant->GetEvent().EventName;
		const bool bIsInherited = InheritedEventNames.Contains(RowEventName);
		const bool bIsOverridden = OverriddenEventNames.Contains(RowEventName);

		auto IsRowHovered = [RowWeak = NewRow.ToWeakPtr()]()
		{
			return RowWeak.IsValid() && RowWeak.Pin()->IsHovered();
		};
		NewRow->SetContent(BuildRowContent(HandleVariant.ToSharedRef(), bIsInherited, bIsOverridden, MoveTemp(IsRowHovered)));
		return NewRow;
	}

	TSharedRef<SWidget> FEventCollectionEditor::BuildRowContent(const TSharedRef<FHandleVariant>& HandleRef, bool bIsInherited, bool bIsOverridden, TFunction<bool()> IsHovered)
	{
		using namespace UE::Subsonic::Core;

		const USubsonicEventCollection* Collection = GetEventCollection();
		if (!Collection)
		{
			return SNullWidget::NullWidget;
		}

		const TSharedPtr<FHandleVariant> HandleVariant = HandleRef;
		const FName RowEventName = HandleVariant->GetEvent().EventName;

		FText RowDisplayName = FText::FromName(NAME_None); // Valid display name for actions with no struct type set
		constexpr float RowIndent = 5.f;
		if (HandleVariant->IsAction())
		{
			if (const FSubsonicEventActionDefinition* Action = EventCollectionEditorPrivate::FindEffectiveAction(*Collection, HandleVariant->GetAction()))
			{
				if (const UScriptStruct* ActionStruct = Action->GetAction().GetScriptStruct())
				{
					RowDisplayName = ActionStruct->GetDisplayNameText();
				}
			}
		}
		else if (HandleVariant->IsEvent())
		{
			RowDisplayName = FText::FromName(HandleVariant->GetEvent().EventName);
		}
		else
		{
			checkNoEntry();
		}

		TSharedPtr<SWidget> NameWidget = SNullWidget::NullWidget;
		if (HandleVariant->IsEvent())
		{
			if (bIsInherited)
			{
				// Inherited event: no local property handle exists for the tag, so render the same
				// combo in read-only mode seeded with the literal tag. The row is greyed below by
				// disabling the name container.
				NameWidget = SNew(SGameplayTagCombo)
				.Filter(TAG_SubsonicCore.GetTag().GetTagName().ToString())
				.Tag(FGameplayTag::RequestGameplayTag(RowEventName, false /* ErrorIfNotFound */))
				.ReadOnly(true);
			}
			else if (CollectionView.IsValid())
			{
				TSharedPtr<IPropertyHandle> EventNameProperty = EventCollectionEditorPrivate::GetEventTagPropertyHandle(CollectionView.ToSharedRef(), HandleVariant->GetEvent().EventName);
				if (EventNameProperty.IsValid())
				{
					NameWidget = SNew(SGameplayTagCombo)
					.Filter(TAG_SubsonicCore.GetTag().GetTagName().ToString())
					.PropertyHandle(EventNameProperty)
					.OnTagChanged_Lambda([this, HandleRef = HandleVariant.ToSharedRef()](const FGameplayTag NewTag)
					{
						if (NewTag.GetTagName() != HandleRef->GetEvent().EventName)
						{
							FEventHandle NewEvent = HandleRef->GetEvent();
							NewEvent.EventName = NewTag.GetTagName();
							HandleRef->Set(MoveTemp(NewEvent));
							RebuildEventTree(true /* bRebuildListView */);
						}
					});
				}
			}
		}
		else if (const FSubsonicEventActionDefinition* Action = EventCollectionEditorPrivate::FindEffectiveAction(*Collection, HandleVariant->GetAction()))
		{
			FText ActionDisplayName = FText::FromName("None");
			if (const UScriptStruct* ActionStruct = Action->GetAction().GetScriptStruct())
			{
				ActionDisplayName = ActionStruct->GetDisplayNameText();
			}

			TSharedPtr<SSearchableComboBox> ComboBox = SNew(SSearchableComboBox)
			.OptionsSource(&ActionComboValues)
			.OnGenerateWidget_Lambda([this](TSharedPtr<FString> InItem) -> TSharedRef<SWidget>
			{
				TSharedRef<SWidget> EntryWidget = SNullWidget::NullWidget;
				if (InItem.IsValid())
				{
					const FString& ItemStr = *InItem.Get();
					if (USubsonicEditorSubsystem* EditorSubsystem = GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>())
					{
						EditorSubsystem->ForEachActionStruct([this, &EntryWidget, &ItemStr](const UScriptStruct& ActionStruct)
						{
							if (ActionStruct.GetFName() == ItemStr)
							{
								EntryWidget = SNew(STextBlock).Text(ActionStruct.GetDisplayNameText());
							}
						});
					}
				}

				return EntryWidget;
			})
			.OnSelectionChanged_Lambda([this, HandleRef = HandleVariant.ToSharedRef()](TSharedPtr<FString> NewSelection, ESelectInfo::Type SelectInfo)
			{
				if (SelectInfo != ESelectInfo::OnNavigation && NewSelection.IsValid())
				{
					TransactEventCollection(FText::Format(LOCTEXT("SetActionDescription", "Set action type to '{0}'"), FText::FromString(*NewSelection)), [&](FSubsonicEventCollectionDefinition& Definition)
					{
						if (FSubsonicEventActionDefinition* Action = Definition.FindMutableAction(HandleRef->GetAction()))
						{
							const FName NewSelectionName = FName(*NewSelection);
							if (USubsonicEditorSubsystem* EditorSubsystem = GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>())
							{
								EditorSubsystem->ForEachActionStruct([this, &Action, NewSelectionName, &HandleRef](const UScriptStruct& ActionStruct)
								{
									if (ActionStruct.GetFName() == NewSelectionName)
									{
										TInstancedStruct<FSubsonicEventActionBase> NewConfig;
										NewConfig.InitializeAsScriptStruct(&ActionStruct);
										FSubsonicEventActionBase::InitializeDefaultActionName(NewConfig, HandleRef->GetEvent());
										Action->SetAction(MoveTemp(NewConfig));
										RebuildEventTree(true /* bRebuildListView */);
									}
								});
							}
						}
					});
				}
			})
			.Content()
			[
				SNew(STextBlock).Text(ActionDisplayName)
			];

			SAssignNew(NameWidget, SHorizontalBox)
			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
				.AutoWidth()
			.Padding(0.f, 0.f, 5.0f, 0.f)
			[
				ComboBox.ToSharedRef()
			]
			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.AutoWidth()
			.Padding(0.f, 0.f, 5.0f, 0.f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 10))
				.Text_Lambda([this, HandleRef = HandleVariant.ToSharedRef()]()
				{
					if (const USubsonicEventCollection* Collection = GetEventCollection())
					{
						if (const FSubsonicEventActionDefinition* Action = EventCollectionEditorPrivate::FindEffectiveAction(*Collection, HandleRef->GetAction()))
						{
							if (const FSubsonicEventActionBase* ActionBase = Action->GetAction().GetPtr())
							{
								return ActionBase->GetDisplayInfo();
							}
						}
					}
					return FText();
				})
			];
		}

		TSharedPtr<SHorizontalBox> RowBox;
		TSharedRef<SHorizontalBox> NameBox = SNew(SHorizontalBox);

		if (HandleVariant->IsAction())
		{
			// Drag grip. The row-level OnDragDetected performs the reorder; the grip is the visible
			// affordance and shows the grab cursor on hover.
			NameBox->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 4.0f, 0.f)
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Icons.DragHandle"))
				.ColorAndOpacity(FSlateColor::UseForeground())
				.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
				.Cursor(EMouseCursor::GrabHand)
			];

			// Enable / disable this action. Disabled actions are skipped at execution.
			NameBox->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 4.0f, 0.f)
			[
				SNew(SCheckBox)
				.IsEnabled(!bIsInherited)
				.ToolTipText(LOCTEXT("ToggleActionEnabled_Tooltip", "Enable or disable this action"))
				.IsChecked_Lambda([this, HandleRef = HandleVariant.ToSharedRef()]()
				{
					const USubsonicEventCollection* CheckCollection = GetEventCollection();
					const FSubsonicEventActionDefinition* ActionDef = CheckCollection ? EventCollectionEditorPrivate::FindEffectiveAction(*CheckCollection, HandleRef->GetAction()) : nullptr;
					return (ActionDef && ActionDef->IsEnabled()) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this, HandleRef = HandleVariant.ToSharedRef()](ECheckBoxState NewState)
				{
					const bool bEnable = NewState == ECheckBoxState::Checked;
					TransactEventCollection(LOCTEXT("ToggleActionEnabled", "Toggle action enabled"), [&](FSubsonicEventCollectionDefinition& Definition)
					{
						if (FSubsonicEventActionDefinition* ActionDef = Definition.FindMutableAction(HandleRef->GetAction()))
						{
							ActionDef->SetEnabled(bEnable);
						}
					});
				})
			];

			// Optional custom icon supplied by the action's editor-only hook; collapsed when none.
			NameBox->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 4.0f, 0.f)
			[
				SNew(SImage)
				.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
				.ColorAndOpacity_Lambda([this, HandleRef = HandleVariant.ToSharedRef()]()
				{
					if (const USubsonicEventCollection* IconCollection = GetEventCollection())
					{
						const FSubsonicEventActionDefinition* ActionDef = EventCollectionEditorPrivate::FindEffectiveAction(*IconCollection, HandleRef->GetAction());
						if (!ActionDef)
						{
							const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
							if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
							{
								return SubsonicStyle->GetSlateColor("SubsonicEditor.Color.Warning");
							}
						}
					}

					return FSlateColor::UseForeground();
				})
				.Image_Lambda([this, HandleRef = HandleVariant.ToSharedRef()]() -> const FSlateBrush*
				{
					if (const USubsonicEventCollection* IconCollection = GetEventCollection())
					{
						if (const FSubsonicEventActionDefinition* ActionDef = EventCollectionEditorPrivate::FindEffectiveAction(*IconCollection, HandleRef->GetAction()))
						{
							if (const FSubsonicEventActionBase* ActionBase = ActionDef->GetAction().GetPtr())
							{
								return ActionBase->GetEditorIcon();
							}
							else
							{
								const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
								if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
								{
									return SubsonicStyle->GetBrush("SubsonicEditor.Alert.Triangle");
								}
							}
						}
					}
					return nullptr;
				})
			];
		}

		NameBox->AddSlot()
		.VAlign(VAlign_Center)
		.FillWidth(1.0f)
		.Padding(0.f, 0.f, 5.0f, 0.f)
		[
			// Inherited or disabled rows show the same name / action widgets, greyed and non-interactive.
			// The enable checkbox sits outside this box so it stays interactive while the content grays.
			SNew(SBox)
			.IsEnabled_Lambda([this, EnableHandle = HandleVariant.ToSharedRef(), bIsInherited]()
			{
				if (bIsInherited)
				{
					return false;
				}
				const USubsonicEventCollection* EnableCollection = GetEventCollection();
				if (!EnableCollection)
				{
					return true;
				}
				if (EnableHandle->IsAction())
				{
					const FSubsonicEventActionDefinition* ActionDef = EventCollectionEditorPrivate::FindEffectiveAction(*EnableCollection, EnableHandle->GetAction());
					return ActionDef ? ActionDef->IsEnabled() : true;
				}
				return EventCollectionEditorPrivate::IsEventEnabled(*EnableCollection, EnableHandle->GetEvent().EventName);
			})
			[
				NameWidget.ToSharedRef()
			]
		];


		if (HandleVariant->IsEvent())
		{
			NameBox->AddSlot()
			.VAlign(VAlign_Center)
			.AutoWidth()
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.IsEnabled(!bIsInherited)
				.OnClicked_Lambda([this, HandleRef]()
				{
					TransactEventCollection(LOCTEXT("ToggleEventAccessor", "Toggle event accessor"), [&](FSubsonicEventCollectionDefinition& Definition)
					{
						FSubsonicEvent* Event = Definition.FindMutableEvent(HandleRef->GetEvent());
						if (!Event)
						{
							return;
						}
						const bool bWasPublic = Event->GetAccess() == ESubsonicMemberAccess::Public;
						Event->SetAccess(bWasPublic ? ESubsonicMemberAccess::Private : ESubsonicMemberAccess::Public);
						if (bWasPublic)
						{
							// Demoting to Private: auto-audition is meaningless for a non-executable event, so clear it.
							const FGameplayTag EventTag = FGameplayTag::RequestGameplayTag(HandleRef->GetEvent().EventName, false /* ErrorIfNotFound */);
							Definition.SetAutoAudition(EventTag, false);
						}
					});
					return FReply::Handled();
				})
				.ToolTipText_Lambda([this, HandleRef]()
				{
					if (const USubsonicEventCollection* Collection = GetEventCollection())
					{
						if (const FSubsonicEvent* Event = EventCollectionEditorPrivate::FindEffectiveEvent(*Collection, HandleRef->GetEvent().EventName))
						{
							if (Event->GetAccess() == ESubsonicMemberAccess::Public)
							{
								return LOCTEXT("IsEventPublic_Tooltip", "Event can be executed from outside of internal actions.");
							}
						}
					}
					return LOCTEXT("IsEventPrivate_Tooltip", "Event can only be executed from actions contained in this event collection (not from external scripts or other collections).");
				})
				.ForegroundColor(FSlateColor::UseForeground())
				.ContentPadding(0)
				.IsFocusable(false)
				[
					SNew(SImage)
					.Image_Lambda([this, HandleRef]()
					{
						if (const USubsonicEventCollection* Collection = GetEventCollection())
						{
							if (const FSubsonicEvent* Event = EventCollectionEditorPrivate::FindEffectiveEvent(*Collection, HandleRef->GetEvent().EventName); Event && Event->GetAccess() == ESubsonicMemberAccess::Public)
							{
								return FAppStyle::GetBrush("Kismet.VariableList.ExposeForInstance");
							}
						}

						return FAppStyle::GetBrush("Kismet.VariableList.HideForInstance");
					})
					.ColorAndOpacity(FSlateColor::UseForeground())
					.DesiredSizeOverride(FVector2D(16.f, 16.f))
				]
			];
			NameBox->AddSlot()
			.VAlign(VAlign_Center)
			.AutoWidth()
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				// Auto-audition is a per-collection editor preference, so the toggle stays enabled even on an
				// inherited (ancestor) row -- the child controls whether the event auto-fires in its own preview.
				// It is only disabled for Private events, which cannot auto-audition.
				.IsEnabled_Lambda([this, HandleRef]()
				{
					if (const USubsonicEventCollection* Collection = GetEventCollection())
					{
						if (const FSubsonicEvent* Event = EventCollectionEditorPrivate::FindEffectiveEvent(*Collection, HandleRef->GetEvent().EventName))
						{
							return Event->GetAccess() == ESubsonicMemberAccess::Public;
						}
					}
					return false;
				})
				.OnClicked_Lambda([this, HandleRef]()
				{
					// Auto-audition now lives in the definition's EventMetadata sidecar, not on FSubsonicEvent.
					// Writing the sidecar by tag works for local and inherited rows alike.
					TransactEventCollection(LOCTEXT("ToggleAutoAudition", "Toggle event auto audition"), [&](FSubsonicEventCollectionDefinition& Definition)
					{
						const FGameplayTag EventTag = FGameplayTag::RequestGameplayTag(HandleRef->GetEvent().EventName, false /* ErrorIfNotFound */);
						Definition.SetAutoAudition(EventTag, !Definition.GetAutoAudition(EventTag));
					});
					return FReply::Handled();
				})
				.ToolTipText_Lambda([this, HandleRef]()
				{
					if (const USubsonicEventCollection* Collection = GetEventCollection())
					{
						const FGameplayTag EventTag = FGameplayTag::RequestGameplayTag(HandleRef->GetEvent().EventName, false /* ErrorIfNotFound */);
						if (Collection->GetDefinition().GetAutoAudition(EventTag))
						{
							return LOCTEXT("AutoAuditionEnabled_Tooltip", "Auto Audition is enabled. Event will execute automatically when audition starts.");
						}
					}
					return LOCTEXT("AutoAuditionDisabled_Tooltip", "Auto Audition is disabled. Click to enable.");
				})
				.Visibility_Lambda([this, HandleRef, IsHovered]()
				{
					if (IsHovered())
					{
						return EVisibility::Visible;
					}

					if (const USubsonicEventCollection* Collection = GetEventCollection())
					{
						const FGameplayTag EventTag = FGameplayTag::RequestGameplayTag(HandleRef->GetEvent().EventName, false /* ErrorIfNotFound */);
						if (Collection->GetDefinition().GetAutoAudition(EventTag))
						{
							return EVisibility::Visible;
						}
					}
					return EVisibility::Hidden;
				})
				.ForegroundColor(FSlateColor::UseForeground())
				.ContentPadding(0)
				.IsFocusable(false)
				[
					SNew(SImage)
					.Image(&EventCollectionEditorPrivate::GetSlateBrushSafe("SubsonicEditor.Audition.Small"))
					.ColorAndOpacity_Lambda([this, HandleRef]() -> FSlateColor
					{
						if (const USubsonicEventCollection* Collection = GetEventCollection())
						{
							const FGameplayTag EventTag = FGameplayTag::RequestGameplayTag(HandleRef->GetEvent().EventName, false /* ErrorIfNotFound */);
							if (Collection->GetDefinition().GetAutoAudition(EventTag))
							{
								const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
								if (ensureMsgf(SubsonicStyle, TEXT("Missing slate style 'SubsonicStyle'")))
								{
									return SubsonicStyle->GetSlateColor("SubsonicEditor.Color.Audition");
								}
							}
						}
						return FSlateColor::UseForeground();
					})
					.DesiredSizeOverride(FVector2D(16.f, 16.f))
				]
			];
			NameBox->AddSlot()
			.VAlign(VAlign_Center)
			.AutoWidth()
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.OnClicked_Lambda([this, HandleRef]()
				{
					ExecutePreviewEvent(HandleRef->GetEvent());
					return FReply::Handled();
				})
				.ToolTipText(LOCTEXT("Test Execute", "Execute the given event using the editor world as a test."))
				.ForegroundColor(FSlateColor::UseForeground())
				.ContentPadding(0)
				.IsFocusable(false)
				[
					SNew(SImage)
					.Image(&EventCollectionEditorPrivate::GetSlateBrushSafe("SubsonicEditor.Play.Small"))
					.ColorAndOpacity_Lambda([this, EventName = HandleRef->GetEvent().EventName]() -> FSlateColor
					{
						if (const double* LerpTime = EventExecuteLerpTimes.Find(EventName))
						{
							const double Elapsed = FMath::Max(0.0, FSlateApplication::Get().GetCurrentTime() - *LerpTime);
							if (Elapsed < EventCollectionEditorPrivate::IconLerpDuration)
							{
								const float Alpha = static_cast<float>(Elapsed / EventCollectionEditorPrivate::IconLerpDuration);
								const FLinearColor ForegroundColor = FStyleColors::Foreground.GetSpecifiedColor();
								return FSlateColor(FLinearColor::LerpUsingHSV(FLinearColor::Green, ForegroundColor, Alpha));
							}
						}
						return FSlateColor::UseForeground();
					})
					.DesiredSizeOverride(FVector2D(16.f, 16.f))
					.Visibility_Lambda([this, EventName = HandleRef->GetEvent().EventName, IsHovered]()
					{
						if (IsHovered())
						{
							return EVisibility::Visible;
						}

						if (const double* LerpTime = EventExecuteLerpTimes.Find(EventName))
						{
							const double Elapsed = FMath::Max(0.0, FSlateApplication::Get().GetCurrentTime() - *LerpTime);
							if (Elapsed < EventCollectionEditorPrivate::IconLerpDuration)
							{
								return EVisibility::Visible;
							}
						}
						return EVisibility::Hidden;
					})
				]
			];
		}

		TSharedRef<SWidget> RowContent =
			SNew(SBox)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.Padding(RowIndent, 5.0f, 5.0f, 5.0f)
			[
				SAssignNew(RowBox, SHorizontalBox)
				+ SHorizontalBox::Slot()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Fill)
				[ NameBox ]
			];

		// Trailing slot: a delete (trash) button on local rows, replaced by a lock (override) / unlock
		// (revert) toggle on rows backed by an ancestor. Inherited action rows keep the trash glyph but
		// disabled (an inherited action cannot be deleted; override the owning event first).
		TSharedRef<SWidget> TrashOrToggleButton = SNullWidget::NullWidget;
		if (HandleVariant->IsEvent() && (bIsInherited || bIsOverridden))
		{
			const FName ToggleBrushName = bIsOverridden ? FName("DetailsView.OverrideHere") : FName("DetailsView.OverrideNone");
			const FText ToggleToolTip = bIsOverridden
				? FText::Format(LOCTEXT("RevertEventToolTip_Format", "Revert event '{0}' to inherited (remove the local override)"), FText::FromName(RowEventName))
				: FText::Format(LOCTEXT("OverrideEventToolTip_Format", "Override inherited event '{0}' to edit it locally"), FText::FromName(RowEventName));

			TrashOrToggleButton = SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.OnClicked_Lambda([this, HandleRef, bIsOverridden]()
				{
					if (bIsOverridden)
					{
						TransactEventCollection(LOCTEXT("RevertEventDesc", "Revert event to inherited"), [&](FSubsonicEventCollectionDefinition& Definition)
						{
							const FGameplayTag EventTag = FGameplayTag::RequestGameplayTag(HandleRef->GetEvent().EventName, false /* ErrorIfNotFound */);
							Definition.RemoveEvent(HandleRef->GetEvent());
							// Drop any local auto-audition entry; the event reverts to inherited.
							Definition.SetAutoAudition(EventTag, false);
						});
					}
					else
					{
						TransactEventCollection(LOCTEXT("OverrideEventDesc", "Override inherited event"), [&](FSubsonicEventCollectionDefinition& Definition)
						{
							const FGameplayTag EventTag = FGameplayTag::RequestGameplayTag(HandleRef->GetEvent().EventName, false /* ErrorIfNotFound */);
							// Capture inherited auto-audition before AddEvent makes the tag local, then re-apply
							// it: DuplicateEvent no longer carries the flag (it moved off FSubsonicEvent).
							const bool bInheritedAutoAudition = Definition.GetAutoAudition(EventTag);
							if (const FSubsonicEvent* Inherited = Definition.FindEffectiveEvent(EventTag))
							{
								Definition.AddEvent(EventTag, CollectionUtilities::DuplicateEvent(*Inherited));
							}
							Definition.SetAutoAudition(EventTag, bInheritedAutoAudition);
						});
					}
					RebuildEventTree(true /* bRebuildListView */);
					return FReply::Handled();
				})
				.ToolTipText(ToggleToolTip)
				.ForegroundColor(FSlateColor::UseForeground())
				.ContentPadding(0)
				.IsFocusable(false)
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush(ToggleBrushName))
					.ColorAndOpacity(FSlateColor::UseForeground())
				];
		}
		else
		{
			TrashOrToggleButton = SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.IsEnabled(!bIsInherited)
				.OnClicked_Lambda([this, HandleRef]()
				{
					const FString HandleDesc = HandleRef->IsAction() ? HandleRef->GetAction().ToString() : HandleRef->GetEvent().ToString();
					FText TransactionDesc = FText::Format(LOCTEXT("RemoveHandleDescription", "Remove {0} from Subsonic Event Collection"), FText::FromString(HandleDesc));
					TransactEventCollection(TransactionDesc, [&](FSubsonicEventCollectionDefinition& Definition)
					{
						const FEventHandle& EventHandle = HandleRef->GetEvent();
						bool bAddedHandleItem = HandleRef->IsEvent()
							? Definition.RemoveEvent(EventHandle)
							: Definition.RemoveAction(HandleRef->GetAction());
						if (bAddedHandleItem)
						{
							RebuildEventTree(true /* bRebuildListView */);
						}
					});
					return FReply::Handled();
				})
				.ToolTipText(HandleRef->IsEvent()
					? FText::Format(LOCTEXT("DeleteEventToolTip_Format", "Delete event '{0}' from Subsonic Event Collection"), FText::FromName(HandleRef->GetEvent().EventName))
					: LOCTEXT("DeleteActionToolTip_Format", "Delete action from event"))
				.ForegroundColor(FSlateColor::UseForeground())
				.ContentPadding(0)
				.Visibility_Lambda([IsHovered]() { return IsHovered() ? EVisibility::Visible : EVisibility::Hidden; })
				.IsFocusable(false)
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Delete"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				];
		}

		// Duplicate (copy) control: action rows only, hover-revealed beside delete (mockup: "copy and
		// delete icons"). An event header has no single action to copy, so it gets no duplicate button.
		TSharedRef<SWidget> DuplicateButton = SNullWidget::NullWidget;
		if (HandleVariant->IsAction())
		{
			DuplicateButton = SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.IsEnabled(!bIsInherited)
				.OnClicked_Lambda([this, HandleRef]()
				{
					DuplicateAction(HandleRef->GetAction());
					return FReply::Handled();
				})
				.ToolTipText(LOCTEXT("DuplicateActionToolTip", "Duplicate this action"))
				.ForegroundColor(FSlateColor::UseForeground())
				.ContentPadding(0)
				.IsFocusable(false)
				.Visibility_Lambda([IsHovered]() { return IsHovered() ? EVisibility::Visible : EVisibility::Hidden; })
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Duplicate"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				];
		}

		RowBox->AddSlot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Center)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				DuplicateButton
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				TrashOrToggleButton
			]
		];

		// Action rows surface the reflected comment on the action's concrete struct as their tooltip;
		// rows with no action type set fall back to a placeholder.
		if (HandleVariant->IsAction())
		{
			RowContent->SetToolTipText(TAttribute<FText>::CreateLambda([this, HandleRef = HandleVariant.ToSharedRef()]()
			{
				if (const USubsonicEventCollection* TooltipCollection = GetEventCollection())
				{
					return EventCollectionEditorPrivate::GetActionTooltipText(*TooltipCollection, HandleRef->GetAction());
				}
				return LOCTEXT("ActionNotSet_Tooltip", "Action not set");
			}));
		}

		return RowContent;
	}

	TSharedRef<SWidget> FEventCollectionEditor::BuildEventCardHeader(const TSharedRef<FHandleVariant>& EventHandleRef)
	{
		const FName EventName = EventHandleRef->GetEvent().EventName;
		const bool bIsInherited = InheritedEventNames.Contains(EventName);
		const bool bIsOverridden = OverriddenEventNames.Contains(EventName);

		// Leading expand / collapse chevron. Toggles this event's entry in CollapsedEventNames; the card
		// body SBox visibility is bound to that set, so toggling needs no rebuild.
		return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(2.0f, 0.0f, 2.0f, 0.0f)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ContentPadding(0.0f)
			.IsFocusable(false)
			.ToolTipText(LOCTEXT("ToggleEventExpansion_Tooltip", "Expand or collapse this event's actions"))
			.OnClicked_Lambda([this, EventName]()
			{
				if (CollapsedEventNames.Contains(EventName))
				{
					CollapsedEventNames.Remove(EventName);
				}
				else
				{
					CollapsedEventNames.Add(EventName);
				}
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.Image_Lambda([this, EventName]()
				{
					return CollapsedEventNames.Contains(EventName)
						? FAppStyle::Get().GetBrush("TreeArrow_Collapsed")
						: FAppStyle::Get().GetBrush("TreeArrow_Expanded");
				})
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(2.0f, 0.0f, 4.0f, 0.0f)
		[
			// Enable / disable the event. Disabling cascades to every action; an event with any enabled
			// action reads as enabled (see EventCollectionEditorPrivate::IsEventEnabled). Disablement is
			// editable only on the owning local collection, so the toggle is off for inherited events; it
			// is also off for an event with no actions, where the derived state has nothing to toggle.
			SNew(SCheckBox)
			.IsEnabled_Lambda([this, EventName, bIsInherited]()
			{
				if (bIsInherited)
				{
					return false;
				}
				const USubsonicEventCollection* Collection = GetEventCollection();
				const FSubsonicEvent* Event = Collection ? EventCollectionEditorPrivate::FindEffectiveEvent(*Collection, EventName) : nullptr;
				return Event != nullptr && !Event->GetActionCollection().IsEmpty();
			})
			.ToolTipText(LOCTEXT("ToggleEventEnabled_Tooltip", "Enable or disable this event and all of its actions"))
			.IsChecked_Lambda([this, EventName]()
			{
				const USubsonicEventCollection* Collection = GetEventCollection();
				return (Collection && EventCollectionEditorPrivate::IsEventEnabled(*Collection, EventName))
					? ECheckBoxState::Checked
					: ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([this, EventHandleRef](ECheckBoxState NewState)
			{
				const bool bEnable = NewState == ECheckBoxState::Checked;
				TransactEvent(EventHandleRef->GetEvent(), LOCTEXT("ToggleEventEnabled", "Toggle event enabled"), [bEnable](FSubsonicEvent& Event)
				{
					for (FSubsonicEventActionDefinition& Action : Event.GetMutableActionCollection())
					{
						Action.SetEnabled(bEnable);
					}
				});
			})
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.0f, 0.0f, 4.0f, 0.0f)
		[
			SNew(SImage)
			.Image(FAppStyle::Get().GetBrush("GraphEditor.Event_16x"))
			.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		[
			BuildRowContent(EventHandleRef, bIsInherited, bIsOverridden, [](){ return true; })
		];
	}

	TSharedRef<SWidget> FEventCollectionEditor::BuildAddActionButton(const TSharedRef<FHandleVariant>& EventHandleRef)
	{
		const FName EventName = EventHandleRef->GetEvent().EventName;
		const bool bIsInherited = InheritedEventNames.Contains(EventName);
		const Core::FEventHandle EventHandle = EventHandleRef->GetEvent();

		// Clicking anywhere on the button opens the action-type menu.
		return SNew(SComboButton)
			.HasDownArrow(false)
			.IsEnabled(!bIsInherited)
			.ContentPadding(FMargin(4.0f, 4.0f, 6.0f, 4.0f))
			.ToolTipText(LOCTEXT("AddActionButton_Tooltip", "Add an action to this event"))
			.OnGetMenuContent_Lambda([this, EventHandle]()
			{
				return BuildAddActionMenu(EventHandle);
			})
			.ButtonContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 2.0f, 0.0f)
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Plus"))
					.DesiredSizeOverride(FVector2D(14.0f, 14.0f))
					.ColorAndOpacity(FStyleColors::AccentGreen)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("AddActionButton", "Add Action"))
					.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Fill)
				.Padding(6.0f, 2.0f, 6.0f, 2.0f)
				[
					SNew(SSeparator)
					.Orientation(Orient_Vertical)
					.Thickness(1.0f)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.ChevronDown"))
					.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			];
	}

	TSharedRef<SWidget> FEventCollectionEditor::BuildAddActionMenu(const Core::FEventHandle EventHandle)
	{
		using namespace UE::Subsonic::Core;

		FMenuBuilder MenuBuilder(true /* bShouldCloseWindowAfterMenuSelection */, nullptr);

		USubsonicEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr;
		if (!EditorSubsystem)
		{
			return MenuBuilder.MakeWidget();
		}

// 		MenuBuilder.BeginSection(NAME_None, LOCTEXT("AddActionMenuSection", "Add Action"));
		EditorSubsystem->ForEachActionStruct([this, &MenuBuilder, EventHandle](const UScriptStruct& ActionStruct)
		{
			if (ActionStruct.HasMetaData("Hidden") || ActionStruct.HasMetaData("Abstract"))
			{
				return;
			}

			const FSlateBrush* EntryIcon = FAppStyle::Get().GetBrush("Icons.Event");
			TInstancedStruct<FSubsonicEventActionBase> ProbeAction;
			ProbeAction.InitializeAsScriptStruct(&ActionStruct);
			if (const FSubsonicEventActionBase* ActionBase = ProbeAction.GetPtr())
			{
				if (const FSlateBrush* CustomIcon = ActionBase->GetEditorIcon())
				{
					EntryIcon = CustomIcon;
				}
			}

			TSharedRef<SWidget> EntryContent = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(SImage)
				.Image(EntryIcon)
				.DesiredSizeOverride(FVector2D(16.f, 16.f))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(ActionStruct.GetDisplayNameText())
			];

			MenuBuilder.AddMenuEntry(
				FUIAction(FExecuteAction::CreateLambda([this, EventHandle, &ActionStruct]()
				{
					AddActionOfType(EventHandle, &ActionStruct);
				})),
				EntryContent,
				NAME_None,
				ActionStruct.GetToolTipText());
		});
// 		MenuBuilder.EndSection();

		return MenuBuilder.MakeWidget();
	}

	TSharedRef<ITableRow> FEventCollectionEditor::OnEventList_GenerateCard(TSharedPtr<FHandleVariant> EventHandle, const TSharedRef<STableViewBase>& TableView)
	{
		TSharedRef<SHandleVariantTableRow> CardRow = SNew(SHandleVariantTableRow, TableView)
			.ShowSelection(false)
			.Padding(FMargin(4.f, 4.f, 4.f, 0.f));

		if (!EventHandle.IsValid() || !EventHandle->IsEvent())
		{
			return CardRow;
		}

		const FName EventName = EventHandle->GetEvent().EventName;

		// Each event card owns a nested list of its action rows, sourced from the event handle's own
		// action-handle array. That address is stable and kept alive by this card (the lambdas below
		// capture EventHandle), so a tree rebuild -- which allocates fresh handles -- never frees the
		// storage a still-live card is reading. The list is registered so single selection can be
		// coordinated across every card and the outer event list (see the selection handlers below).
		// Rows reuse OnEventTree_GenerateRow to keep one row builder and drag/drop path.
		TSharedRef<SListView<TSharedPtr<FHandleVariant>>> ActionList = SNew(SListView<TSharedPtr<FHandleVariant>>)
			.ListItemsSource(&EventHandle->GetActionRowHandles())
			.OnGenerateRow(this, &FEventCollectionEditor::OnEventTree_GenerateRow)
			.OnSelectionChanged(this, &FEventCollectionEditor::OnActionList_SelectionChanged)
			.SelectionMode(ESelectionMode::Single);

		ActionListViews.Add(ActionList);

		CardRow->SetContent(
			SNew(SSubsonicEventCard)
			.IsSelected_Lambda([this, EventHandle]()
			{
				return EventListView.IsValid() && EventListView->GetSelectedItems().Contains(EventHandle);
			})
			.HeaderContent()
			[
				BuildEventCardHeader(EventHandle.ToSharedRef())
			]
			.BodyContent()
			[
				SNew(SBox)
				.Visibility_Lambda([this, EventName]()
				{
					return CollapsedEventNames.Contains(EventName) ? EVisibility::Collapsed : EVisibility::Visible;
				})
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						ActionList
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Left)
					.Padding(0.0f, 4.0f, 4.0f, 0.0f)
					[
						BuildAddActionButton(EventHandle.ToSharedRef())
					]
				]
			]
		);

		return CardRow;
	}

	void FEventCollectionEditor::OnEventList_SelectionChanged(TSharedPtr<FHandleVariant> EventHandle, ESelectInfo::Type SelectInfo)
	{
		if (bIsSyncingSelection)
		{
			return;
		}

		// A null handle with Direct select info is selection lost to a list rebuild (handles are
		// recreated each RebuildEventTree); ignore it so the Inspector stays on the last selection.
		// A null handle with OnMouseClick is a genuine empty-space deselect and falls through to clear.
		if (!EventHandle.IsValid() && SelectInfo != ESelectInfo::OnMouseClick)
		{
			return;
		}

		// Selecting an event clears every action list so only one row is highlighted at a time.
		bIsSyncingSelection = true;
		for (const TWeakPtr<SListView<TSharedPtr<FHandleVariant>>>& ActionListWeak : ActionListViews)
		{
			if (const TSharedPtr<SListView<TSharedPtr<FHandleVariant>>> ActionList = ActionListWeak.Pin())
			{
				ActionList->ClearSelection();
			}
		}
		bIsSyncingSelection = false;

		OnEventTree_RowSelected(EventHandle, SelectInfo);
	}

	void FEventCollectionEditor::OnActionList_SelectionChanged(TSharedPtr<FHandleVariant> ActionHandle, ESelectInfo::Type SelectInfo)
	{
		if (bIsSyncingSelection)
		{
			return;
		}

		// A null handle with Direct select info is selection lost to a list rebuild; ignore it. A null
		// handle with OnMouseClick is a genuine empty-space deselect and falls through to clear.
		if (!ActionHandle.IsValid() && SelectInfo != ESelectInfo::OnMouseClick)
		{
			return;
		}

		// Selecting an action clears the event list and every other action list, leaving the source
		// list untouched so its highlight survives.
		bIsSyncingSelection = true;
		if (EventListView.IsValid())
		{
			EventListView->ClearSelection();
		}
		for (const TWeakPtr<SListView<TSharedPtr<FHandleVariant>>>& ActionListWeak : ActionListViews)
		{
			if (const TSharedPtr<SListView<TSharedPtr<FHandleVariant>>> ActionList = ActionListWeak.Pin())
			{
				if (!ActionList->GetSelectedItems().Contains(ActionHandle))
				{
					ActionList->ClearSelection();
				}
			}
		}
		bIsSyncingSelection = false;

		OnEventTree_RowSelected(ActionHandle, SelectInfo);
	}

	void FEventCollectionEditor::OnEventTree_RowSelected(TSharedPtr<FHandleVariant> HandleVariant, ESelectInfo::Type SelectInfo)
	{
		if (TreeDetailsView.IsValid())
		{
			if (!HandleVariant.IsValid())
			{
				// Deselect: clear the target so the Inspector customization finds no effective event and
				// renders empty.
				TreeDetailsView->Event = NAME_None;
				TreeDetailsView->ActionIndex = INDEX_NONE;
			}
			else if (HandleVariant->IsAction())
			{
				const FActionHandle ActionHandle = HandleVariant->GetAction();
				TreeDetailsView->Event = ActionHandle.Event.EventName;
				TreeDetailsView->ActionIndex = ActionHandle.Index;
			}
			else
			{
				TreeDetailsView->Event = HandleVariant->GetEvent().EventName;
				TreeDetailsView->ActionIndex = INDEX_NONE;
			}
		}

		if (EventTreeInspectorView.IsValid())
		{
			EventTreeInspectorView->ForceRefresh();
		}
	}

	void FEventCollectionEditor::SelectEventInTree(FName EventName)
	{
		if (!EventListView.IsValid())
		{
			return;
		}
		for (const TSharedPtr<FHandleVariant>& Handle : EventTreeRootHandles)
		{
			if (Handle.IsValid() && Handle->IsEvent() && Handle->GetEvent().EventName == EventName)
			{
				EventListView->SetSelection(Handle, ESelectInfo::Direct);
				return;
			}
		}
	}

	void FEventCollectionEditor::ExpandAllEvents()
	{
		CollapsedEventNames.Reset();
	}

	void FEventCollectionEditor::CollapseAllEvents()
	{
		CollapsedEventNames.Reset();
		for (const TSharedPtr<FHandleVariant>& RootHandle : EventTreeRootHandles)
		{
			if (RootHandle.IsValid() && RootHandle->IsEvent())
			{
				CollapsedEventNames.Add(RootHandle->GetEvent().EventName);
			}
		}
	}

	void FEventCollectionEditor::TryInvokeTab(FName TabName) const
	{
		if (TabManager.IsValid())
		{
			TabManager->TryInvokeTab(TabName);
		}
	}

	void FEventCollectionEditor::RebuildEventTree(bool bRebuildListView)
	{
		ActionComboValues.Reset();
		ActionListViews.Reset();
		EventTreeRootHandles.Reset();
		InheritedEventNames.Reset();
		OverriddenEventNames.Reset();

		if (!GEditor)
		{
			return;
		}

		USubsonicEventCollection* EventCollection = GetEventCollection();
		if (!EventCollection)
		{
			return;
		}

		// Remove Lerp entries for events no longer in the effective set (renamed, deleted, or an
		// inherited source removed). Membership is the effective view so an inherited event's
		// play-flash state is not evicted on every rebuild.
		if (EventExecuteLerpTimes.Num() > 0)
		{
			for (auto It = EventExecuteLerpTimes.CreateIterator(); It; ++It)
			{
				if (!EventCollectionEditorPrivate::FindEffectiveEvent(*EventCollection, It->Key))
				{
					It.RemoveCurrent();
				}
			}
		}

		FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		CollectionView = PropertyEditor.CreateSingleProperty(EventCollection, USubsonicEventCollection::GetDefinitionPropertyName(), { });

		if (USubsonicEditorSubsystem* EditorSubsystem = GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>())
		{
			EditorSubsystem->ForEachActionStruct([this](const UScriptStruct& ActionStruct)
			{
				if (!ActionStruct.HasMetaData("Hidden"))
				{
					ActionComboValues.Add(MakeShared<FString>(ActionStruct.GetFName().ToString()));
				}
			});
		}

		// Seed root handles from the EFFECTIVE event set (local + inherited) so inherited ancestor
		// events render in the tree. Inherited-only tags are tracked in InheritedEventNames; local
		// tags that shadow an ancestor entry are tracked in OverriddenEventNames. The row generator
		// reads both to render inherited rows disabled and drive the lock / revert toggle.
		struct FEffectiveEventEntry
		{
			FGameplayTag Tag;
			const FSubsonicEvent* Event = nullptr;
			bool bIsInherited = false;
		};

		const FSubsonicEventCollectionDefinition& Definition = EventCollection->GetDefinition();

		TArray<FEffectiveEventEntry> SortedEvents;
		Definition.ForEachEffectiveEvent(
		[this, &SortedEvents](const FGameplayTag& Tag, const FSubsonicEvent& Event, bool bIsInherited, const Core::FEventCollectionAncestorMetadata&)
		{
			const bool bPassesFilter = EventViewFilter.IsEmpty()
				|| Tag.GetTagName().ToString().Contains(EventViewFilter)
				|| Event.GetActionCollection().ContainsByPredicate([this](const FSubsonicEventActionDefinition& Action)
				{
					const UScriptStruct* Struct = Action.GetAction().GetScriptStruct();
					return Struct && Struct->GetDisplayNameText().ToString().Contains(EventViewFilter);
				});
			if (!bPassesFilter)
			{
				return;
			}

			SortedEvents.Add({ Tag, &Event, bIsInherited });
			if (bIsInherited)
			{
				InheritedEventNames.Add(Tag.GetTagName());
			}
		});

		// A local event whose tag also exists in an ancestor is an override (not purely local).
		for (const TPair<FGameplayTag, FSubsonicEvent>& LocalEvent : Definition.GetEvents())
		{
			for (const FSubsonicEventCollectionDefinition* Ancestor : Definition.GetEffectiveAncestors())
			{
				if (Ancestor && Ancestor->FindEvent(LocalEvent.Key))
				{
					OverriddenEventNames.Add(LocalEvent.Key.GetTagName());
					break;
				}
			}
		}

		SortedEvents.Sort([](const FEffectiveEventEntry& A, const FEffectiveEventEntry& B)
		{
			return A.Tag.GetTagName().LexicalLess(B.Tag.GetTagName());
		});
		for (const FEffectiveEventEntry& Entry : SortedEvents)
		{
			FHandleVariant EventVariant;
			const FEventHandle EventHandle = { .Collection = EventCollection->GetHandle(), .EventName = Entry.Tag.GetTagName() };
			EventVariant.Set(EventHandle);
			TSharedPtr<FHandleVariant> EventPtr = MakeShared<FHandleVariant>(MoveTemp(EventVariant));
			EventTreeRootHandles.Add(EventPtr);

			TArray<TSharedPtr<FHandleVariant>>& ChildHandles = EventPtr->GetActionRowHandles();
			int32 ActionIndex = 0;
			for (const FSubsonicEventActionDefinition& ActionDefinition : Entry.Event->GetActionCollection())
			{
				FHandleVariant ActionVariant;
				const FActionHandle ActionHandle = { .Event = EventHandle, .Index = ActionIndex++ };
				ActionVariant.Set(ActionHandle);
				ChildHandles.Add(MakeShared<FHandleVariant>(MoveTemp(ActionVariant)));
			}
		}

		if (bRebuildListView && EventListView.IsValid())
		{
			EventListView->RequestListRefresh();
		}
	}

	void FEventCollectionEditor::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
	{
		WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenu_SubsonicEventCollectionEditor", "Subsonic EventCollection Editor"));

		FDetailsViewArgs DetailViewArgs;
		DetailViewArgs.bHideSelectionTip = true;
		DetailViewArgs.NotifyHook = this;

		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

		VariablesDetailsView = PropertyModule.CreateDetailView(DetailViewArgs);
		InTabManager->RegisterTabSpawner(EventCollectionEditorPrivate::TabName_Variables, FOnSpawnTab::CreateLambda([ViewRef = VariablesDetailsView.ToSharedRef()](const FSpawnTabArgs&)
		{
			return SNew(SDockTab).Label(LOCTEXT("SubsonicEventCollectionVariablesTitle", "Variables")) [ ViewRef ];
		}))
		.SetDisplayName(LOCTEXT("VariablesTab", "Variables"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef())
		.SetIcon(FSlateIcon("SubsonicStyle", "SubsonicEditor.Variables"));

		InTabManager->RegisterTabSpawner(EventCollectionEditorPrivate::TabName_EventTree, FOnSpawnTab::CreateLambda([ViewRef = InitEventTreeView()](const FSpawnTabArgs& Args)
		{
			return SNew(SDockTab).Label(LOCTEXT("SubsonicEventCollectionEventsTreeTitle", "Event Tree")) [ ViewRef ];
		}))
		.SetDisplayName(LOCTEXT("EventTreeTab", "Event Tree"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Outliner"));


		DetailViewArgs.bAllowSearch = false;
		EventTreeInspectorView = PropertyModule.CreateDetailView(DetailViewArgs);
		InTabManager->RegisterTabSpawner(EventCollectionEditorPrivate::TabName_Inspector, FOnSpawnTab::CreateLambda([ViewRef = EventTreeInspectorView.ToSharedRef()](const FSpawnTabArgs&)
		{
			return SNew(SDockTab).Label(LOCTEXT("SubsonicEventCollectionInspectorTitle", "Inspector")) [ ViewRef ];
		}))
		.SetDisplayName(LOCTEXT("InspectorTab", "Inspector"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Properties"));
		TWeakPtr<FEventCollectionEditor> WeakThis(SharedThis(this));
		EventTreeInspectorView->SetExtensionHandler(MakeShared<FSubsonicPropertyBindingExtension>(
			[WeakThis](FName EventName)
			{
				if (TSharedPtr<FEventCollectionEditor> Editor = WeakThis.Pin())
				{
					// None = collection level parameters, so just invoke/bring focus to that tab
					if (EventName.IsNone())
					{
						Editor->GetTabManager()->TryInvokeTab(EventCollectionEditorPrivate::TabName_Variables);
					}
					else
					{
						Editor->SelectEventInTree(EventName);
					}
				}
			}
		));

		FAssetEditorToolkit::RegisterTabSpawners(InTabManager);
	}

	void FEventCollectionEditor::UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
	{
		FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);

		InTabManager->UnregisterTabSpawner(EventCollectionEditorPrivate::TabName_EventTree);
		InTabManager->UnregisterTabSpawner(EventCollectionEditorPrivate::TabName_Inspector);
		InTabManager->UnregisterTabSpawner(EventCollectionEditorPrivate::TabName_Variables);
	}

	FEventCollectionEditor::~FEventCollectionEditor()
	{
		if (USubsonicEventCollection* Collection = GetEventCollection())
		{
			Collection->GetMutableDefinition().GetOnStaleBindingsDetectedDelegate().Remove(StaleBindingsDelegateHandle);
		}

		StopAudition();

		if (GEditor)
		{
			GEditor->UnregisterForUndo(this);
		}
	}

	void FEventCollectionEditor::InitBindings()
	{
		using namespace UE::Subsonic::Core;
		using namespace UE::Subsonic::Core::BindingUtils;

		USubsonicEventCollection* Collection = GetEventCollection();
		if (!Collection)
		{
			return;
		}

		FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
		Definition.RemoveStaleBindings(Collection->GetHandle());
		BindingUtils::FOnStaleBindingsDetected& StaleBindingsDelegate = Definition.GetOnStaleBindingsDetectedDelegate();
		StaleBindingsDelegate.Remove(StaleBindingsDelegateHandle);

		// Register handler to show a confirmation dialog when a structural parameter change
		// (type or name change) would invalidate editor property bindings.
		StaleBindingsDelegateHandle = StaleBindingsDelegate.AddLambda([WeakCol = TWeakObjectPtr<USubsonicEventCollection>(Collection)](const FStaleBindingsMap& StaleBindings, EStaleBindingResponse& OutResponse)
		{
			// Ignore if another delegate handler responded that it reverted on stale binding detection.
			if (OutResponse != EStaleBindingResponse::Revert)
			{
				if (const USubsonicEventCollection* PinnedCol = WeakCol.Get())
				{
					BindingUtils::PromptForStaleBindings(PinnedCol->GetDefinition(), StaleBindings, OutResponse);
				}

				// Deferred to next tick: the current transaction must finish posting before
				// it can be rolled back. The lambda is intentionally fire-and-forget with
				// no captures from the surrounding stack, so no lifetime concerns arise.
				// bCanRedo is false because the reverted parameter change left stale bindings
				// that were declined -- re-applying it would reintroduce the same stale state.
				if (OutResponse == EStaleBindingResponse::Revert)
				{
					FTSTicker::GetCoreTicker().AddTicker(TEXT("SubsonicEventCollectionEditor::UndoParameterTransaction"), 0.0f, [](float)
					{
						if (GEditor)
						{
							GEditor->UndoTransaction(false /* bCanRedo */);
						}
						return false;
					});
				}
			}
		});
	}

	void FEventCollectionEditor::Init(const EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, USubsonicEventCollection& InEventCollection)
	{
		// Support undo/redo
		InEventCollection.SetFlags(RF_Transactional);

		if (GEditor)
		{
			GEditor->RegisterForUndo(this);
		}

		VariablesStack = FTabManager::NewStack()
			->SetSizeCoefficient(0.33f)
			->SetHideTabWell(true)
			->AddTab(EventCollectionEditorPrivate::TabName_Variables, ETabState::OpenedTab);

		EventTreeStack = FTabManager::NewStack()
			->SetSizeCoefficient(0.33f)
			->SetHideTabWell(true)
			->AddTab(EventCollectionEditorPrivate::TabName_EventTree, ETabState::OpenedTab);

		DetailsStack = FTabManager::NewStack()
			->SetSizeCoefficient(0.34f)
			->SetHideTabWell(true)
			->AddTab(EventCollectionEditorPrivate::TabName_Inspector, ETabState::OpenedTab);

		const TSharedRef<FTabManager::FLayout> StandaloneDefaultLayout = FTabManager::NewLayout("Standalone_SubsonicEventCollectionEditor_Layout_v8")
			->AddArea
			(
				FTabManager::NewPrimaryArea()
				->SetOrientation(Orient_Horizontal)
				->Split
				(
					VariablesStack.ToSharedRef()
				)
				->Split
				(
					EventTreeStack.ToSharedRef()
				)
				->Split
				(
					DetailsStack.ToSharedRef()
				)
			);

		FEventCollectionEditorCommands::Register();
		BuildTransport();

		{
			constexpr bool bCreateDefaultStandaloneMenu = true;
			constexpr bool bCreateDefaultToolbar = true;
			constexpr bool bToolbarFocusable = false;
			constexpr bool bUseSmallToolbarIcons = true;

			FAssetEditorToolkit::InitAssetEditor(
				Mode,
				InitToolkitHost,
				FName("SubsonicEventCollectionEditorApp"),
				StandaloneDefaultLayout,
				bCreateDefaultStandaloneMenu,
				bCreateDefaultToolbar,
				&InEventCollection,
				bToolbarFocusable,
				bUseSmallToolbarIcons);
		}

		USubsonicEventCollection* EventCollection = GetEventCollection();
		check(EventCollection);

		InitBindings();

		RebuildEventTree(true /* bRebuildListView */);

		if (VariablesDetailsView.IsValid())
		{
			VariablesView.Reset(NewObject<USubsonicCollectionVariablesView>());
			VariablesView->SetCollection(EventCollection);
			VariablesDetailsView->SetObject(VariablesView.Get());
		}

		if (EventTreeInspectorView.IsValid())
		{
			TreeDetailsView.Reset(NewObject<USubsonicEventTreeDetailsView>());
			TreeDetailsView->SetCollection(EventCollection);
			EventTreeInspectorView->SetObject(TreeDetailsView.Get());
		}

		RegenerateMenusAndToolbars();
		const FEventCollectionEditorCommands& Commands = FEventCollectionEditorCommands::Get();
		ToolkitCommands->MapAction(
			Commands.StartAudition,
			FExecuteAction::CreateSP(this, &FEventCollectionEditor::StartAudition));

		ToolkitCommands->MapAction(
			Commands.StopAudition,
			FExecuteAction::CreateSP(this, &FEventCollectionEditor::StopAudition));

		ToolkitCommands->MapAction(
			Commands.ToggleAudition,
			FExecuteAction::CreateSP(this, &FEventCollectionEditor::ToggleAudition));
	}

	TSharedRef<SWidget> FEventCollectionEditor::InitEventTreeView()
	{
		auto SetFilterString = [this](const FText& InFilterText)
		{
			EventViewFilter = InFilterText.ToString();
			RebuildEventTree(true /* bRebuildListView */);
		};
		return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.AutoWidth()
			.HAlign(HAlign_Right)
			[
				SNew(SButton)
				.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("ComboButton").ButtonStyle)
				.ContentPadding(FMargin(4.0f, 4.0f, 6.0f, 4.0f))
				.IsFocusable(false)
				.ToolTipText(LOCTEXT("AddEventToolTip", "Add a new event to the collection"))
				.OnClicked_Lambda([this]()
				{
					AddEvent();
					return FReply::Handled();
				})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 2.0f, 0.0f)
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Plus"))
						.DesiredSizeOverride(FVector2D(14.0f, 14.0f))
						.ColorAndOpacity(FStyleColors::AccentGreen)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("AddEventButtonLabel", "Add Event"))
						.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
					]
				]
			]
			+ SHorizontalBox::Slot()
			.Padding(6.f)
			.FillWidth(1.0f)
			[
				SNew(SSearchBox)
				.HintText(LOCTEXT("SearchDetailsHint", "Search"))
				.OnTextChanged_Lambda(SetFilterString)
				.AddMetaData<FTagMetaData>(TEXT("Details.Search"))
			]

			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Right)
			.AutoWidth()
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.OnClicked_Lambda([this]()
				{
					TransactEventCollection(LOCTEXT("ClearAllEventsDescription", "Clear all Subsonic Collection Events"), [&](Core::FSubsonicEventCollectionDefinition& Definition)
					{
						Definition.ClearEvents();
						RebuildEventTree(true /* bRebuildListView */);
					});
					return FReply::Handled();
				})
				.ToolTipText(LOCTEXT("DeleteAllEventsToolTip", "Delete all events in collection"))
				.ForegroundColor(FSlateColor::UseForeground())
				.ContentPadding(0)
				.IsFocusable(false)
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Delete"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Right)
			.AutoWidth()
			[
				SNew(SComboButton)
				.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
				.HasDownArrow(false)
				.ContentPadding(0)
				.ForegroundColor(FSlateColor::UseForeground())
				.ToolTipText(LOCTEXT("EventTreeOptionsToolTip", "Event tree options"))
				.OnGetMenuContent_Lambda([this]()
				{
					FMenuBuilder MenuBuilder(true, nullptr);
					MenuBuilder.AddMenuEntry(
						LOCTEXT("ExpandAllEvents", "Expand All"),
						LOCTEXT("ExpandAllEvents_Tooltip", "Expand all events in the tree"),
						FSlateIcon(),
						FUIAction(FExecuteAction::CreateSP(this, &FEventCollectionEditor::ExpandAllEvents))
					);
					MenuBuilder.AddMenuEntry(
						LOCTEXT("CollapseAllEvents", "Collapse All"),
						LOCTEXT("CollapseAllEvents_Tooltip", "Collapse all events in the tree"),
						FSlateIcon(),
						FUIAction(FExecuteAction::CreateSP(this, &FEventCollectionEditor::CollapseAllEvents))
					);
					return MenuBuilder.MakeWidget();
				})
				.ButtonContent()
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Filter"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SAssignNew(EventListView, SListView<TSharedPtr<FHandleVariant>>)
			.ListItemsSource(&EventTreeRootHandles)
			.OnGenerateRow(this, &FEventCollectionEditor::OnEventList_GenerateCard)
			.OnSelectionChanged(this, &FEventCollectionEditor::OnEventList_SelectionChanged)
			.SelectionMode(ESelectionMode::Single)
		];
	}

	void FEventCollectionEditor::TransactEvent(const FEventHandle EventHandle, FText Description, TFunctionRef<void(Core::FSubsonicEvent&)> TransactionFunc) const
	{
		using namespace UE::Subsonic::Core;

		if (USubsonicEventCollection* Collection = GetEventCollection())
		{
			if (FSubsonicEvent* Event = Collection->GetMutableDefinition().FindMutableEvent(EventHandle))
			{
				FScopedTransaction Transaction(Description);
				Collection->Modify();
				TransactionFunc(*Event);
			}
		}
	}

	void FEventCollectionEditor::TransactEventCollection(FText Description, TFunctionRef<void(FSubsonicEventCollectionDefinition&)> TransactionFunc) const
	{
		if (USubsonicEventCollection* Collection = GetEventCollection())
		{
			UE::Subsonic::Editor::TransactEventCollection(Description, *Collection, TransactionFunc);
		}
	}

	USubsonicEventCollection* FEventCollectionEditor::GetEventCollection() const
	{
		return Cast<USubsonicEventCollection>(GetEditingObject());
	}

	FName FEventCollectionEditor::GetToolkitFName() const
	{
		return FEventCollectionEditor::EditorName;
	}

	FText FEventCollectionEditor::GetBaseToolkitName() const
	{
		return LOCTEXT("AppLabel", "Subsonic Event Collection Editor");
	}

	FString FEventCollectionEditor::GetWorldCentricTabPrefix() const
	{
		return LOCTEXT("WorldCentricTabPrefix", "Subsonic Event Collection ").ToString();
	}

	FLinearColor FEventCollectionEditor::GetWorldCentricTabColorScale() const
	{
		if (const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
		{
			return Style->GetColor("SubsonicEventCollection.Color");
		}

		return FLinearColor(0.3f, 0.2f, 0.5f, 0.5f);
	}

	const FSlateBrush* FEventCollectionEditor::GetDefaultTabIcon() const
	{
		if (const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
		{
			if (const FSlateBrush* Brush = Style->GetBrush("SubsonicEditor.SubsonicEventCollection.Icon"))
			{
				return Brush;
			}
		}

		if (const FSlateBrush* NoBrush = FAppStyle::GetBrush("NoBrush"))
		{
			return NoBrush;
		}

		static const FSlateBrush NullBrush;
		return &NullBrush;
	}

	FLinearColor FEventCollectionEditor::GetDefaultTabColor() const
	{
		if (const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
		{
			return Style->GetColor("SubsonicEventCollection.Color");
		}

		return FAssetEditorToolkit::GetDefaultTabColor();
	}

	Core::FSubsonicEventActionDefinition* FEventCollectionEditor::InsertAction(const FEventCollectionEditor::FHandleVariant& InHandleVariant)
	{
		FSubsonicEventActionDefinition* NewAction= nullptr;

		const FText TransactionDesc = FText::Format(
			InHandleVariant.IsEvent()
			? LOCTEXT("AddActionToEndofEventToolTip_Format", "Add action to end of event '{0}' array")
			: LOCTEXT("InsertActionInEventToolTip_Format", "Insert new action in event '{0}' array"),
			FText::FromName(InHandleVariant.GetEvent().EventName));

		TransactEventCollection(TransactionDesc, [&](FSubsonicEventCollectionDefinition& Definition)
		{
			const FEventHandle& EventHandle = InHandleVariant.GetEvent();
			int32 InsertIndex = InHandleVariant.IsEvent() ? INDEX_NONE : InHandleVariant.GetAction().Index;
			NewAction = Definition.AddAction(EventHandle, InsertIndex);
		});

		return NewAction;
	}

	void FEventCollectionEditor::AddActionOfType(const Core::FEventHandle EventHandle, const UScriptStruct* ActionStruct)
	{
		using namespace UE::Subsonic::Core;

		if (!ActionStruct)
		{
			return;
		}

		const FText TransactionDesc = FText::Format(
			LOCTEXT("AddTypedActionDescription", "Add '{0}' action to event '{1}'"),
			ActionStruct->GetDisplayNameText(),
			FText::FromName(EventHandle.EventName));

		TransactEventCollection(TransactionDesc, [&](FSubsonicEventCollectionDefinition& Definition)
		{
			if (FSubsonicEventActionDefinition* NewAction = Definition.AddAction(EventHandle, INDEX_NONE))
			{
				TInstancedStruct<FSubsonicEventActionBase> NewConfig;
				NewConfig.InitializeAsScriptStruct(ActionStruct);
				FSubsonicEventActionBase::InitializeDefaultActionName(NewConfig, EventHandle);
				NewAction->SetAction(MoveTemp(NewConfig));
			}
		});

		RebuildEventTree(true /* bRebuildListView */);
	}

	void FEventCollectionEditor::DuplicateAction(const Core::FActionHandle ActionHandle)
	{
		using namespace UE::Subsonic::Core;

		TransactEventCollection(LOCTEXT("DuplicateActionDescription", "Duplicate action"), [&](FSubsonicEventCollectionDefinition& Definition)
		{
			const FSubsonicEventActionDefinition* SourceAction = Definition.FindMutableAction(ActionHandle);
			if (!SourceAction)
			{
				return;
			}

			// Snapshot the source before inserting: AddAction can reallocate the action array and leave
			// SourceAction dangling. The copy carries the action's type, values, and enabled state.
			const FSubsonicEventActionDefinition ActionCopy = *SourceAction;
			if (FSubsonicEventActionDefinition* NewAction = Definition.AddAction(ActionHandle.Event, ActionHandle.Index + 1))
			{
				*NewAction = ActionCopy;
			}
		});

		RebuildEventTree(true /* bRebuildListView */);
	}

	void FEventCollectionEditor::AddEvent()
	{
		using namespace UE::Subsonic::Core;

		USubsonicEventCollection* Collection = GetEventCollection();
		if (!Collection)
		{
			return;
		}

		// Ignore the click while an unnamed event (no gameplay tag) is already pending a tag, so the tree
		// never accumulates multiple empty-tag events.
		if (Collection->GetDefinition().ContainsEvent(FGameplayTag()))
		{
			return;
		}

		TransactEventCollection(LOCTEXT("AddEventDescription", "Add new Subsonic event to collection"), [&](FSubsonicEventCollectionDefinition& Definition)
		{
			Definition.AddEvent();
		});

		RebuildEventTree(true /* bRebuildListView */);
	}

	void FEventCollectionEditor::MoveDroppedAction(const FActionHandle& SourceAction, const FHandleVariant& TargetHandle, EItemDropZone DropZone)
	{
		using namespace UE::Subsonic::Core;

		if (TargetHandle.IsAction() && SourceAction == TargetHandle.GetAction())
		{
			return;
		}

		TransactEventCollection(LOCTEXT("MoveActionDescription", "Move action in Subsonic Event Collection"), [&](FSubsonicEventCollectionDefinition& Definition)
		{
			FSubsonicEvent* SourceEvent = Definition.FindMutableEvent(SourceAction.Event);
			if (!SourceEvent)
			{
				return;
			}

			TArray<FSubsonicEventActionDefinition>& SourceActions = SourceEvent->GetMutableActionCollection();
			if (!SourceActions.IsValidIndex(SourceAction.Index))
			{
				return;
			}

			FSubsonicEvent* TargetEvent = Definition.FindMutableEvent(TargetHandle.GetEvent());
			if (!TargetEvent)
			{
				return;
			}

			const int32 TargetIndex = TargetHandle.IsEvent()
				? TargetEvent->GetActionCollection().Num()
				: TargetHandle.GetAction().Index;

			FSubsonicEventActionDefinition MovedAction = MoveTemp(SourceActions[SourceAction.Index]);
			SourceActions.RemoveAt(SourceAction.Index);

			int32 InsertAt = INDEX_NONE;
			const int32 SourceIndex = SourceAction.Index;
			switch (DropZone)
			{
				case EItemDropZone::AboveItem:
				{
					InsertAt = (TargetIndex > SourceIndex) ? TargetIndex - 1 : TargetIndex;
				}
				break;

				case EItemDropZone::BelowItem:
				{
					InsertAt = (TargetIndex >= SourceIndex) ? TargetIndex : TargetIndex + 1;
				}
				break;

				case EItemDropZone::OntoItem:
				default:
				{
					InsertAt = TargetIndex;
				}
				break;
			}

			TArray<FSubsonicEventActionDefinition>& TargetActions = TargetEvent->GetMutableActionCollection();
			if (InsertAt != INDEX_NONE && TargetActions.Num() >= InsertAt)
			{
				TargetActions.Insert(MoveTemp(MovedAction), InsertAt);
			}
			else
			{
				TargetActions.Add(MoveTemp(MovedAction));

			}
		});

		RebuildEventTree(true /* bRebuildListView */);
	}

	void FEventCollectionEditor::BuildTransport()
	{
		TSharedRef<FExtender> ToolbarExtender = MakeShared<FExtender>();
		ToolbarExtender->AddToolBarExtension(
			"Asset",
			EExtensionHook::After,
			GetToolkitCommands(),
			FToolBarExtensionDelegate::CreateLambda([this](FToolBarBuilder& ToolbarBuilder)
			{
				const FEventCollectionEditorCommands& Commands = FEventCollectionEditorCommands::Get();

				ToolbarBuilder.BeginSection("Transport");
				{
					ToolbarBuilder.BeginStyleOverride("Toolbar.BackplateLeft");
					{
						ToolbarBuilder.AddToolBarButton(Commands.StartAudition, NAME_None, { }, { },
							TAttribute<FSlateIcon>::Create([this]()
							{
								if (!PreviewExecutor.IsValid())
								{
									static const FSlateIcon IconInactive = FSlateIcon("SubsonicStyle", "SubsonicEditor.Play.Inactive.Valid");
									return IconInactive;
								}

								static const FSlateIcon IconActive = FSlateIcon("SubsonicStyle", "SubsonicEditor.Play.Active.Valid");
								return IconActive;
							})
						);
					}
					ToolbarBuilder.EndStyleOverride();

					ToolbarBuilder.BeginStyleOverride("Toolbar.BackplateRight");
					{
						ToolbarBuilder.AddToolBarButton(Commands.StopAudition, NAME_None, { }, { },
							TAttribute<FSlateIcon>::Create([this]()
							{
								if (PreviewExecutor.IsValid())
								{
									static const FSlateIcon IconActive = FSlateIcon("SubsonicStyle", "SubsonicEditor.Stop.Active");
									return IconActive;
								}

								static const FSlateIcon IconInactive = FSlateIcon("SubsonicStyle", "SubsonicEditor.Stop.Inactive");
								return IconInactive;
							})
						);
					}
					ToolbarBuilder.EndStyleOverride();
				}
				ToolbarBuilder.EndSection();
			})
		);

		AddToolbarExtender(ToolbarExtender);
	}

	void FEventCollectionEditor::ExecutePreviewEvent(const FEventHandle& EventHandle)
	{
		if (!PreviewExecutor.IsValid())
		{
			RestartAudition(false /* bAutoEventsEnabled */);
		}

		if (PreviewExecutor.IsValid())
		{
			PreviewExecutor->GetExecutor().ExecuteEvent(EventHandle.EventName, { });

			// Record Lerp start time for the play button green Lerp animation
			EventExecuteLerpTimes.Add(EventHandle.EventName, FSlateApplication::Get().GetCurrentTime());

			// Register an active timer on the event list to force repaints during the Lerp
			if (EventListView.IsValid())
			{
				EventListView->RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda(
					[this](double, float) -> EActiveTimerReturnType
					{
						const double Now = FSlateApplication::Get().GetCurrentTime();
						bool bAnyActive = false;
						for (auto It = EventExecuteLerpTimes.CreateIterator(); It; ++It)
						{
							if (Now - It->Value < EventCollectionEditorPrivate::IconLerpDuration)
							{
								bAnyActive = true;
							}
							else
							{
								It.RemoveCurrent();
							}
						}
						return bAnyActive ? EActiveTimerReturnType::Continue : EActiveTimerReturnType::Stop;
					}
				));
			}
		}
	}

	FName FEventCollectionEditor::GetEditorName() const
	{
		return FEventCollectionEditor::EditorName;
	}

	void FEventCollectionEditor::NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FEditPropertyChain* PropertyThatChanged)
	{
		using namespace UE::Subsonic::Core;

		// A change to the collection's inheritance references alters the effective event and parameter
		// surface, so the event tree, the Parameters view and the Inspector must re-derive their rows.
		// Match the references property anywhere in the chain (the chain root is the embedded
		// CollectionDefinition), mirroring USubsonicEventCollection::PostEditChangeChainProperty.
		const FName ReferencesPropertyName = FSubsonicEventCollectionDefinition::GetCollectionReferencesPropertyName();
		bool bIsReferencesChange = false;
		if (PropertyThatChanged)
		{
			for (FEditPropertyChain::TDoubleLinkedListNode* Node = PropertyThatChanged->GetHead(); Node; Node = Node->GetNextNode())
			{
				if (Node->GetValue() && Node->GetValue()->GetFName() == ReferencesPropertyName)
				{
					bIsReferencesChange = true;
					break;
				}
			}
		}

		if (bIsReferencesChange)
		{
			// Defer to next tick: the collection's PostEditChangeChainProperty rebinds parameters after
			// this returns, and the Parameters view that is mid-dispatch must not be rebuilt here.
			TWeakPtr<FEventCollectionEditor> WeakThis = SharedThis(this);
			FTSTicker::GetCoreTicker().AddTicker(TEXT("SubsonicEventCollectionEditor::RefreshOnReferencesChange"), 0.0f, [WeakThis](float)
			{
				if (TSharedPtr<FEventCollectionEditor> Editor = WeakThis.Pin())
				{
					Editor->RebuildEventTree(true /* bRebuildListView */);
					if (Editor->VariablesDetailsView.IsValid())
					{
						Editor->VariablesDetailsView->ForceRefresh();
					}
					if (Editor->EventTreeInspectorView.IsValid())
					{
						Editor->EventTreeInspectorView->ForceRefresh();
					}
				}
				return false;
			});
		}

		// Preserve the audition-parameter live-update behavior handled by the leaf overload.
		FNotifyHook::NotifyPostChange(PropertyChangedEvent, PropertyThatChanged);
	}

	void FEventCollectionEditor::NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged)
	{
		using namespace UE::Subsonic::Core;

		if (!PreviewExecutor.IsValid() || !TreeDetailsView.IsValid() || TreeDetailsView->ActionIndex < 0)
		{
			return;
		}

		const USubsonicEventCollection* Collection = GetEventCollection();
		if (!Collection)
		{
			return;
		}

		const FCollectionHandle CollectionHandle = Collection->GetHandle();
		const FActionHandle ActionHandle =
		{
			.Event = { .Collection = CollectionHandle, .EventName = TreeDetailsView->Event },
			.Index = TreeDetailsView->ActionIndex
		};

		const FSubsonicEventActionDefinition* ActionDef = Collection->GetDefinition().FindAction(ActionHandle);
		if (!ActionDef)
		{
			return;
		}

		const auto* PlayAction = ActionDef->GetAction().GetPtr<FSubsonicEventAction_GeneratorSourcePlay>();
		if (!PlayAction)
		{
			return;
		}

		const FExecutorScopeKey ScopeKey(PreviewExecutor->GetExecutor());
		USubsonicGeneratorSourceSubscriber* Subscriber = FindDeviceSubsystem<USubsonicGeneratorSourceSubscriber>(ScopeKey);
		if (!Subscriber)
		{
			return;
		}

		switch (PlayAction->Scope)
		{
			case ESubsonicExecutionScope::Global:
				Subscriber->SetParameters(PlayAction->Name, PlayAction->Context.SourceParameters);
				break;

			case ESubsonicExecutionScope::Executor:
				Subscriber->SetParameters(ScopeKey, PlayAction->Name, PlayAction->Context.SourceParameters);
				break;

			default:
				checkNoEntry();
		}
	}

	void FEventCollectionEditor::PostUndo(bool bSuccess)
	{
		FSlateApplication::Get().DismissAllMenus();
		RebuildEventTree(true /* bRebuildListView */);

		// The Parameters tab and the event Inspector are property customizations over view objects that
		// pull in the collection's data indirectly. An undo / redo that mutates the collection (for
		// example overriding or reverting an inherited parameter) does not otherwise prompt them to
		// rebuild, leaving stale rows -- an overridden-then-undone parameter would disappear from the
		// list entirely. Force both to refresh so they re-derive their rows from the restored data.
		if (VariablesDetailsView.IsValid())
		{
			VariablesDetailsView->ForceRefresh();
		}
		if (EventTreeInspectorView.IsValid())
		{
			EventTreeInspectorView->ForceRefresh();
		}

		FEditorUndoClient::PostUndo(bSuccess);
	}

	void FEventCollectionEditor::RestartAudition(bool bAutoEventsEnabled)
	{
		if (const USubsonicEventCollection* EventCollection = GetEventCollection())
		{
			if (FAudioDeviceManager* DeviceManager = GEngine->GetAudioDeviceManager())
			{
				if (FAudioDeviceHandle ActiveDevice = DeviceManager->GetActiveAudioDevice(); ActiveDevice.IsValid())
				{
					if (PreviewExecutor.IsValid())
					{
						PreviewExecutor->Unregister();
					}

					UObject* TransientObject = GetTransientPackageAsObject();
					check(TransientObject);
					PreviewExecutor.Reset(USubsonicEventCollectionExecutor::Create(*TransientObject, "PreviewExecutor", *EventCollection, ActiveDevice.GetDeviceID()));

					if (bAutoEventsEnabled)
					{
						const double LerpTime = FSlateApplication::Get().GetCurrentTime();
						const FSubsonicEventCollectionDefinition& CollectionDefinition = EventCollection->GetDefinition();

						// Iterate the EFFECTIVE event set so an inherited event whose authoring ancestor has
						// auto-audition set also auto-fires (GetAutoAudition resolves through ancestors),
						// consistent with the flag shown on inherited Inspector rows.
						CollectionDefinition.ForEachEffectiveEvent(
						[this, &CollectionDefinition, LerpTime](const FGameplayTag& Tag, const FSubsonicEvent& /*Event*/, bool /*bIsInherited*/, const Core::FEventCollectionAncestorMetadata&)
						{
							if (CollectionDefinition.GetAutoAudition(Tag))
							{
								PreviewExecutor->GetExecutor().ExecuteEvent(Tag.GetTagName(), { });
								EventExecuteLerpTimes.Add(Tag.GetTagName(), LerpTime);
							}
						});

						// Register an active timer to repaint during the Lerp
						if (EventExecuteLerpTimes.Num() > 0 && EventListView.IsValid())
						{
							EventListView->RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda(
								[this](double, float) -> EActiveTimerReturnType
								{
									const double Now = FSlateApplication::Get().GetCurrentTime();
									bool bAnyActive = false;
									for (auto It = EventExecuteLerpTimes.CreateIterator(); It; ++It)
									{
										if (Now - It->Value < EventCollectionEditorPrivate::IconLerpDuration)
										{
											bAnyActive = true;
										}
										else
										{
											It.RemoveCurrent();
										}
									}
									return bAnyActive ? EActiveTimerReturnType::Continue : EActiveTimerReturnType::Stop;
								}
							));
						}
					}
				}
			}
		}
	}

	void FEventCollectionEditor::StartAudition()
	{
		if (!PreviewExecutor.IsValid())
		{
			RestartAudition();
		}
	}

	void FEventCollectionEditor::StopAudition()
	{
		if (PreviewExecutor.IsValid())
		{
			PreviewExecutor->Unregister();
			PreviewExecutor.Reset();
		}
	}

	void FEventCollectionEditor::ToggleAudition()
	{
		if (PreviewExecutor.IsValid())
		{
			PreviewExecutor->Unregister();
			PreviewExecutor.Reset();
		}
		else
		{
			RestartAudition();
		}
	}
} // namespace UE::Subsonic::Editor
#undef LOCTEXT_NAMESPACE // SubsonicEditor
