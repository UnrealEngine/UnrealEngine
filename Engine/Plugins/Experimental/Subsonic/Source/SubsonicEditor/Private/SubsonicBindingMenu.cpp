// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicBindingMenu.h"

#include "Algo/Sort.h"
#include "Containers/Map.h"
#include "EdGraphSchema_K2.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicEventCollection.h"
#include "Textures/SlateIcon.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicEditor"

namespace UE::Subsonic::Editor::BindingMenu
{
	namespace BindingMenuPrivate
	{
		// A menu radio entry whose checked dot takes the parameter's type color, as a graph pin of the type would.
		TSharedRef<FCheckBoxStyle> MakeEntryStyle(const FProperty& BagProp)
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

			TSharedRef<FCheckBoxStyle> EntryStyle = MakeShared<FCheckBoxStyle>(FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("Menu.RadioButton"));
			EntryStyle->CheckedImage.TintColor = FSlateColor(TypeColor);
			EntryStyle->CheckedHoveredImage.TintColor = FSlateColor(TypeColor);
			EntryStyle->CheckedPressedImage.TintColor = FSlateColor(TypeColor);
			return EntryStyle;
		}

		// The store a binding on an action of the event EventName reads the parameter ParameterName from, at OutLevel (see
		// FindParameterLevel). Null at EParameterLevel::None.
		const FSubsonicParameterStore* FindParameterSource(const Core::FSubsonicEventCollectionDefinition& CollectionDef, FName EventName, FName ParameterName, const FProperty* TargetProperty, EParameterLevel& OutLevel)
		{
			// The effective event, so an inherited event's row names the parameters its ancestor defines on it.
			OutLevel = EParameterLevel::None;
			const Core::FSubsonicEvent* Event = CollectionDef.FindEffectiveEvent(EventName);
			if (TargetProperty)
			{
				const Core::BindingUtils::FBindingSource Source = Core::BindingUtils::FindBindingSource(CollectionDef, Event, ParameterName, *TargetProperty);
				if (Source.Store)
				{
					OutLevel = Source.bIsEventParameter ? EParameterLevel::Event : EParameterLevel::Collection;
				}
				return Source.Store;
			}

			// Without a target, by name alone: the event's own, else the collection's nearest.
			if (Event && Event->GetParameters().FindPropertyDescByName(ParameterName))
			{
				OutLevel = EParameterLevel::Event;
				return &Event->GetParameters();
			}

			const FSubsonicParameterStore* SourceStore = nullptr;
			if (CollectionDef.FindEffectiveCollectionParameterDesc(ParameterName, SourceStore) && SourceStore)
			{
				OutLevel = EParameterLevel::Collection;
				return SourceStore;
			}

			return nullptr;
		}

