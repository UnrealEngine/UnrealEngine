// Copyright Epic Games, Inc. All Rights Reserved.

#include "AccumulationDOFEditorModule.h"

#include "AccumulationDOFEditorSettings.h"
#include "AccumulationDOFViewportManager.h"
#include "AccumulationDOFViewportSettings.h"

#include "Editor.h"
#include "LevelEditor.h"
#include "LevelEditorMenuContext.h"
#include "LevelEditorViewport.h"
#include "SLevelViewport.h"
#include "ToolMenus.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Text/STextBlock.h"

#include "AccumulationDOFViewportExtension.h"

#define LOCTEXT_NAMESPACE "AccumulationDOFEditor"

void FAccumulationDOFEditorModule::StartupModule()
{
	ViewportManager = MakeShared<FAccumulationDOFViewportManager>();

	FCoreDelegates::OnFEngineLoopInitComplete.AddRaw(this, &FAccumulationDOFEditorModule::OnEngineLoopInitComplete);

	ToolMenusStartupCallbackHandle = UToolMenus::RegisterStartupCallback(
		FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FAccumulationDOFEditorModule::RegisterViewMenuExtension));
}

void FAccumulationDOFEditorModule::ShutdownModule()
{
	if (ToolMenusStartupCallbackHandle.IsValid())
	{
		UToolMenus::UnRegisterStartupCallback(ToolMenusStartupCallbackHandle);
		ToolMenusStartupCallbackHandle.Reset();
	}

	UnregisterViewMenuExtension();

	if (GEditor)
	{
		GEditor->OnLevelViewportClientListChanged().RemoveAll(this);
	}

	FCoreDelegates::OnFEngineLoopInitComplete.RemoveAll(this);

	ViewportManager.Reset();
}

void FAccumulationDOFEditorModule::RegisterViewMenuExtension()
{
	FToolMenuOwnerScoped ToolMenuOwnerScoped(this);

	UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("LevelEditor.ViewportToolBar.PerformanceAndScalability");

	if (!Menu)
	{
		return;
	}

	FToolMenuSection& Section = Menu->FindOrAddSection(
		"AccumulationDOF",
		LOCTEXT("AccumulationDOF_SectionLabel", "Accumulation DOF")
	);

	Section.AddDynamicEntry(
		NAME_None,
		FNewToolMenuSectionDelegate::CreateRaw(this, &FAccumulationDOFEditorModule::AddAccumulationDOFControls)
	);
}

void FAccumulationDOFEditorModule::UnregisterViewMenuExtension()
{
	if (UObjectInitialized())
	{
		UToolMenus::UnregisterOwner(this);
	}
}

void FAccumulationDOFEditorModule::AddAccumulationDOFControls(FToolMenuSection& InSection)
{
	TSharedPtr<SLevelViewport> LevelViewport = ULevelViewportContext::GetLevelViewport(InSection);
	if (!LevelViewport.IsValid())
	{
		return;
	}

	TWeakPtr<SLevelViewport> WeakViewport = LevelViewport;

	// Accumulate toggle
	InSection.AddEntry(FToolMenuEntry::InitMenuEntry(
		FName("AccumulateDOF"),
		LOCTEXT("AccumulateDOF_Label", "Accumulate"),
		LOCTEXT("AccumulateDOF_Tooltip", "Enable accumulation depth of field preview"),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this, WeakViewport]()
			{
				TSharedPtr<SLevelViewport> Viewport = WeakViewport.Pin();
				if (!Viewport.IsValid()) { return; }
				FLevelEditorViewportClient* ViewportClient = &Viewport->GetLevelViewportClient();
				FAccumulationDOFViewportSettings& Settings = ViewportManager->FindOrAddViewportSettings(ViewportClient);
				Settings.bIsEnabled = !Settings.bIsEnabled;
				EnsureViewportTrackedForPersistence(ViewportClient, Viewport);
				ViewportManager->Unfreeze(ViewportClient);
				if (ViewportClient->Viewport)
				{
					ViewportClient->Viewport->Invalidate();
				}
			}),
			FCanExecuteAction(),
			FIsActionChecked::CreateLambda([this, WeakViewport]()
			{
				TSharedPtr<SLevelViewport> Viewport = WeakViewport.Pin();
				if (!Viewport.IsValid()) { return false; }
				FLevelEditorViewportClient* ViewportClient = &Viewport->GetLevelViewportClient();
				const FAccumulationDOFViewportSettings* Settings = ViewportManager->GetViewportSettings(ViewportClient);
				return Settings && Settings->bIsEnabled;
			})),
		EUserInterfaceActionType::ToggleButton
	));

	// One-shot / Unfreeze button
	FToolMenuEntry OneshotEntry = FToolMenuEntry::InitMenuEntry(
		FName("OneshotDOF"),
		TAttribute<FText>::CreateLambda([this, WeakViewport]() -> FText
		{
			TSharedPtr<SLevelViewport> Viewport = WeakViewport.Pin();
			if (!Viewport.IsValid()) { return FText::GetEmpty(); }
			FLevelEditorViewportClient* ViewportClient = &Viewport->GetLevelViewportClient();
			if (TSharedPtr<FAccumulationDOFViewportExtension> Extension = ViewportManager->GetViewportExtension(ViewportClient))
			{
				if (Extension->IsFrozen())
				{
					return LOCTEXT("UnfreezeDOF_Label", "Unfreeze");
				}
			}
			return LOCTEXT("OneshotDOF_Label", "One-shot");
		}),
		TAttribute<FText>::CreateLambda([this, WeakViewport]() -> FText
		{
			TSharedPtr<SLevelViewport> Viewport = WeakViewport.Pin();
			if (!Viewport.IsValid()) { return FText::GetEmpty(); }
			FLevelEditorViewportClient* ViewportClient = &Viewport->GetLevelViewportClient();
			if (TSharedPtr<FAccumulationDOFViewportExtension> Extension = ViewportManager->GetViewportExtension(ViewportClient))
			{
				if (Extension->IsFrozen())
				{
					return LOCTEXT("UnfreezeDOF_Tooltip", "Unfreeze the accumulated DOF result");
				}
			}
			return LOCTEXT("OneshotDOF_Tooltip", "Capture a single high-quality DOF frame");
		}),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this, WeakViewport]()
			{
				TSharedPtr<SLevelViewport> Viewport = WeakViewport.Pin();
				if (!Viewport.IsValid()) { return; }
				FLevelEditorViewportClient* ViewportClient = &Viewport->GetLevelViewportClient();
				if (TSharedPtr<FAccumulationDOFViewportExtension> Extension = ViewportManager->GetViewportExtension(ViewportClient))
				{
					if (Extension->IsFrozen())
					{
						ViewportManager->Unfreeze(ViewportClient);
						return;
					}
				}
				ViewportManager->CaptureOneshot(ViewportClient);
			})),
		EUserInterfaceActionType::Button
	);
	InSection.AddEntry(OneshotEntry);

	// Settings submenu
	InSection.AddSubMenu(
		"AccumulationDOFSettings",
		LOCTEXT("AccumulationDOFSettings_Label", "Settings"),
		LOCTEXT("AccumulationDOFSettings_ToolTip", "Sample count and splat size settings"),
		FNewToolMenuDelegate::CreateRaw(this, &FAccumulationDOFEditorModule::AddAccumulationDOFSettingsSubMenu),
		false
	);
}

