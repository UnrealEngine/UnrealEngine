// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicPropertyBindingExtension.h"

#include "Algo/AnyOf.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "PropertyHandle.h"
#include "SSubsonicPlayActionCard.h"
#include "Styling/AppStyle.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionEdits.h"
#include "SubsonicEventCollectionViews.h"
#include "SubsonicSoundContainer.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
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

		// The parameter bound to PropertyPath on the action the Inspector views, or None.
		FName GetBoundParameter(const TWeakObjectPtr<USubsonicEventCollection>& WeakCollection, const TWeakObjectPtr<USubsonicEventTreeDetailsView>& WeakView, FName PropertyPath)
		{
			const Core::FSubsonicEventActionDefinition* ActionDef = FindViewedActionDefinition(WeakCollection, WeakView);
			const Core::FSubsonicEventActionBase* ActionBase = ActionDef ? ActionDef->GetAction().GetPtr() : nullptr;
			return ActionBase ? ActionBase->GetBoundParameterForProperty(PropertyPath) : FName();
		}

		// The level, Event or Collection, that a binding on TargetProperty reads ParameterName from, on the event the Inspector
		// views (see BindingMenu::FindParameterLevel).
		BindingMenu::EParameterLevel FindBoundParameterLevel(const TWeakObjectPtr<USubsonicEventCollection>& WeakCollection, const TWeakObjectPtr<USubsonicEventTreeDetailsView>& WeakView, FName ParameterName, const FProperty* TargetProperty)
		{
			const USubsonicEventCollection* Collection = WeakCollection.Get();
			const USubsonicEventTreeDetailsView* DetailsView = WeakView.Get();
			return Collection && DetailsView
				? BindingMenu::FindParameterLevel(Collection->GetDefinition(), DetailsView->Event, ParameterName, TargetProperty)
				: BindingMenu::EParameterLevel::None;
		}

		// Whether the row at PropertyPath, which TargetProperty holds, offers a binding on the action the Inspector views: while
		// the row is bound, so the binding can still be removed once no parameter can drive it, or while the binding menu would
		// offer a parameter (see BindingMenu::HasCompatibleParameter).
		bool CanOfferBinding(const TWeakObjectPtr<USubsonicEventCollection>& WeakCollection, const TWeakObjectPtr<USubsonicEventTreeDetailsView>& WeakView, const FProperty& TargetProperty, FName PropertyPath)
		{
			const USubsonicEventCollection* Collection = WeakCollection.Get();
			const USubsonicEventTreeDetailsView* DetailsView = WeakView.Get();
			return Collection && DetailsView
				&& (!GetBoundParameter(WeakCollection, WeakView, PropertyPath).IsNone()
					|| BindingMenu::HasCompatibleParameter(Collection->GetDefinition(), DetailsView->Event, TargetProperty));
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

	void FSubsonicPropertyBindingExtension::InitWidgetRow(
		USubsonicEventCollection& Collection,
		USubsonicEventTreeDetailsView& View,
		FName PropertyPath,
		const TArray<FName>& AncestorPaths,
		FDetailWidgetRow& WidgetRow)
	{
		TWeakObjectPtr<USubsonicEventCollection> WeakCollection(&Collection);
		TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView(&View);

		// Returns which parameter name (if any) is currently bound to PropertyPath.
		auto GetCurrentBindingParam = [WeakCollection, WeakView, PropertyPath]()
		{
			return BindingExtensionPrivate::GetBoundParameter(WeakCollection, WeakView, PropertyPath);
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
	}

	TSharedRef<SWidget> FSubsonicPropertyBindingExtension::MakeBindButton(
		USubsonicEventCollection& Collection,
		USubsonicEventTreeDetailsView& View,
		const FProperty* TargetProperty,
		FName PropertyPath,
		const FNavigateToPropertyOwnerFunc& Navigate,
		const FConfirmBindingEditFunc& ConfirmEdit)
	{
		check(TargetProperty);

		TWeakObjectPtr<USubsonicEventCollection> WeakCollection(&Collection);
		TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView(&View);
		auto GetCurrentBindingParam = [WeakCollection, WeakView, PropertyPath]()
		{
			return BindingExtensionPrivate::GetBoundParameter(WeakCollection, WeakView, PropertyPath);
		};

		return SNew(SComboButton)
			.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
			// No padding or hover background of the button's own, as on the action cards' binding buttons, since one would
			// draw a ring around the face's fill.
			.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder"))
			.HasDownArrow(false)
			.ContentPadding(FMargin(0.0f))
			.ToolTipText_Lambda([GetCurrentBindingParam, WeakCollection, WeakView, TargetProperty]()
			{
				return GetBindingToolTip(TargetProperty, GetCurrentBindingParam, WeakCollection, WeakView);
			})
			.OnGetMenuContent_Lambda([TargetProperty, PropertyPath, GetCurrentBindingParam, WeakCollection, WeakView, Navigate, ConfirmEdit]()
			{
				return GenerateBindingMenu(TargetProperty, PropertyPath, GetCurrentBindingParam, WeakCollection, WeakView, Navigate, ConfirmEdit);
			})
			.ButtonContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					BindingMenu::MakeButtonFace(TAttribute<bool>::CreateLambda([GetCurrentBindingParam]()
					{
						return !GetCurrentBindingParam().IsNone();
					}))
				]
				// If the row is bound, then the parameter's level and name follow the face, since the row shows no other sign of
				// which parameter drives it.
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text_Lambda([GetCurrentBindingParam, WeakCollection, WeakView, TargetProperty]()
					{
						return GetBindingText(TargetProperty, GetCurrentBindingParam, WeakCollection, WeakView);
					})
					.Visibility_Lambda([GetCurrentBindingParam]()
					{
						return GetCurrentBindingParam().IsNone() ? EVisibility::Collapsed : EVisibility::Visible;
					})
				]
			];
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
		const FProperty* TargetProperty,
		TFunction<FName()> GetCurrentBindingParam,
		TWeakObjectPtr<USubsonicEventCollection> WeakCollection,
		TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView)
	{
		const FName BoundParam = GetCurrentBindingParam();
		if (BoundParam.IsNone())
		{
			return FText();
		}

		switch (BindingExtensionPrivate::FindBoundParameterLevel(WeakCollection, WeakView, BoundParam, TargetProperty))
		{
			case BindingMenu::EParameterLevel::Event:
				return FText::Format(LOCTEXT("BoundParameter_DescFormat", "{0} > {1}"),
					LOCTEXT("BindingContext_EventDescription", "Event"), FText::FromName(BoundParam));

			case BindingMenu::EParameterLevel::Collection:
				return FText::Format(LOCTEXT("BoundParameter_DescFormat", "{0} > {1}"),
					LOCTEXT("BindingContext_CollectionDescription", "Collection"), FText::FromName(BoundParam));

			default:
				return FText::FromName(BoundParam);
		}
	}

	FText FSubsonicPropertyBindingExtension::GetBindingToolTip(
		const FProperty* TargetProperty,
		TFunction<FName()> GetCurrentBindingParam,
		TWeakObjectPtr<USubsonicEventCollection> WeakCollection,
		TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView)
	{
		const FName BoundParam = GetCurrentBindingParam();
		if (BoundParam.IsNone())
		{
			return LOCTEXT("BindPropertyTooltip", "Bind this value to a parameter.");
		}

		switch (BindingExtensionPrivate::FindBoundParameterLevel(WeakCollection, WeakView, BoundParam, TargetProperty))
		{
			case BindingMenu::EParameterLevel::Event:
				return FText::Format(LOCTEXT("BoundToEventParameterTooltip", "Bound to the Event parameter '{0}'. Click to change or remove the binding."), FText::FromName(BoundParam));

			case BindingMenu::EParameterLevel::Collection:
				return FText::Format(LOCTEXT("BoundToCollectionParameterTooltip", "Bound to the Collection parameter '{0}'. Click to change or remove the binding."), FText::FromName(BoundParam));

			default:
				return FText::Format(LOCTEXT("BoundToMissingParameterTooltip", "Bound to '{0}', which neither the Event nor the Collection defines. Click to change or remove the binding."), FText::FromName(BoundParam));
		}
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
						EventCollectionEdits::UnbindActionProperty(*ActionBase, PropertyPath);
					});
				}
			}
		}
	}

	void FSubsonicPropertyBindingExtension::ExtendWidgetRow(FDetailWidgetRow& WidgetRow, const IDetailLayoutBuilder& InDetailBuilder, const UClass* InObjectClass, TSharedPtr<IPropertyHandle> InPropertyHandle)
	{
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

		if (!InPropertyHandle.IsValid() || View.ActionIndex < 0)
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
		// the binding drives it in full, so it is shown read-only and offers no binding button of its own.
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
		InitWidgetRow(Collection, View, PropertyPath, AncestorPaths, WidgetRow);

		// The binding button shows while the menu would offer a parameter, the event's own, the collection's or an ancestor's,
		// or while the row is bound, so a binding no parameter can drive any longer can still be removed. It is asked as the
		// row draws rather than once as the row is built, since adding or removing a parameter rebuilds no row of the action
		// the Inspector shows. The button hides too while an ancestor is bound, so a bound array's entries cannot be bound
		// individually, a whole sound container's values included, as its binding supplies all of them, and while a loop
		// leaves the row out, as it does an entry's stop and decay.
		TWeakObjectPtr<USubsonicEventCollection> WeakCollection(&Collection);
		TWeakObjectPtr<USubsonicEventTreeDetailsView> WeakView(&View);
		const FName ContainerPath = BindingExtensionPrivate::FindContainerPath(ActionStruct);
		WidgetRow.ExtensionContent()
		[
			SNew(SBox)
			.Visibility_Lambda([WeakCollection, WeakView, TargetProperty, AncestorPaths, ContainerPath, PropertyPath]()
			{
				return !BindingExtensionPrivate::IsBindingBlockedByAncestor(WeakCollection, WeakView, AncestorPaths, ContainerPath, PropertyPath)
						&& !BindingExtensionPrivate::IsLeftOutByLoop(WeakCollection, WeakView, ContainerPath, PropertyPath)
						&& BindingExtensionPrivate::CanOfferBinding(WeakCollection, WeakView, *TargetProperty, PropertyPath)
					? EVisibility::Visible
					: EVisibility::Collapsed;
			})
			[
				MakeBindButton(Collection, View, TargetProperty, PropertyPath, NavigateToPropertyOwner, ConfirmBindingEdit)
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

		USubsonicEventCollection* Collection = WeakCollection.Get();
		USubsonicEventTreeDetailsView* DetailsView = WeakView.Get();
		if (!Collection || !DetailsView || DetailsView->ActionIndex < 0)
		{
			return;
		}

		// The dialogs below tick the editor, which can change the selection; the edit stays on the action picked here.
		const FName EventName = DetailsView->Event;
		const int32 ActionIndex = DetailsView->ActionIndex;
		const FEventHandle EventHandle { .Collection = Collection->GetHandle(), .EventName = EventName };
		FSubsonicEvent* Event = Collection->GetMutableDefinition().FindMutableEvent(EventHandle);
		if (!Event || !Event->GetActionCollection().IsValidIndex(ActionIndex))
		{
			return;
		}

		FSubsonicEventActionDefinition& ActionDef = Event->GetMutableActionCollection()[ActionIndex];
		FSubsonicEventActionBase* ActionBase = ActionDef.GetMutableActionBase();
		if (!ActionBase)
		{
			return;
		}

		// Asks before binding the sounds or a wave removes the bindings inside them, and only then stops the audition.
		const UScriptStruct* PickedStruct = ActionDef.GetAction().GetScriptStruct();
		if (PickedStruct && !ConfirmSoundBindingReplacements(*ActionBase, *PickedStruct, PropertyPath))
		{
			return;
		}

		if (ConfirmEdit && !ConfirmEdit())
		{
			return;
		}

		Collection = WeakCollection.Get();
		DetailsView = WeakView.Get();
		if (!Collection || !DetailsView || DetailsView->Event != EventName || DetailsView->ActionIndex != ActionIndex)
		{
			return;
		}
		Event = Collection->GetMutableDefinition().FindMutableEvent(EventHandle);
		if (!Event || !Event->GetActionCollection().IsValidIndex(ActionIndex))
		{
			return;
		}
		FSubsonicEventActionDefinition& PickedDef = Event->GetMutableActionCollection()[ActionIndex];
		ActionBase = PickedDef.GetMutableActionBase();
		if (!ActionBase)
		{
			return;
		}

		TransactEventCollection(LOCTEXT("AddSubsonicBinding", "Add Subsonic Parameter Binding"), *Collection, [&](FSubsonicEventCollectionDefinition& CollectionDef)
		{
			// Binding a whole sound container or a wave drops the bindings inside it at once.
			const UScriptStruct* ActionStruct = PickedDef.GetAction().GetScriptStruct();
			const bool bIsSoundsBind = ActionStruct && EventCollectionEdits::IsSoundContainerPath(*ActionBase, *ActionStruct, PropertyPath);
			if (ActionStruct)
			{
				EventCollectionEdits::BindPickedProperty(CollectionDef, EventName, *ActionBase, *ActionStruct, SourceParamName, PropertyPath);
			}

			// Binding the sounds can drop source parameters others bind, whose bindings are removed after a prompt; then all
			// parameters rebind.
			if (bIsSoundsBind)
			{
				CollectionDef.RemoveStaleBindings(Collection->GetHandle(), true /* bPromptRemoval */);
			}
			CollectionDef.BindAllParameters();
		});
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