		// The parameters a binding on TargetProperty, on an action of the event EventName, can read, by name: each name the
		// event, the collection or an ancestor defines, with the parameter a binding of it reads (see
		// BindingUtils::FindBindingSource). A name no parameter of which can drive the property is left out.
		TMap<FName, Core::BindingUtils::FBindingSource> GatherCandidates(const Core::FSubsonicEventCollectionDefinition& CollectionDef, FName EventName, const FProperty& TargetProperty)
		{
			const Core::FSubsonicEvent* Event = CollectionDef.FindEffectiveEvent(EventName);
			TSet<FName> Names;
			const auto AddNames = [&Names](const FSubsonicParameterStore& Store)
			{
				Store.ForEachParameter([&Names](const FPropertyBagPropertyDesc& Desc, ESubsonicMemberAccess /* Access */)
				{
					Names.Add(Desc.Name);
				});
			};
			if (Event)
			{
				AddNames(Event->GetParameters());
			}
			AddNames(CollectionDef.GetParameters());
			for (const Core::FSubsonicEventCollectionDefinition* Ancestor : CollectionDef.GetEffectiveAncestors())
			{
				if (Ancestor)
				{
					AddNames(Ancestor->GetParameters());
				}
			}

			TMap<FName, Core::BindingUtils::FBindingSource> Candidates;
			for (const FName Name : Names)
			{
				const Core::BindingUtils::FBindingSource Source = Core::BindingUtils::FindBindingSource(CollectionDef, Event, Name, TargetProperty);
				if (Source.Desc && Source.Desc->CachedProperty)
				{
					Candidates.Add(Name, Source);
				}
			}
			return Candidates;
		}
	} // namespace BindingMenuPrivate

	void BuildBindingContexts(const Core::FSubsonicEventCollectionDefinition& CollectionDef, FName EventName, TArray<FSubsonicBindingContextStruct>& OutContexts)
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

	bool HasCompatibleParameter(const Core::FSubsonicEventCollectionDefinition& CollectionDef, FName EventName, const FProperty& TargetProperty)
	{
		return !BindingMenuPrivate::GatherCandidates(CollectionDef, EventName, TargetProperty).IsEmpty();
	}

	TSharedRef<SWidget> MakeMenu(const FMenuArgs& Args)
	{
		constexpr bool bInShouldCloseWindowAfterMenuSelection = true;
		TSharedPtr<const FUICommandList> NullCommandList;
		FMenuBuilder MenuBuilder(bInShouldCloseWindowAfterMenuSelection, NullCommandList);

		if (!Args.Collection || !Args.TargetProperty || !Args.GetCurrentBinding)
		{
			return MenuBuilder.MakeWidget();
		}

		// Rebuilt from live data each time the menu opens, so renamed or removed parameters never show with stale names.
		const TMap<FName, Core::BindingUtils::FBindingSource> EntryMap = BindingMenuPrivate::GatherCandidates(*Args.Collection, Args.EventName, *Args.TargetProperty);

		TArray<FName> OrderedNames;
		EntryMap.GetKeys(OrderedNames);
		Algo::Sort(OrderedNames, [](const FName& A, const FName& B) { return A.LexicalLess(B); });

		for (const FName& BagPropName : OrderedNames)
		{
			const Core::BindingUtils::FBindingSource& Entry = EntryMap[BagPropName];
			const FText SourceLevel = Entry.bIsEventParameter ? LOCTEXT("BindingContext_EventDescription", "Event") : LOCTEXT("BindingContext_CollectionDescription", "Collection");
			const FText Tooltip = FText::Format(LOCTEXT("BindingSourceLevel_Tooltip", "Defined in: {0}"), SourceLevel);

			// With a navigation target supplied, the tooltip is an interactive hyperlink that selects the binding source in
			// the editor when clicked. Without one it is plain text: a link that cannot navigate still reads as clickable,
			// so offering it would advertise an action that does nothing.
			TSharedPtr<SWidget> TooltipContent;
			if (Args.OnNavigate)
			{
				TooltipContent = SNew(SHyperlink)
					.Text(Tooltip)
					.Style(FAppStyle::Get(), "DarkHyperlink")
					.OnNavigate_Lambda([OnNavigate = Args.OnNavigate, bIsEvent = Entry.bIsEventParameter, EventName = Args.EventName]()
					{
						OnNavigate(bIsEvent ? EventName : FName());
					});
			}
			else
			{
				TooltipContent = SNew(STextBlock)
					.Text(Tooltip);
			}

			TSharedRef<FCheckBoxStyle> EntryStyle = BindingMenuPrivate::MakeEntryStyle(*Entry.Desc->CachedProperty);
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
					.IsChecked_Lambda([GetCurrentBinding = Args.GetCurrentBinding, BagPropName, EntryStyle]()
					{
						return GetCurrentBinding() == BagPropName ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([GetCurrentBinding = Args.GetCurrentBinding, OnBind = Args.OnBind, BagPropName](ECheckBoxState)
					{
						// Only a different parameter rebinds, which avoids a spurious undo entry.
						const bool bIsDifferentParam = GetCurrentBinding() != BagPropName;

						// Always close the menu on click (radio button semantics), and before the edit, so a confirmation
						// the edit asks for is not shown over the open menu.
						FSlateApplication::Get().DismissAllMenus();
						if (bIsDifferentParam && OnBind)
						{
							OnBind(BagPropName);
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

		if (!Args.GetCurrentBinding().IsNone())
		{
			MenuBuilder.AddMenuSeparator();
			MenuBuilder.AddMenuEntry(
				LOCTEXT("RemoveBinding", "Remove Binding"),
				FText::GetEmpty(),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.X"),
				FUIAction(FExecuteAction::CreateLambda([OnUnbind = Args.OnUnbind]()
				{
					if (OnUnbind)
					{
						OnUnbind();
					}
				}))
			);
		}

		return MenuBuilder.MakeWidget();
	}

	EParameterLevel FindParameterLevel(const Core::FSubsonicEventCollectionDefinition& CollectionDef, FName EventName, FName ParameterName, const FProperty* TargetProperty)
	{
		EParameterLevel Level = EParameterLevel::None;
		BindingMenuPrivate::FindParameterSource(CollectionDef, EventName, ParameterName, TargetProperty, Level);
		return Level;
	}

	void SeedBoundValues(const Core::FSubsonicEventCollectionDefinition& CollectionDef, FName EventName, Core::FSubsonicEventActionBase& Action, const UScriptStruct& ActionStruct)
	{
		Core::BindingUtils::SeedBindings(CollectionDef, CollectionDef.FindEffectiveEvent(EventName), Action, ActionStruct);
	}
} // namespace UE::Subsonic::Editor::BindingMenu

#undef LOCTEXT_NAMESPACE