void FAccumulationDOFEditorModule::AddAccumulationDOFSettingsSubMenu(UToolMenu* Menu)
{
	Menu->bSearchable = false;

	FToolMenuSection& Section = Menu->AddDynamicSection(
		"AdvancedSettings",
		FNewToolMenuDelegate::CreateLambda([this](UToolMenu* DynamicMenu)
		{
			TSharedPtr<SLevelViewport> LevelViewport = ULevelViewportContext::GetLevelViewport(DynamicMenu);
			if (!LevelViewport.IsValid())
			{
				return;
			}

			FLevelEditorViewportClient* ViewportClient = &LevelViewport->GetLevelViewportClient();
			ViewportManager->FindOrAddViewportSettings(ViewportClient);

			TWeakPtr<SLevelViewport> WeakViewport = LevelViewport;

			FToolMenuSection& SettingsSection = DynamicMenu->AddSection("AdvancedDOFSettings");

			// Number of samples
			SettingsSection.AddEntry(FToolMenuEntry::InitWidget(
				"NumSamplesWidget",
				SNew(SSpinBox<int32>)
				.MinValue(1)
				.MaxValue(16384)
				.Value_Lambda([this, WeakViewport]()
				{
					TSharedPtr<SLevelViewport> Viewport = WeakViewport.Pin();
					if (!Viewport.IsValid()) { return 256; }
					FLevelEditorViewportClient* ViewportClient = &Viewport->GetLevelViewportClient();
					const FAccumulationDOFViewportSettings* Settings = ViewportManager->GetViewportSettings(ViewportClient);
					return Settings ? Settings->NumApertureSamples : 256;
				})
				.OnValueCommitted_Lambda([this, WeakViewport](int32 NewValue, ETextCommit::Type)
				{
					TSharedPtr<SLevelViewport> Viewport = WeakViewport.Pin();
					if (!Viewport.IsValid()) { return; }
					FLevelEditorViewportClient* ViewportClient = &Viewport->GetLevelViewportClient();
					FAccumulationDOFViewportSettings& Settings = ViewportManager->FindOrAddViewportSettings(ViewportClient);
					Settings.NumApertureSamples = FMath::Clamp(NewValue, 1, 16384);
					EnsureViewportTrackedForPersistence(ViewportClient, Viewport);
					ViewportManager->RestartAccumulation(ViewportClient);
					if (ViewportClient->Viewport)
					{
						ViewportClient->Viewport->Invalidate();
					}
				}),
				LOCTEXT("NumSamplesLabel", "Samples")
			));

			// DOF Splat Size
			SettingsSection.AddEntry(FToolMenuEntry::InitWidget(
				"SplatSizeWidget",
				SNew(SSpinBox<float>)
				.MinValue(0.0f)
				.MaxValue(1.0f)
				.Delta(0.01f)
				.Value_Lambda([this, WeakViewport]()
				{
					TSharedPtr<SLevelViewport> Viewport = WeakViewport.Pin();
					if (!Viewport.IsValid()) { return 0.125f; }
					FLevelEditorViewportClient* ViewportClient = &Viewport->GetLevelViewportClient();
					const FAccumulationDOFViewportSettings* Settings = ViewportManager->GetViewportSettings(ViewportClient);
					return Settings ? Settings->DOFSplatSize : 0.125f;
				})
				.OnValueCommitted_Lambda([this, WeakViewport](float NewValue, ETextCommit::Type)
				{
					TSharedPtr<SLevelViewport> Viewport = WeakViewport.Pin();
					if (!Viewport.IsValid()) { return; }
					FLevelEditorViewportClient* ViewportClient = &Viewport->GetLevelViewportClient();
					FAccumulationDOFViewportSettings& Settings = ViewportManager->FindOrAddViewportSettings(ViewportClient);
					Settings.DOFSplatSize = FMath::Clamp(NewValue, 0.0f, 1.0f);
					EnsureViewportTrackedForPersistence(ViewportClient, Viewport);
					ViewportManager->RestartAccumulation(ViewportClient);
					if (ViewportClient->Viewport)
					{
						ViewportClient->Viewport->Invalidate();
					}
				}),
				LOCTEXT("SplatSizeLabel", "Splat Size")
			));
		}));
}

