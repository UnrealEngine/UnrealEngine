// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicPropertyBindingExtension.h"

#include "Algo/AnyOf.h"
#include "EdGraphSchema_K2.h"
#include "Features/IModularFeatures.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "PropertyHandle.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionViews.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicEditor"

namespace UE::Subsonic::Editor
{
	FSubsonicPropertyBindingExtension::FSubsonicPropertyBindingExtension(FNavigateToPropertyOwnerFunc InNavigateToPropertyOwner, FConfirmBindingEditFunc InConfirmBindingEdit)
		: NavigateToPropertyOwner(MoveTemp(InNavigateToPropertyOwner))
		, ConfirmBindingEdit(MoveTemp(InConfirmBindingEdit))
	{
	}

	namespace BindingExtensionPrivate
	{
		// Builds the ordered binding contexts for the parameters visible to EventName: the inherited
		// ancestor collection bags (added rightmost-first so the leftmost ancestor wins the later
		// name-dedup), then the local collection bag, then the event bag last (highest precedence).
		// Event entries are flagged bIsEventBinding for the navigation hyperlink. Mirrors the resolution
		// order used by FindStaleBindings / FindEffectiveCollectionParameterDesc.
		void BuildBindingContexts(const UE::Subsonic::Core::FSubsonicEventCollectionDefinition& CollectionDef, FName EventName, TArray<FSubsonicBindingContextStruct>& OutContexts)
		{
			using namespace UE::Subsonic::Core;

			constexpr FSlateBrush* NullIconBrush = nullptr;
			const FText CollectionDesc = LOCTEXT("BindingContext_CollectionDescription", "Collection");

			const TArray<const FSubsonicEventCollectionDefinition*> Ancestors = CollectionDef.GetEffectiveAncestors();
			for (int32 Index = Ancestors.Num() - 1; Index >= 0; --Index)
			{
				if (const UPropertyBag* AncestorBag = Ancestors[Index]->GetParameters().GetConstParameters().GetPropertyBagStruct())
				{
					OutContexts.Add(FSubsonicBindingContextStruct(AncestorBag, NullIconBrush, CollectionDesc));
				}
			}

			if (const UPropertyBag* CollectionBag = CollectionDef.GetParameters().GetConstParameters().GetPropertyBagStruct())
			{
				OutContexts.Add(FSubsonicBindingContextStruct(CollectionBag, NullIconBrush, CollectionDesc));
			}

			if (const FSubsonicEvent* Event = CollectionDef.FindEvent(EventName))
			{
				if (const UPropertyBag* EventBag = Event->GetParameters().GetConstParameters().GetPropertyBagStruct())
				{
					FSubsonicBindingContextStruct Context(EventBag, NullIconBrush, LOCTEXT("BindingContext_EventDescription", "Event"));
					Context.bIsEventBinding = true;
					OutContexts.Add(MoveTemp(Context));
				}
			}
		}

