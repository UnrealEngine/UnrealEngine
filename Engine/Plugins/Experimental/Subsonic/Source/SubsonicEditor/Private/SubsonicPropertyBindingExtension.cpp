// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicPropertyBindingExtension.h"

#include "Algo/AnyOf.h"
#include "Features/IModularFeatures.h"
#include "PropertyHandle.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionViews.h"
#include "SubsonicSoundContainer.h"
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
					// authors the identical "<ArrayName>[Index]" form (see FSubsonicEventAction_ActiveSoundModify).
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

		// The definition of the action the Inspector views, or null.
		const Core::FSubsonicEventActionDefinition* FindViewedActionDefinition(const TWeakObjectPtr<USubsonicEventCollection>& WeakCollection, const TWeakObjectPtr<USubsonicEventTreeDetailsView>& WeakView)
		{
			const USubsonicEventCollection* Collection = WeakCollection.Get();
			const USubsonicEventTreeDetailsView* DetailsView = WeakView.Get();
			const Core::FSubsonicEvent* Event = Collection && DetailsView ? Collection->GetDefinition().FindEffectiveEvent(DetailsView->Event) : nullptr;
			if (!Event || !Event->GetActionCollection().IsValidIndex(DetailsView->ActionIndex))
			{
				return nullptr;
			}
			return &Event->GetActionCollection()[DetailsView->ActionIndex];
		}

		// The path of the sound container an action of the type ActionStruct plays from, or None.
		FName FindContainerPath(const UScriptStruct* ActionStruct)
		{
			const FSoundContainerConsumer* Consumer = ActionStruct ? SoundContainer::FindConsumer(*ActionStruct) : nullptr;
			return Consumer ? Consumer->ContainerPath : NAME_None;
		}

		// Returns true when any of Paths is currently bound on the selected action. Used to detect that a
		// row is a descendant of a bound property (e.g. an element of a bound array): the binding drives
		// the whole value, so such rows are shown read-only.
		bool IsAnyPathBound(const TWeakObjectPtr<USubsonicEventCollection>& WeakCollection, const TWeakObjectPtr<USubsonicEventTreeDetailsView>& WeakView, const TArray<FName>& Paths)
		{
			const Core::FSubsonicEventActionDefinition* ActionDef = Paths.IsEmpty() ? nullptr : FindViewedActionDefinition(WeakCollection, WeakView);
			const Core::FSubsonicEventActionBase* ActionBase = ActionDef ? ActionDef->GetAction().GetPtr() : nullptr;
			return ActionBase && Algo::AnyOf(Paths, [ActionBase](const FName& Path)
			{
				return !ActionBase->GetBoundParameterForProperty(Path).IsNone();
			});
		}

		// Whether a binding on one of AncestorPaths, which hold the row at PropertyPath, keeps the row from a binding of its
		// own, as a bound array keeps its entries from theirs. A binding on the whole sound container at ContainerPath keeps
		// every row inside it from one, the values every wave plays with included (see SoundContainer::CanBindInContainer).
		bool IsBindingBlockedByAncestor(const TWeakObjectPtr<USubsonicEventCollection>& WeakCollection, const TWeakObjectPtr<USubsonicEventTreeDetailsView>& WeakView, const TArray<FName>& AncestorPaths, FName ContainerPath, FName PropertyPath)
		{
			const Core::FSubsonicEventActionDefinition* ActionDef = AncestorPaths.IsEmpty() ? nullptr : FindViewedActionDefinition(WeakCollection, WeakView);
			const Core::FSubsonicEventActionBase* ActionBase = ActionDef ? ActionDef->GetAction().GetPtr() : nullptr;
			return ActionBase && Algo::AnyOf(AncestorPaths, [ActionBase, ContainerPath, PropertyPath](const FName& Path)
			{
				return !ActionBase->GetBoundParameterForProperty(Path).IsNone()
					&& (Path != ContainerPath || !SoundContainer::CanBindInContainer(*ActionBase, ContainerPath, PropertyPath));
			});
		}

		// Whether the viewed action's sound container, at ContainerPath, loops and so leaves out the row at PropertyPath, an
		// entry's stop or decay, which then takes no binding (see SoundContainer::IsBindingLeftOutByLoop).
		bool IsLeftOutByLoop(const TWeakObjectPtr<USubsonicEventCollection>& WeakCollection, const TWeakObjectPtr<USubsonicEventTreeDetailsView>& WeakView, FName ContainerPath, FName PropertyPath)
		{
			const Core::FSubsonicEventActionDefinition* ActionDef = ContainerPath.IsNone() ? nullptr : FindViewedActionDefinition(WeakCollection, WeakView);
			const Core::FSubsonicEventActionBase* ActionBase = ActionDef ? ActionDef->GetAction().GetPtr() : nullptr;
			if (!ActionBase)
			{
				return false;
			}

			const Core::BindingUtils::FResolvedActionProperty Resolved = Core::BindingUtils::ResolvePropertyByPath(ActionBase, ActionDef->GetAction().GetScriptStruct(), ContainerPath);
			const FStructProperty* ContainerProperty = CastField<FStructProperty>(Resolved.Property);
			return ContainerProperty && ContainerProperty->Struct == FSoundContainer::StaticStruct() && Resolved.ValueAddress
				&& SoundContainer::IsBindingLeftOutByLoop(*static_cast<const FSoundContainer*>(Resolved.ValueAddress), ContainerPath, PropertyPath);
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
				if (const FSubsonicEvent* Event = Collection->GetDefinition().FindEffectiveEvent(DetailsView->Event))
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
		const USubsonicEventCollection* Collection = WeakCollection.Get();
		const USubsonicEventTreeDetailsView* DetailsView = WeakView.Get();

		BindingMenu::FMenuArgs Args;
		Args.Collection = Collection ? &Collection->GetDefinition() : nullptr;
		Args.EventName = DetailsView ? DetailsView->Event : FName();
		Args.TargetProperty = DetailsView ? TargetProperty : nullptr;
		Args.GetCurrentBinding = MoveTemp(GetCurrentBindingParam);
		Args.OnBind = [WeakCollection, WeakView, PropertyPath, ConfirmEdit](FName SourceParamName)
		{
			AddParamBinding(WeakCollection, WeakView, PropertyPath, SourceParamName, ConfirmEdit);
		};
		Args.OnUnbind = [WeakCollection, WeakView, PropertyPath, ConfirmEdit]()
		{
			RemoveBinding(WeakCollection, WeakView, PropertyPath, ConfirmEdit);
		};
		Args.OnNavigate = Navigate;
		return BindingMenu::MakeMenu(Args);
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
			if (const FSubsonicEvent* Event = Def.FindEffectiveEvent(DetailsView->Event))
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
		const FSubsonicEventActionBase* ViewedAction = nullptr;
		if (const FSubsonicEvent* EffectiveEvent = CollectionDef.FindEffectiveEvent(View.Event))
		{
			const TArray<FSubsonicEventActionDefinition>& ActionCollection = EffectiveEvent->GetActionCollection();
			if (ActionCollection.IsValidIndex(View.ActionIndex))
			{
				ActionStruct = ActionCollection[View.ActionIndex].GetAction().GetScriptStruct();
				ViewedAction = ActionCollection[View.ActionIndex].GetAction().GetPtr();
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
		BindingMenu::BuildBindingContexts(CollectionDef, View.Event, BindingContextStructs);

		// Only offer the binding dropdown when the menu would offer a parameter (local, event, or inherited), or the row is
		// bound already, so a binding no parameter can drive any longer can still be removed.
		const bool bIsBound = ViewedAction && !ViewedAction->GetBoundParameterForProperty(PropertyPath).IsNone();
		if (!bIsBound && !BindingMenu::HasCompatibleParameter(CollectionDef, View.Event, *TargetProperty))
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
		// bound individually, a whole sound container's values included, as its binding supplies all of them, and while a
		// loop leaves the row out, as it does an entry's stop and decay.
		TWeakObjectPtr<USubsonicEventCollection> WeakCollection(&Collection);
		TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView(&View);
		const FName ContainerPath = BindingExtensionPrivate::FindContainerPath(ActionStruct);
		IPropertyAccessEditor& PropertyAccessEditor = IModularFeatures::Get().GetModularFeature<IPropertyAccessEditor>("PropertyAccessEditor");
		WidgetRow.ExtensionContent()
		[
			SNew(SBox)
			.Visibility_Lambda([WeakCollection, WeakView, AncestorPaths, ContainerPath, PropertyPath]()
			{
				return BindingExtensionPrivate::IsBindingBlockedByAncestor(WeakCollection, WeakView, AncestorPaths, ContainerPath, PropertyPath)
						|| BindingExtensionPrivate::IsLeftOutByLoop(WeakCollection, WeakView, ContainerPath, PropertyPath)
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
			if (const UScriptStruct* ActionStruct = ActionDef.GetAction().GetScriptStruct())
			{
				BindingMenu::SeedBoundValues(CollectionDef, DetailsView->Event, *ActionBase, *ActionStruct);
			}
		});
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