void FAccumulationDOFEditorModule::OnLevelViewportClientListChanged()
{
	if (!GEditor)
	{
		return;
	}

	const TArray<FLevelEditorViewportClient*> LevelViewportClients = GEditor->GetLevelViewportClients();

	// Clean up viewports that no longer exist from ConfiguredViewports tracking

	for (auto ViewportIt = ConfiguredViewports.CreateIterator(); ViewportIt; ++ViewportIt)
	{
		FViewportPair& ViewportData = *ViewportIt;

		if (!LevelViewportClients.ContainsByPredicate([ViewportData](const FLevelEditorViewportClient* Other)
			{ return Other == ViewportData.Key; }))
		{
			// Viewport was removed so we save settings and clean up

			const FAccumulationDOFViewportSettings* Settings = ViewportManager->GetViewportSettings(ViewportData.Key);

			if (Settings)
			{
				GetMutableDefault<UAccumulationDOFLevelViewportSettings>()->SetViewportSettings(ViewportData.Value, *Settings);
				GetMutableDefault<UAccumulationDOFLevelViewportSettings>()->SaveConfig();
				ViewportManager->RemoveViewportSettings(ViewportData.Key);
			}

			ViewportIt.RemoveCurrent();
		}
	}

	// Also cleanup any extensions for viewports not in ConfiguredViewports
	ViewportManager->RemoveInvalidViewports(LevelViewportClients);

	// Set up new viewports
	for (FLevelEditorViewportClient* LevelViewportClient : LevelViewportClients)
	{
		SetupViewportDisplaySettings(LevelViewportClient);
	}
}

void FAccumulationDOFEditorModule::OnEngineLoopInitComplete()
{
	if (GEditor)
	{
		GEditor->OnLevelViewportClientListChanged().AddRaw(this, &FAccumulationDOFEditorModule::OnLevelViewportClientListChanged);
	}
}

void FAccumulationDOFEditorModule::SetupViewportDisplaySettings(FLevelEditorViewportClient* Client)
{
	if (!ConfiguredViewports.ContainsByPredicate([Client](const FViewportPair& Other)
		{ return Other.Key == Client; }))
	{
		TSharedPtr<SLevelViewport> LevelViewport = StaticCastSharedPtr<SLevelViewport>(Client->GetEditorViewportWidget());

		if (LevelViewport.IsValid())
		{
			TOptional<FAccumulationDOFViewportSettings> PresetConfig =
				GetDefault<UAccumulationDOFLevelViewportSettings>()->GetViewportSettings(LevelViewport->GetConfigKey());
			if (PresetConfig.IsSet())
			{
				FAccumulationDOFViewportSettings& ViewportConfig =
					ViewportManager->FindOrAddViewportSettings(Client);

				ViewportConfig = PresetConfig.GetValue();

				FViewportPair NewEntry(Client, LevelViewport->GetConfigKey());
				ConfiguredViewports.Emplace(MoveTemp(NewEntry));
			}
		}
	}
}

void FAccumulationDOFEditorModule::EnsureViewportTrackedForPersistence(FLevelEditorViewportClient* Client, TSharedPtr<SLevelViewport> LevelViewport)
{
	if (!Client || !LevelViewport.IsValid())
	{
		return;
	}

	if (!ConfiguredViewports.ContainsByPredicate([Client](const FViewportPair& Other)
		{ return Other.Key == Client; }))
	{
		FViewportPair NewEntry(Client, LevelViewport->GetConfigKey());
		ConfiguredViewports.Emplace(MoveTemp(NewEntry));
	}
}

IMPLEMENT_MODULE(FAccumulationDOFEditorModule, AccumulationDOFEditor)

#undef LOCTEXT_NAMESPACE