		// Builds the action-relative, dot/bracket-qualified path for a detail-row handle, matching the
		// form BindingUtils::MakePathName produces and BindingUtils::ResolvePropertyByPath consumes at
		// runtime: "Sound" for a top-level UPROPERTY, "Context.Sound" for a nested struct field,
		// "Modifiers[1].Sound" for an array element field, and "Context.SourceParameters.Parameters.Frequency"
		// for an FInstancedPropertyBag entry. Bindings are keyed by this path everywhere (Bindings map,
		// runtime GetParameter, stale-binding checks), so the editor must key by it too; the leaf FProperty
		// name only coincides with the path for top-level action properties.
		FName ComputeActionRelativePath(const TSharedPtr<IPropertyHandle>& LeafHandle, const UScriptStruct* ActionStruct)
		{
			if (!LeafHandle.IsValid() || !ActionStruct)
			{
				return NAME_None;
			}

			auto IsActionTopLevelMember = [ActionStruct](const FProperty* Property)
			{
				const UStruct* OwnerStruct = Property ? Property->GetOwnerStruct() : nullptr;
				return OwnerStruct && ActionStruct->IsChildOf(OwnerStruct);
			};

			TArray<FString, TInlineAllocator<4>> SegmentsLeafFirst;
			TSharedPtr<IPropertyHandle> CurrentHandle = LeafHandle;
			while (CurrentHandle.IsValid())
			{
				const int32 IndexInArray = CurrentHandle->GetIndexInArray();
				if (IndexInArray != INDEX_NONE)
				{
					// Array/set/map element: the element's own FProperty is the container's inner, so the
					// segment name comes from the parent (container) handle's FArrayProperty. The runtime
					// authors the identical "<ArrayName>[Index]" form (see FSubsonicEventAction_AudioComponentModify).
					const TSharedPtr<IPropertyHandle> ContainerHandle = CurrentHandle->GetParentHandle();
					const FProperty* ContainerProperty = ContainerHandle.IsValid() ? ContainerHandle->GetProperty() : nullptr;
					if (!ContainerProperty)
					{
						return NAME_None;
					}

					SegmentsLeafFirst.Add(FString::Printf(TEXT("%s[%d]"), *ContainerProperty->GetName(), IndexInArray));
					if (IsActionTopLevelMember(ContainerProperty))
					{
						break;
					}

					// Skip the container node itself; its name is already folded into the segment above.
					CurrentHandle = ContainerHandle->GetParentHandle();
					continue;
				}

				const FProperty* Property = CurrentHandle->GetProperty();

				// Skip UI-only indirection nodes that contribute no runtime path segment: the null-FProperty
				// FStructurePropertyNode that IPropertyHandle::AddChildStructure inserts to expand an
				// FInstancedStruct / FInstancedPropertyBag, and the FInstancedPropertyBag's own "Value"
				// member. ResolvePropertyByPath transitions straight from the bag property to the bag key,
				// so a bag entry like "Frequency" must follow its bag property "Parameters" with nothing
				// between -- neither "Value" nor the indirection node appears in the path.
				if (!Property || Property->GetOwnerStruct() == TBaseStructure<FInstancedPropertyBag>::Get())
				{
					CurrentHandle = CurrentHandle->GetParentHandle();
					continue;
				}

				SegmentsLeafFirst.Add(Property->GetName());
				if (IsActionTopLevelMember(Property))
				{
					break;
				}

				CurrentHandle = CurrentHandle->GetParentHandle();
			}

			// A valid CurrentHandle means the loop stopped on an action-owned member; an invalid one means
			// the walk ran off the top without finding the action root (not a bindable action property).
			if (!CurrentHandle.IsValid() || SegmentsLeafFirst.IsEmpty())
			{
				return NAME_None;
			}

			TStringBuilder<256> PathBuilder;
			for (int32 Index = SegmentsLeafFirst.Num() - 1; Index >= 0; --Index)
			{
				if (PathBuilder.Len() > 0)
				{
					PathBuilder.AppendChar(TEXT('.'));
				}
				PathBuilder.Append(SegmentsLeafFirst[Index]);
			}
			return FName(PathBuilder.ToView());
		}

		// Returns true when any of Paths is currently bound on the selected action. Used to detect that a
		// row is a descendant of a bound property (e.g. an element of a bound array): the binding drives
		// the whole value, so such rows are shown read-only and offer no binding widget of their own.
		bool IsAnyPathBound(const TWeakObjectPtr<USubsonicEventCollection>& WeakCollection, const TWeakObjectPtr<USubsonicEventTreeDetailsView>& WeakView, const TArray<FName>& Paths)
		{
			using namespace UE::Subsonic::Core;

			if (Paths.IsEmpty())
			{
				return false;
			}

			const USubsonicEventCollection* Collection = WeakCollection.Get();
			const USubsonicEventTreeDetailsView* DetailsView = WeakView.Get();
			if (!Collection || !DetailsView)
			{
				return false;
			}

			const FSubsonicEvent* Event = Collection->GetDefinition().FindEvent(DetailsView->Event);
			if (!Event)
			{
				return false;
			}

			const TArray<FSubsonicEventActionDefinition>& ActionCollection = Event->GetActionCollection();
			if (!ActionCollection.IsValidIndex(DetailsView->ActionIndex))
			{
				return false;
			}

			const FSubsonicEventActionBase* ActionBase = ActionCollection[DetailsView->ActionIndex].GetAction().GetPtr();
			if (!ActionBase)
			{
				return false;
			}

			for (const FName& Path : Paths)
			{
				if (!ActionBase->GetBoundParameterForProperty(Path).IsNone())
				{
					return true;
				}
			}
			return false;
		}
	} // namespace BindingExtensionPrivate

