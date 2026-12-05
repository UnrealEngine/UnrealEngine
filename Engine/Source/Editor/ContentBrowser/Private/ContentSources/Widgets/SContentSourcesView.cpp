// Copyright Epic Games, Inc. All Rights Reserved.

#include "SContentSourcesView.h"

#include "ContentBrowserStyle.h"
#include "IContentBrowserSingleton.h"
#include "SLegacyContentSource.h"
#include "Misc/CoreDelegates.h"
#include "ToolMenus.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SContentSourcesView)

#define LOCTEXT_NAMESPACE "SContentSourcesView"

namespace UE::Editor::ContentBrowser
{
	static bool bShowContentSourcesBar = false;
	static FAutoConsoleVariableRef CVarShowContentSourcesBar(
		TEXT("ContentBrowser.UI.ShowContentSourcesBar"),
		bShowContentSourcesBar,
		TEXT("Show the UI to swap between content sources (experimental)"));

	static FSimpleMulticastDelegate OnShowProjectContentSourceChangedEvent;
	static bool bShowProjectContentSource = true;
	static FAutoConsoleVariableRef CVarShowProjectContentSource(
		TEXT("ContentBrowser.UI.ShowProjectContentSource"),
		bShowProjectContentSource,
		TEXT("Show the \"Project\" content source. When off, the first registered content source is shown instead. "
			 "Ignored when no other content source is registered."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*)
		{
			OnShowProjectContentSourceChangedEvent.Broadcast();
		}));

	FDelayedAutoRegisterHelper SContentSourcesView::SourceBarMenuRegistration(
	EDelayedRegisterRunPhase::EndOfEngineInit, UE_MODULE_NAME,
	[]
	{
		static const FName SourceBarMenuName("ContentBrowser.SourceBar");
		if (!ensureAlways(!UToolMenus::Get()->IsMenuRegistered(SourceBarMenuName)))
		{
			return;
		}
		
		FToolMenuOwnerScoped OwnerScoped(UE_MODULE_NAME);
		UToolMenu* ToolBar = UToolMenus::Get()->RegisterMenu(SourceBarMenuName, NAME_None, EMultiBoxType::VerticalToolBar);
		ToolBar->SetStyleSet(&UE::ContentBrowser::Private::FContentBrowserStyle::Get());
		ToolBar->StyleName = SourceBarMenuName; // Style name is the same as the menu entry name
		
		ToolBar->AddSection("Sources")
		.AddDynamicEntry(NAME_None,
			FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& InSection)
			{
				if (const UContentSourcesViewMenuContext* Context = InSection.FindContext<UContentSourcesViewMenuContext>())
				{
					if (const TSharedPtr<SContentSourcesView> ContentSourceWidgetPin = Context->ContentSourcesWidget.Pin())
					{
						// Legacy Content Source entry
						InSection.AddEntry(
							FToolMenuEntry::InitToolBarButton(
								FName("LegacyContentSource"),
								FUIAction(
									FExecuteAction::CreateLambda([Context]()
									{
										if (TSharedPtr<SContentSourcesView> ContextContentSourceWidget = Context->ContentSourcesWidget.Pin())
										{
											ContextContentSourceWidget->ActivateLegacyContentSource();
										}
									}),
									FCanExecuteAction(),
									FIsActionChecked::CreateLambda([Context]()
									{
										if (TSharedPtr<SContentSourcesView> ContextContentSourceWidget = Context->ContentSourcesWidget.Pin())
										{
											return ContextContentSourceWidget->IsLegacyContentSourceActive();
										}
										return false;
									}),
									FIsActionButtonVisible::CreateLambda([Context]()
									{
										if (TSharedPtr<SContentSourcesView> ContextContentSourceWidget = Context->ContentSourcesWidget.Pin())
										{
											return ContextContentSourceWidget->HasLegacyContentSource();
										}
										return false;
									})),
									LOCTEXT("LegacyContentSourceName", "Project"),
									FText(),
									FSlateIcon(UE::ContentBrowser::Private::FContentBrowserStyle::Get().GetStyleSetName(),
										"ContentBrowser.Sources.ProjectIcon"),
								EUserInterfaceActionType::ToggleButton
							));

						// Regular Content Sources
						auto MakeSourceEntry = [Context, &InSection](const TSharedRef<IContentSource>& ContentSource)
						{
							return InSection.AddEntry(
							FToolMenuEntry::InitToolBarButton(
								ContentSource->GetName(),
								// Weak, because the garbage collection frees the generated menu only some time after the Content
								// Browser closes, and the content source keeps its TEDS observers until it is released
								FUIAction(
									FExecuteAction::CreateLambda([WeakContentSource = ContentSource.ToWeakPtr(), Context]()
									{
										const TSharedPtr<IContentSource> PinnedContentSource = WeakContentSource.Pin();
										const TSharedPtr<SContentSourcesView> ContextContentSourceWidget = Context->ContentSourcesWidget.Pin();
										if (ContextContentSourceWidget && PinnedContentSource)
										{
											ContextContentSourceWidget->ActivateContentSource(PinnedContentSource.ToSharedRef());
										}
									}),
									FCanExecuteAction(),
									FIsActionChecked::CreateLambda([WeakContentSource = ContentSource.ToWeakPtr(), Context]()
									{
										const TSharedPtr<IContentSource> PinnedContentSource = WeakContentSource.Pin();
										const TSharedPtr<SContentSourcesView> ContextContentSourceWidget = Context->ContentSourcesWidget.Pin();
										if (ContextContentSourceWidget && PinnedContentSource)
										{
											return ContextContentSourceWidget->IsContentSourceActive(PinnedContentSource.ToSharedRef());
										}
										return false;
									})),
									ContentSource->GetDisplayName(),
									FText(),
									ContentSource->GetIcon(),
								EUserInterfaceActionType::ToggleButton
							));
						};

						ContentSourceWidgetPin->ForEachContentSource(MakeSourceEntry);
					}
				}
			}));
	});
	
	void SContentSourcesView::Construct(const FArguments& InArgs)
	{
		LegacyContentSource = InArgs._LegacyContentSource;
		OnLegacyContentSourceEnabledEvent = InArgs._OnLegacyContentSourceEnabled;
		OnLegacyContentSourceDisabledEvent = InArgs._OnLegacyContentSourceDisabled;
		
		constexpr float ContentSourceBarWidth = 64.0f;

		UpdateContentSourcesList();
		IContentBrowserSingleton::Get().OnContentSourceFactoriesChanged().AddSP(this, &SContentSourcesView::OnContentSourcesChanged);
		OnShowProjectContentSourceChangedEvent.AddSP(this, &SContentSourcesView::OnContentSourcesChanged);
		FCoreDelegates::OnEnginePreExit.AddSP(this, &SContentSourcesView::OnEnginePreExit);

		TSharedRef<SWidget> LegacyContentSourceWidget = LegacyContentSource ? LegacyContentSource.ToSharedRef() : SNullWidget::NullWidget;
		
		ChildSlot
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.Padding(0.0f)
			.AutoWidth()
			[
				SNew(SBorder)
				.Visibility_Lambda([]()
				{
					return bShowContentSourcesBar ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.BorderImage(FAppStyle::Get().GetBrush("Brushes.Recessed"))
				[
					SAssignNew(SourcesBarContainer, SBox)
					.WidthOverride(ContentSourceBarWidth)
					[
						CreateSourceBar()
					]
				]
			]
			+ SHorizontalBox::Slot()
			[
				SAssignNew(LegacyWidgetSwitcher, SWidgetSwitcher)
				+SWidgetSwitcher::Slot()
				[
					LegacyContentSourceWidget
				]
				+SWidgetSwitcher::Slot()
				[
					SAssignNew(ContentSourceWidget, SContentSource)
					.ContentBrowserName(InArgs._ContentBrowserName)
				]
			]
		];
		
		ChooseActiveContentSource();
	}

	void SContentSourcesView::ForEachContentSource(const TFunctionRef<void(const TSharedRef<IContentSource>&)>& InFunctor)
	{
		for (const TSharedRef<IContentSource>& ContentSource : ContentSources)
		{
			InFunctor(ContentSource);
		}
	}

	void SContentSourcesView::ActivateContentSource(const TSharedRef<IContentSource>& InContentSource)
	{
		// If this content source is already active, do nothing
		if (ActiveContentSource == InContentSource)
		{
			return;
		}
		
		ActiveContentSource = InContentSource;

		// If the legacy content source was previously active, disable it and notify
		if (bIsLegacyContentSourceActive)
		{
			bIsLegacyContentSourceActive = false;
			OnLegacyContentSourceDisabledEvent.ExecuteIfBound();
		}
		
		LegacyWidgetSwitcher->SetActiveWidgetIndex(1);
		ContentSourceWidget->SetContentSource(ActiveContentSource);
	}

	bool SContentSourcesView::IsContentSourceActive(const TSharedRef<IContentSource>& InContentSource) const
	{
		return ActiveContentSource == InContentSource;
	}

	bool SContentSourcesView::HasLegacyContentSource() const
	{
		if (!LegacyContentSource.IsValid())
		{
			return false;
		}

		// Keep the Project content source when no other one is registered, so the Content Browser is never empty
		return bShowProjectContentSource || ContentSources.IsEmpty();
	}

	bool SContentSourcesView::IsLegacyContentSourceActive() const
	{
		return HasLegacyContentSource() && bIsLegacyContentSourceActive;
	}

	void SContentSourcesView::ActivateLegacyContentSource()
	{
		// If the legacy content source doesn't exist, or it is already active - do nothing
		if (HasLegacyContentSource() && !IsLegacyContentSourceActive())
		{
			bIsLegacyContentSourceActive = true;
			OnLegacyContentSourceEnabledEvent.ExecuteIfBound();
			
			LegacyWidgetSwitcher->SetActiveWidgetIndex(0);
			ActiveContentSource = nullptr;

			// Set the currently active content source widget as nullptr to empty the widget contents 
			ContentSourceWidget->SetContentSource(ActiveContentSource);
		}
	}

	void SContentSourcesView::ChooseActiveContentSource()
	{
		ActiveContentSource = nullptr;

		// If the legacy content source is available, it gets priority
		if (HasLegacyContentSource())
		{
			ActivateLegacyContentSource();
		}
		else if (ContentSources.Num())
		{
			ActivateContentSource(ContentSources[0]);
		}
		// If there is no legacy content source and no known content sources - just set our contents to SNullWidget for now
		else
		{
			ChildSlot
			[
				SNullWidget::NullWidget
			];
		}
	}

	TSharedRef<SWidget> SContentSourcesView::CreateSourceBar()
	{
		FToolMenuContext MenuContext;
		UContentSourcesViewMenuContext* CommonContextObject = NewObject<UContentSourcesViewMenuContext>();
		CommonContextObject->ContentSourcesWidget = SharedThis(this);
		MenuContext.AddObject(CommonContextObject);
		return UToolMenus::Get()->GenerateWidget("ContentBrowser.SourceBar", MenuContext);
	}

	void SContentSourcesView::OnContentSourcesChanged()
	{
		UpdateContentSourcesList();
		SourcesBarContainer->SetContent(CreateSourceBar());

		// If the Project content source is active but now hidden, choose a new one
		if (bIsLegacyContentSourceActive && !HasLegacyContentSource())
		{
			ChooseActiveContentSource();
		}
		// If the active content source does not exist in the list of known content sources anymore, choose a new one
		else if (ActiveContentSource && !ContentSources.Contains(ActiveContentSource.ToSharedRef()))
		{
			// A factory registered again under the same name made a new content source, so keep that one active
			const FName ActiveContentSourceName = ActiveContentSource->GetName();
			if (const TSharedRef<IContentSource>* NewContentSource = ContentSources.FindByPredicate(
				[&ActiveContentSourceName](const TSharedRef<IContentSource>& ContentSource) { return ContentSource->GetName() == ActiveContentSourceName; }))
			{
				ActivateContentSource(*NewContentSource);
			}
			else
			{
				ChooseActiveContentSource();
			}
		}
	}

	void SContentSourcesView::UpdateContentSourcesList()
	{
		// Keep the content source of each factory that is still registered, so the active content source stays in the list
		TArray<TSharedRef<IContentSource>> PreviousContentSources = MoveTemp(ContentSources);
		TMap<FName, FDelegateHandle> PreviousFactoryHandles = MoveTemp(ContentSourceFactoryHandles);
		ContentSources.Reset();
		ContentSourceFactoryHandles.Reset();
		IContentBrowserSingleton::Get().ForEachContentSourceFactory([this, &PreviousContentSources, &PreviousFactoryHandles]
			(const FName& Name, const IContentBrowserSingleton::FContentSourceFactory& Factory)
		{
			ContentSourceFactoryHandles.Add(Name, Factory.GetHandle());

			// A factory registered again under the same name has a new handle, so it makes a new content source
			const bool bIsSameFactory = PreviousFactoryHandles.FindRef(Name) == Factory.GetHandle();
			if (const TSharedRef<IContentSource>* PreviousContentSource = bIsSameFactory
				? PreviousContentSources.FindByPredicate([&Name](const TSharedRef<IContentSource>& ContentSource) { return ContentSource->GetName() == Name; })
				: nullptr)
			{
				ContentSources.Add(*PreviousContentSource);
			}
			else
			{
				ContentSources.Add(Factory.Execute());
			}
		});
	}

	void SContentSourcesView::OnEnginePreExit()
	{
		IContentBrowserSingleton::Get().OnContentSourceFactoriesChanged().RemoveAll(this);
		OnShowProjectContentSourceChangedEvent.RemoveAll(this);

		// Release every content source before the modules that own them shut down
		ContentSources.Reset();
		ContentSourceFactoryHandles.Reset();
		ActiveContentSource.Reset();
		ContentSourceWidget->SetContentSource(nullptr);
		SourcesBarContainer->SetContent(SNullWidget::NullWidget);
	}
}

#undef LOCTEXT_NAMESPACE