	bool FSubsonicPropertyBindingExtension::IsPropertyExtendable(const UClass* InObjectClass, const IPropertyHandle& InPropertyHandle) const
	{
		const FProperty* Property = InPropertyHandle.GetProperty();
		if (!Property || Property->HasMetaData("NoBinding"))
		{
			return false;
		}

		// NoBinding covers everything under the property it marks: a struct's fields and an array's elements, whose
		// own inner property carries no metadata.
		for (TSharedPtr<IPropertyHandle> ParentHandle = InPropertyHandle.GetParentHandle(); ParentHandle.IsValid(); ParentHandle = ParentHandle->GetParentHandle())
		{
			const FProperty* ParentProperty = ParentHandle->GetProperty();
			if (ParentProperty && ParentProperty->HasMetaData("NoBinding"))
			{
				return false;
			}
		}

		// Skip the base class struct-ID check; we supply our own binding context below.
		return true;
	}

	FPropertyBindingWidgetArgs FSubsonicPropertyBindingExtension::InitWidgetRow(
		USubsonicEventCollection& Collection,
		USubsonicEventTreeDetailsView& View,
		const FProperty* TargetProperty,
		FName PropertyPath,
		const TArray<FName>& AncestorPaths,
		FDetailWidgetRow& WidgetRow,
		const FNavigateToPropertyOwnerFunc& Navigate,
		const FConfirmBindingEditFunc& ConfirmEdit)
	{
		using namespace UE::Subsonic::Core;

		check(TargetProperty);

		TWeakObjectPtr<USubsonicEventCollection> WeakCollection(&Collection);
		TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView(&View);

		// Returns which parameter name (if any) is currently bound to PropertyPath.
		auto GetCurrentBindingParam = [WeakCollection, WeakView, PropertyPath]()
		{
			const USubsonicEventCollection* Collection = WeakCollection.Get();
			const USubsonicEventTreeDetailsView* DetailsView = WeakView.Get();
			if (Collection && DetailsView)
			{
				if (const FSubsonicEvent* Event = Collection->GetDefinition().FindEvent(DetailsView->Event))
				{
					const int32 Index = DetailsView->ActionIndex;
					const TArray<FSubsonicEventActionDefinition>& ActionCollection = Event->GetActionCollection();
					if (ActionCollection.IsValidIndex(Index))
					{
						if (const FSubsonicEventActionBase* ActionBase = ActionCollection[Index].GetAction().GetPtr())
						{
							return ActionBase->GetBoundParameterForProperty(PropertyPath);
						}
					}
				}
			}
			return FName();
		};

		// True when a strict ancestor of this row is bound (the row sits inside a bound container, e.g. an
		// element of a bound array). The binding drives the whole value, so the row is not editable.
		auto IsAncestorBound = [WeakCollection, WeakView, AncestorPaths]()
		{
			return BindingExtensionPrivate::IsAnyPathBound(WeakCollection, WeakView, AncestorPaths);
		};

		TSharedRef<SWidget> ValueWidget = WidgetRow.ValueContent().Widget;
		WidgetRow.ValueContent()
		[
			SNew(SBox)
			.IsEnabled_Lambda([GetCurrentBindingParam, IsAncestorBound]()
			{
				return GetCurrentBindingParam().IsNone() && !IsAncestorBound();
			})
			.ToolTip_Lambda([GetCurrentBindingParam, IsAncestorBound, ValueWidget]() -> TSharedPtr<IToolTip>
			{
				const FName CurrentParam = GetCurrentBindingParam();
				if (!CurrentParam.IsNone())
				{
					return SNew(SToolTip).Text(FText::Format(
						LOCTEXT("NotEditableWhenBound_Tooltip", "Parameter is currently bound to {0} (Remove binding to directly edit)"),
						FText::FromName(CurrentParam)));
				}
				if (IsAncestorBound())
				{
					return SNew(SToolTip).Text(LOCTEXT("NotEditableWhenContainerBound_Tooltip",
						"Driven by the bound parent parameter. Remove that binding to edit entries directly."));
				}
				return ValueWidget->GetToolTip();
			})
			[
				ValueWidget
			]
		];

		FPropertyBindingWidgetArgs Args;
		// FPropertyBindingWidgetArgs::Property is not const-correct; the binding widget only reads the property.
		Args.Property = const_cast<FProperty*>(TargetProperty);
		Args.bAllowNewBindings = false;
		Args.bAllowFunctionBindings = false;
		Args.bAllowUObjectFunctions = false;
		Args.bAllowStructMemberBindings = false;
		Args.BindButtonStyle = &FAppStyle::Get().GetWidgetStyle<FButtonStyle>("HoverHintOnly");

		Args.OnGenerateMenu = FOnGetContent::CreateLambda(
			[TargetProperty, PropertyPath, GetCurrentBindingParam, WeakCollection, WeakView, Navigate, ConfirmEdit]()
			{
				return GenerateBindingMenu(TargetProperty, PropertyPath, GetCurrentBindingParam, WeakCollection, WeakView, Navigate, ConfirmEdit);
			});

		Args.OnRemoveBinding = FOnRemoveBinding::CreateLambda(
			[WeakCollection, WeakView, PropertyPath, ConfirmEdit](FName /*InPropertyName*/)
			{
				RemoveBinding(WeakCollection, WeakView, PropertyPath, ConfirmEdit);
			});

		Args.OnCanRemoveBinding = FOnCanRemoveBinding::CreateLambda([GetCurrentBindingParam](FName)
		{
			return !GetCurrentBindingParam().IsNone();
		});

		Args.OnHasAnyBindings = FOnHasAnyBindings::CreateLambda([GetCurrentBindingParam]()
		{
			return !GetCurrentBindingParam().IsNone();
		});

		Args.CurrentBindingText = TAttribute<FText>::Create([GetCurrentBindingParam, WeakCollection, WeakView]()
		{
			return GetBindingText(GetCurrentBindingParam, WeakCollection, WeakView);
		});

		return Args;
	}

	TSharedRef<SWidget> FSubsonicPropertyBindingExtension::GenerateBindingMenu(
		const FProperty* TargetProperty,
		FName PropertyPath,
		TFunction<FName()> GetCurrentBindingParam,
		TWeakObjectPtr<USubsonicEventCollection> WeakCollection,
		TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView,
		const FNavigateToPropertyOwnerFunc& Navigate,
		const FConfirmBindingEditFunc& ConfirmEdit)
	{
		using namespace UE::Subsonic::Core;

		constexpr bool bInShouldCloseWindowAfterMenuSelection = true;
		TSharedPtr<const FUICommandList> NullCommandList;
		FMenuBuilder MenuBuilder(bInShouldCloseWindowAfterMenuSelection, NullCommandList);

		const USubsonicEventCollection* Collection = WeakCollection.Get();
		const USubsonicEventTreeDetailsView* DetailsView = WeakView.Get();
		if (!Collection || !DetailsView)
		{
			return MenuBuilder.MakeWidget();
		}

		// Rebuild binding contexts from live data each time the menu opens so that
		// renamed / removed parameters are never shown with stale names. Includes inherited
		// ancestor parameters; precedence (event > local collection > leftmost ancestor) is
		// realized by the last-writer-wins EntryMap dedup below.
		TArray<FSubsonicBindingContextStruct> BindingContextStructs;
		const FSubsonicEventCollectionDefinition& CollectionDef = Collection->GetDefinition();
		BindingExtensionPrivate::BuildBindingContexts(CollectionDef, DetailsView->Event, BindingContextStructs);

		struct FStructBindingEntry
		{
			int32 Index = INDEX_NONE;
			FProperty* BagProp = nullptr;
		};

		TArray<FName> OrderedNames;
		TMap<FName, FStructBindingEntry> EntryMap;

		for (int32 Index = 0; Index < BindingContextStructs.Num(); ++Index)
		{
			const FBindingContextStruct& BindingContext = BindingContextStructs[Index];
			for (TFieldIterator<FProperty> PropIt(BindingContext.Struct); PropIt; ++PropIt)
			{
				FProperty* BagProp = *PropIt;
				if (!BagProp || !BindingUtils::ArePropertiesBindingCompatible(BagProp, TargetProperty))
				{
					continue;
				}
				const FName BagPropName = BagProp->GetFName();
				if (!EntryMap.Contains(BagPropName))
				{
					OrderedNames.Add(BagPropName);
				}

				// Overwrite any earlier context entry with event context (Event > Collection).
				EntryMap.Emplace(BagPropName, FStructBindingEntry { Index, BagProp });
			}
		}

		Algo::Sort(OrderedNames, [](const FName& A, const FName& B) { return A.LexicalLess(B); });

		for (const FName& BagPropName : OrderedNames)
		{
			const FStructBindingEntry& Entry = EntryMap[BagPropName];
			const int32 Index = Entry.Index;
			const FSubsonicBindingContextStruct& BindingContext = BindingContextStructs[Index];
			FProperty* BagProp = Entry.BagProp;
			const FText Tooltip = FText::Format(LOCTEXT("BindingSourceLevel_Tooltip", "Defined in: {0}"),
				BindingContext.DisplayText);

			// With a navigation target supplied, the tooltip is an interactive hyperlink that selects the
			// binding source in the editor when clicked. Without one it is plain text: a link that cannot
			// navigate still reads as clickable, so offering it would advertise an action that does nothing.
			TSharedPtr<SWidget> TooltipContent;
			if (Navigate)
			{
				TooltipContent = SNew(SHyperlink)
					.Text(Tooltip)
					.Style(FAppStyle::Get(), "DarkHyperlink")
					.OnNavigate_Lambda([Navigate, bIsEvent = BindingContext.bIsEventBinding, WeakView]()
					{
						if (const USubsonicEventTreeDetailsView* View = WeakView.Get())
						{
							const FName BagEventName = bIsEvent ? View->Event : FName();
							Navigate(BagEventName);
						}
					});
			}
			else
			{
				TooltipContent = SNew(STextBlock)
					.Text(Tooltip);
			}

			TSharedRef<FCheckBoxStyle> EntryStyle = GetCheckboxEntryStyle(*BagProp);
			TSharedRef<SToolTip> EntryTooltip = SNew(SToolTip)
				.IsInteractive(true)
				.BorderImage(FCoreStyle::Get().GetBrush("ToolTip.BrightBackground"))
				.TextMargin(FMargin(11.0f))
				.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
				[
					TooltipContent.ToSharedRef()
				];

			MenuBuilder.AddWidget(
				SNew(SBox)
				.Padding(FMargin(30.0f, 2.0f, 4.0f, 4.0f))
				[
					SNew(SCheckBox)
					.Style(&EntryStyle.Get())
					.Padding(FMargin(8.0f, 0.0f, 0.0f, 0.0f))
					.ToolTip(EntryTooltip)
					.IsChecked_Lambda([GetCurrentBindingParam, BagPropName, EntryStyle]()
					{
						return GetCurrentBindingParam() == BagPropName
							? ECheckBoxState::Checked
							: ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([WeakCollection, WeakView, PropertyPath, GetCurrentBindingParam, BagPropName, ConfirmEdit](ECheckBoxState)
					{
						// Only re-bind if selecting a different parameter to avoid a spurious undo entry.
						const bool bIsDifferentParam = GetCurrentBindingParam() != BagPropName;

						// Always close the menu on click (radio button semantics), and before the edit, so a
						// confirmation the edit asks for is not shown over the open menu.
						FSlateApplication::Get().DismissAllMenus();
						if (bIsDifferentParam)
						{
							AddParamBinding(WeakCollection, WeakView, PropertyPath, BagPropName, ConfirmEdit);
						}
					})
					[
						SNew(STextBlock)
						.TextStyle(FAppStyle::Get(), "Menu.Label")
						.Text(FText::FromName(BagPropName))
					]
				],
				FText::GetEmpty()
			);
		}

		const FName BoundParam = GetCurrentBindingParam();
		if (!BoundParam.IsNone())
		{
			MenuBuilder.AddMenuSeparator();
			MenuBuilder.AddMenuEntry(
				LOCTEXT("RemoveBinding", "Remove Binding"),
				FText::GetEmpty(),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.X"),
				FUIAction(FExecuteAction::CreateLambda(
					[WeakCollection, WeakView, PropertyPath, ConfirmEdit]()
					{
						RemoveBinding(WeakCollection, WeakView, PropertyPath, ConfirmEdit);
					})
				)
			);
		}
		return MenuBuilder.MakeWidget();
	}

	FText FSubsonicPropertyBindingExtension::GetBindingText(
		TFunction<FName()> GetCurrentBindingParam,
		TWeakObjectPtr<USubsonicEventCollection> WeakCollection,
		TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView)
	{
		using namespace UE::Subsonic::Core;

		const FName BoundParam = GetCurrentBindingParam();
		if (BoundParam.IsNone())
		{
			return FText();
		}

		// Resolve from live data to avoid stale bag pointers. Check Event first
		// since event-level parameters take precedence over collection-level.
		const USubsonicEventCollection* Collection = WeakCollection.Get();
		const USubsonicEventTreeDetailsView* DetailsView = WeakView.Get();
		if (Collection && DetailsView)
		{
			const FSubsonicEventCollectionDefinition& Def = Collection->GetDefinition();
			if (const FSubsonicEvent* Event = Def.FindEvent(DetailsView->Event))
			{
				if (const UPropertyBag* EventBag = Event->GetParameters().GetConstParameters().GetPropertyBagStruct())
				{
					if (EventBag->FindPropertyByName(BoundParam))
					{
						return FText::Format(LOCTEXT("BoundParameter_DescFormat", "{0} > {1}"),
							LOCTEXT("BindingContext_EventDescription", "Event"), FText::FromName(BoundParam));
					}
				}
			}
			// Collection level, including inherited ancestor parameters.
			const FSubsonicParameterStore* SourceStore = nullptr;
			if (Def.FindEffectiveCollectionParameterDesc(BoundParam, SourceStore))
			{
				return FText::Format(LOCTEXT("BoundParameter_DescFormat", "{0} > {1}"),
					LOCTEXT("BindingContext_CollectionDescription", "Collection"), FText::FromName(BoundParam));
			}
		}
		return FText::FromName(BoundParam);
	}

	void FSubsonicPropertyBindingExtension::RemoveBinding(
		TWeakObjectPtr<USubsonicEventCollection> WeakCollection,
		TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView,
		FName PropertyPath,
		const FConfirmBindingEditFunc& ConfirmEdit)
	{
		using namespace UE::Subsonic::Core;

		// Asked before anything is resolved, as a confirmation dialog runs a nested loop that ticks the editor.
		if (ConfirmEdit && !ConfirmEdit())
		{
			return;
		}

		USubsonicEventCollection* Collection = WeakCollection.Get();
		USubsonicEventTreeDetailsView* DetailsView = WeakView.Get();
		if (Collection && DetailsView)
		{
			const int32 Index = DetailsView->ActionIndex;
			const FEventHandle EventHandle { .Collection = Collection->GetHandle(), .EventName = DetailsView->Event };
			FSubsonicEvent* Event = Collection->GetMutableDefinition().FindMutableEvent(EventHandle);
			if (Event && Event->GetActionCollection().IsValidIndex(Index))
			{
				if (FSubsonicEventActionBase* ActionBase = Event->GetMutableActionCollection()[Index].GetMutableActionBase())
				{
					TransactEventCollection(LOCTEXT("RemoveSubsonicBinding", "Remove Subsonic Parameter Binding"), *Collection, [&](FSubsonicEventCollectionDefinition&)
					{
						ActionBase->RemovePropertyBinding(PropertyPath);
					});
				}
			}
		}
	}

	void FSubsonicPropertyBindingExtension::ExtendWidgetRow(FDetailWidgetRow& WidgetRow, const IDetailLayoutBuilder& InDetailBuilder, const UClass* InObjectClass, TSharedPtr<IPropertyHandle> InPropertyHandle)
	{
		if (!IModularFeatures::Get().IsModularFeatureAvailable("PropertyAccessEditor"))
		{
			return;
		}

		// Resolve the inspector view so we know which event / action is selected.
		TArray<TWeakObjectPtr<UObject>> Objects;
		InDetailBuilder.GetObjectsBeingCustomized(Objects);
		if (Objects.Num() != 1)
		{
			return;
		}

		USubsonicEventTreeDetailsView* View = Cast<USubsonicEventTreeDetailsView>(Objects.Last().Get());
		if (!View || View->ActionIndex < 0)
		{
			return;
		}

		USubsonicEventCollection* Collection = View->GetCollection();
		if (!Collection)
		{
			return;
		}

		ApplyBinding(WidgetRow, InPropertyHandle, *Collection, *View);
	}

	void FSubsonicPropertyBindingExtension::ApplyBinding(
		FDetailWidgetRow& WidgetRow,
		const TSharedPtr<IPropertyHandle>& InPropertyHandle,
		USubsonicEventCollection& Collection,
		USubsonicEventTreeDetailsView& View) const
	{
		using namespace UE::Subsonic::Core;

		if (!InPropertyHandle.IsValid() || View.ActionIndex < 0
			|| !IModularFeatures::Get().IsModularFeatureAvailable("PropertyAccessEditor"))
		{
			return;
		}

		const FProperty* TargetProperty = InPropertyHandle->GetProperty();
		if (!TargetProperty)
		{
			return;
		}

		const FSubsonicEventCollectionDefinition& CollectionDef = Collection.GetDefinition();

		// Bindings are keyed by the action-relative property path, not the leaf FProperty name, so nested
		// fields (e.g. "Context.Sound") and array-element fields (e.g. "Modifiers[1].Sound") resolve for
		// the value copy and at runtime. Resolve the concrete action struct to bound the path walk; skip
		// extending the row if it does not belong to an action property.
		const UScriptStruct* ActionStruct = nullptr;
		if (const FSubsonicEvent* EffectiveEvent = CollectionDef.FindEffectiveEvent(View.Event))
		{
			const TArray<FSubsonicEventActionDefinition>& ActionCollection = EffectiveEvent->GetActionCollection();
			if (ActionCollection.IsValidIndex(View.ActionIndex))
			{
				ActionStruct = ActionCollection[View.ActionIndex].GetAction().GetScriptStruct();
			}
		}

		const FName PropertyPath = BindingExtensionPrivate::ComputeActionRelativePath(InPropertyHandle, ActionStruct);
		if (PropertyPath.IsNone())
		{
			return;
		}

		// Collect the action-relative paths of this row's strict ancestors. When one is bound, the row is
		// a descendant of a bound property (an element of a bound array, or a field of a bound struct):
		// the binding drives it in full, so it is shown read-only and offers no binding widget of its own.
		TArray<FName> AncestorPaths;
		for (TSharedPtr<IPropertyHandle> ParentHandle = InPropertyHandle->GetParentHandle(); ParentHandle.IsValid(); ParentHandle = ParentHandle->GetParentHandle())
		{
			const FName ParentPath = BindingExtensionPrivate::ComputeActionRelativePath(ParentHandle, ActionStruct);
			if (!ParentPath.IsNone())
			{
				AncestorPaths.Add(ParentPath);
			}
		}

		// Make the value read-only whenever the row's own path or an ancestor path is bound. This runs
		// regardless of whether a compatible parameter exists for the row itself, so entries of a bound
		// array are read-only even when their element type is not independently bindable.
		FPropertyBindingWidgetArgs Args = InitWidgetRow(Collection, View, TargetProperty, PropertyPath, AncestorPaths, WidgetRow, NavigateToPropertyOwner, ConfirmBindingEdit);

		TArray<FSubsonicBindingContextStruct> BindingContextStructs;
		BindingExtensionPrivate::BuildBindingContexts(CollectionDef, View.Event, BindingContextStructs);

		// Only offer the binding dropdown when at least one compatible parameter exists (local, event,
		// or inherited).
		const bool bHasCompatibleParam = Algo::AnyOf(BindingContextStructs, [&TargetProperty](const FBindingContextStruct& Context)
		{
			for (TFieldIterator<FProperty> PropIt(Context.Struct); PropIt; ++PropIt)
			{
				if (*PropIt && BindingUtils::ArePropertiesBindingCompatible(*PropIt, TargetProperty))
				{
					return true;
				}
			}
			return false;
		});
		if (!bHasCompatibleParam)
		{
			return;
		}

		// Pass the contexts to the binding widget deduplicated by struct: ancestors / local stores with
		// identical schemas can share an interned UPropertyBag*, and the widget does not expect duplicate
		// context structs. Our own menu / value resolution key off parameter name, so the dropped
		// duplicates carry no unique information.
		TArray<FBindingContextStruct> WidgetContexts;
		TSet<const UStruct*> SeenStructs;
		for (const FSubsonicBindingContextStruct& Context : BindingContextStructs)
		{
			bool bAlreadySeen = false;
			SeenStructs.Add(Context.Struct, &bAlreadySeen);
			if (!bAlreadySeen)
			{
				WidgetContexts.Add(Context);
			}
		}

		// Hide this row's binding widget while an ancestor is bound so a bound array's entries cannot be
		// bound individually.
		TWeakObjectPtr<USubsonicEventCollection> WeakCollection(&Collection);
		TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView(&View);
		IPropertyAccessEditor& PropertyAccessEditor = IModularFeatures::Get().GetModularFeature<IPropertyAccessEditor>("PropertyAccessEditor");
		WidgetRow.ExtensionContent()
		[
			SNew(SBox)
			.Visibility_Lambda([WeakCollection, WeakView, AncestorPaths]()
			{
				return BindingExtensionPrivate::IsAnyPathBound(WeakCollection, WeakView, AncestorPaths)
					? EVisibility::Collapsed
					: EVisibility::Visible;
			})
			[
				PropertyAccessEditor.MakePropertyBindingWidget(WidgetContexts, Args)
			]
		];
	}

	void FSubsonicPropertyBindingExtension::AddParamBinding(
		TWeakObjectPtr<USubsonicEventCollection> WeakCollection,
		TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView,
		FName PropertyPath,
		FName SourceParamName,
		const FConfirmBindingEditFunc& ConfirmEdit)
	{
		using namespace UE::Subsonic::Core;

		if (SourceParamName.IsNone())
		{
			return;
		}

		// Asked before anything is resolved, as a confirmation dialog runs a nested loop that ticks the editor.
		if (ConfirmEdit && !ConfirmEdit())
		{
			return;
		}

		USubsonicEventCollection* Collection = WeakCollection.Get();
		USubsonicEventTreeDetailsView* DetailsView = WeakView.Get();
		if (!Collection || !DetailsView || DetailsView->ActionIndex < 0)
		{
			return;
		}

		const FEventHandle EventHandle { .Collection = Collection->GetHandle(), .EventName = DetailsView->Event };
		FSubsonicEvent* Event = Collection->GetMutableDefinition().FindMutableEvent(EventHandle);
		if (!Event || !Event->GetActionCollection().IsValidIndex(DetailsView->ActionIndex))
		{
			return;
		}

		FSubsonicEventActionDefinition& ActionDef = Event->GetMutableActionCollection()[DetailsView->ActionIndex];
		FSubsonicEventActionBase* ActionBase = ActionDef.GetMutableActionBase();
		if (!ActionBase)
		{
			return;
		}

		TransactEventCollection(LOCTEXT("AddSubsonicBinding", "Add Subsonic Parameter Binding"), *Collection, [&](FSubsonicEventCollectionDefinition& CollectionDef)
		{
			ActionBase->AddPropertyBinding(SourceParamName, PropertyPath);

			// Resolve which bag owns the source parameter by NAME, in precedence order: the event store
			// first, then the effective collection store (local or inherited ancestor). This is what
			// supplies the initial value copied into the bound action property below.
			const FInstancedPropertyBag* SourceBag = nullptr;
			if (Event->GetParameters().FindPropertyDescByName(SourceParamName))
			{
				SourceBag = &Event->GetParameters().GetConstParameters();
			}
			else
			{
				const FSubsonicParameterStore* SourceStore = nullptr;
				if (CollectionDef.FindEffectiveCollectionParameterDesc(SourceParamName, SourceStore) && SourceStore)
				{
					SourceBag = &SourceStore->GetConstParameters();
				}
			}

			if (!SourceBag)
			{
				return;
			}

			// Resolve the source property from the current bag by name rather than taking one from the
			// menu: the PropertyBag struct may have been rebuilt since the menu was built.
			const UPropertyBag* BagStruct = SourceBag->GetPropertyBagStruct();
			const FPropertyBagPropertyDesc* BagDesc = BagStruct ? BagStruct->FindPropertyDescByName(SourceParamName) : nullptr;
			if (!BagDesc || !BagDesc->CachedProperty)
			{
				return;
			}

			const FConstStructView BagView = SourceBag->GetValue();
			if (!BagView.IsValid())
			{
				return;
			}

			const UScriptStruct* ActionStruct = ActionDef.GetAction().GetScriptStruct();
			if (!ActionStruct)
			{
				return;
			}

			// ResolvePropertyByPath (not the leaf-only ResolveProperty) so a nested or array-element target
			// resolves to the same address the runtime resolves; PropertyPath is action-relative.
			BindingUtils::FResolvedActionProperty Resolved = BindingUtils::ResolvePropertyByPath(ActionBase, ActionStruct, PropertyPath);
			if (!Resolved.Property || !Resolved.ValueAddress)
			{
				return;
			}
			if (!BindingUtils::ArePropertiesBindingCompatible(BagDesc->CachedProperty, Resolved.Property))
			{
				return;
			}

			// CopyCompatibleValue (not CopyCompleteValue) matches the runtime overlay: a strict memcpy would
			// corrupt a cross-width pair such as a double-typed bag entry seeded onto a float action field.
			const void* SrcPtr = BagDesc->CachedProperty->ContainerPtrToValuePtr<const void>(BagView.GetMemory());
			BindingUtils::CopyCompatibleValue(BagDesc->CachedProperty, SrcPtr, Resolved.Property, const_cast<void*>(Resolved.ValueAddress));
		});
	}

	TSharedRef<FCheckBoxStyle> FSubsonicPropertyBindingExtension::GetCheckboxEntryStyle(const FProperty& BagProp)
	{
		FEdGraphPinType PinType;
		FLinearColor TypeColor = FLinearColor::White;
		if (const UEdGraphSchema_K2* K2Schema = GetDefault<UEdGraphSchema_K2>())
		{
			if (K2Schema->ConvertPropertyToPinType(&BagProp, PinType))
			{
				TypeColor = K2Schema->GetPinTypeColor(PinType);
			}
		}

		TSharedRef<FCheckBoxStyle> EntryStyle =  MakeShared<FCheckBoxStyle>(FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("Menu.RadioButton"));
		EntryStyle->CheckedImage.TintColor = FSlateColor(TypeColor);
		EntryStyle->CheckedHoveredImage.TintColor = FSlateColor(TypeColor);
		EntryStyle->CheckedPressedImage.TintColor = FSlateColor(TypeColor);
		return EntryStyle;
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
