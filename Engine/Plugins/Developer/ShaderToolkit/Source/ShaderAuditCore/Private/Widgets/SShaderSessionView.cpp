// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SShaderSessionView.h"
#include "Async/Async.h"

#include "CoreGlobals.h"
#include "HAL/PlatformProcess.h"
#include "Features/IModularFeatures.h"
#include "IShaderAuditExtension.h"
#include "Logging/LogMacros.h"
#include "ShaderAuditSession.h"
#include "ShaderAuditProgress.h"
#include "ShaderBytecodeDatabase.h"
#include "ShaderPlatformHashes.h"
#include "ZenShaderLibraryInput.h"
#include "ShaderLibrary/ShaderLibraryInput.h"
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SInspectShaderSessionWidget.h"
#include "Widgets/SShaderCostTreeMap.h"
#include "Widgets/SSHKEntryListWidget.h"

#define LOCTEXT_NAMESPACE "ShaderSessionView"

// ============================================================================
// SShaderSessionView
// ============================================================================

// Aggregate ExtendShaderContextMenu across all registered IShaderAuditExtension instances
// into a single delegate. Snapshot at construct time; late-registered extensions are picked up
// on next session view construct (consistent with how toolbar contributions are handled today).
static FOnBuildShaderContextMenu MakeAggregatedShaderContextMenuHook()
{
	return FOnBuildShaderContextMenu::CreateLambda(
		[](FMenuBuilder& MenuBuilder, const FShaderAuditMenuShaderContext& ShaderContext)
		{
			TArray<IShaderAuditExtension*> Extensions =
				IModularFeatures::Get().GetModularFeatureImplementations<IShaderAuditExtension>(IShaderAuditExtension::FeatureName);
			for (IShaderAuditExtension* Extension : Extensions)
			{
				Extension->ExtendShaderContextMenu(MenuBuilder, ShaderContext);
			}
		});
}

void SShaderSessionView::Construct(const FArguments& InArgs)
{
	Session = InArgs._Session;
	OnFetchMaterialHierarchyHook = InArgs._OnFetchMaterialHierarchy;

	const FOnBuildShaderContextMenu ShaderContextMenuHook = MakeAggregatedShaderContextMenuHook();
	ChildSlot
	[
		SNew(SVerticalBox)

		// Toolbar: view toggle
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.f)
		[
			SAssignNew(ToolbarBox, SHorizontalBox)

			// View toggle buttons
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("SpreadsheetView", "Spreadsheets"))
				.OnClicked_Lambda([this]()
				{
					if (ViewSwitcher.IsValid()) { ViewSwitcher->SetActiveWidgetIndex(0); }
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("RawSHKView", "Raw SHK"))
				.OnClicked_Lambda([this]()
				{
					if (ViewSwitcher.IsValid()) { ViewSwitcher->SetActiveWidgetIndex(1); }
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(2.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("TreemapView", "Cost Treemap"))
				.OnClicked_Lambda([this]()
				{
					if (ViewSwitcher.IsValid()) { ViewSwitcher->SetActiveWidgetIndex(2); }
					return FReply::Handled();
				})
			]
			// Explicit completed-cook selection for both editor and standalone session views.
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(12.f, 0.f, 2.f, 0.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("LoadProjectStore", "Load ProjectStore..."))
				.ToolTipText(LOCTEXT("LoadProjectStoreTip", "Attach shader libraries from a selected ue.projectstore cook."))
				.IsEnabled_Lambda([]() { return !FScopedProgressTask::IsAnyActive(); })
				.OnClicked_Lambda([this]()
				{
					if (!Session.IsValid())
					{
						return FReply::Handled();
					}
					IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
					if (!DesktopPlatform)
					{
						return FReply::Handled();
					}
					TArray<FString> SelectedFiles;
					if (!DesktopPlatform->OpenFileDialog(
						FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
						TEXT("Select completed cook ProjectStore"),
						FPaths::GetPath(Session->Filename),
						TEXT("ue.projectstore"),
						TEXT("ProjectStore (*.projectstore)|*.projectstore"),
						EFileDialogFlags::None,
						SelectedFiles) || SelectedFiles.IsEmpty())
					{
						return FReply::Handled();
					}
					LoadProjectStore(SelectedFiles[0]);
					return FReply::Handled();
				})
			]
			// "Fetch Material Hierarchy" button -- visible only when the caller bound a hook
			// (typically: editor module that walks the Asset Registry).
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(16.f, 0.f, 2.f, 0.f)
			[
				SNew(SButton)
				.Visibility_Lambda([this]()
				{
					return OnFetchMaterialHierarchyHook.IsBound() ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.Text_Lambda([this]()
				{
					return Session.IsValid() && Session->HasMaterialHierarchy()
						? LOCTEXT("HierarchyLoaded", "Material Hierarchy Loaded")
						: LOCTEXT("FetchHierarchy", "Fetch Material Hierarchy");
				})
				.ToolTipText(LOCTEXT("FetchHierarchyTip", "Fetch material parent hierarchy from the editor's Asset Registry."))
				.OnClicked_Lambda([this]()
				{
					if (!Session.IsValid())
					{
						return FReply::Handled();
					}

					OnFetchMaterialHierarchyHook.ExecuteIfBound(Session);

					if (Session->HasMaterialHierarchy() && CostTreeMapWidget.IsValid())
					{
						CostTreeMapWidget->RebuildFromFilters();
					}

					return FReply::Handled();
				})
			]
		]

		// Content area
		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SAssignNew(ViewSwitcher, SWidgetSwitcher)
			.WidgetIndex(0)

			// Index 0: Spreadsheet view
			+ SWidgetSwitcher::Slot()
			[
				SAssignNew(InspectWidget, SInspectShaderSessionWidget)
			]

			// Index 1: Raw SHK entry list
			+ SWidgetSwitcher::Slot()
			[
				SAssignNew(RawSHKWidget, SSHKEntryListWidget)
				.OnBuildShaderContextMenu(ShaderContextMenuHook)
			]

			// Index 2: Cost Treemap view
			+ SWidgetSwitcher::Slot()
			[
				SAssignNew(CostTreeMapWidget, SShaderCostTreeMap)
				.OnExtendAssetContextMenu(InArgs._OnExtendAssetContextMenu)
				.OnOpenAssetInContentBrowser(InArgs._OnOpenAssetInContentBrowser)
				.OnBuildShaderContextMenu(ShaderContextMenuHook)
			]
		]
	];

	// Initialize with session data
	if (Session.IsValid())
	{
		Session->OnBytecodeChanged.AddSP(this, &SShaderSessionView::RefreshBytecodeViews);
		RefreshBytecodeViews();
	}

	// Discover and integrate registered extensions
	TArray<IShaderAuditExtension*> Extensions = IModularFeatures::Get().GetModularFeatureImplementations<IShaderAuditExtension>(IShaderAuditExtension::FeatureName);
	for (IShaderAuditExtension* Extension : Extensions)
	{
		AddExtensionContributions(*Extension);
	}

	// Listen for late-registering / unregistering extensions
	IModularFeatures::Get().OnModularFeatureRegistered().AddRaw(this, &SShaderSessionView::OnModularFeatureRegistered);
	IModularFeatures::Get().OnModularFeatureUnregistered().AddRaw(this, &SShaderSessionView::OnModularFeatureUnregistered);
}

SShaderSessionView::~SShaderSessionView()
{
	if (Session.IsValid()) { Session->OnBytecodeChanged.RemoveAll(this); }
	IModularFeatures::Get().OnModularFeatureRegistered().RemoveAll(this);
	IModularFeatures::Get().OnModularFeatureUnregistered().RemoveAll(this);
}

void SShaderSessionView::RefreshBytecodeViews()
{
	if (InspectWidget.IsValid()) { InspectWidget->SetSession(Session); }
	if (RawSHKWidget.IsValid()) { RawSHKWidget->SetSession(Session); }
	if (CostTreeMapWidget.IsValid()) { CostTreeMapWidget->SetSession(Session); }
}

void SShaderSessionView::LoadProjectStore(const FString& Filename)
{
	// Progress pumps Slate. Keep the widget/session alive and join each worker before
	// returning, including cancellation or exit, so shutdown cannot unload their modules.
	const TSharedRef<SShaderSessionView> This = SharedThis(this);
	const TSharedPtr<FShaderAuditSession> SelectedSession = This->Session;
	const FString SessionTag = SelectedSession->SessionName.IsEmpty() ? FString() : TEXT("-") + SelectedSession->SessionName;
	FScopedProgressTask Progress(2.f, LOCTEXT("ReadingProjectStore", "Reading selected ProjectStore shader libraries..."));
	bool bCancelled = false;
	const auto JoinWithProgress = [&](TFuture<bool>& Task)
	{
		while (!Task.IsReady())
		{
			Progress.EnterProgressFrame(0.f);
			bCancelled |= Progress.ShouldCancel() || IsEngineExitRequested();
			FPlatformProcess::Sleep(0.01f);
		}
		const bool bSucceeded = Task.Get();
		bCancelled |= Progress.ShouldCancel() || IsEngineExitRequested();
		return bSucceeded;
	};
	FString Error;
	TUniquePtr<FShaderBytecodeDatabase> Database = MakeUnique<FShaderBytecodeDatabase>();
	TFuture<bool> OpenTask = Async(EAsyncExecution::Thread, [&]()
	{
		TArray<TPair<FString, TUniquePtr<IShaderLibraryInput>>> Inputs;
		if (!OpenZenShaderLibraryInputs(Filename, Inputs, Error))
		{
			return false;
		}
		for (auto& Pair : Inputs)
		{
			if (!SessionTag.IsEmpty() && !Pair.Key.Contains(SessionTag, ESearchCase::IgnoreCase))
			{
				continue;
			}
			if (Database->ImportShaderInput(MoveTemp(Pair.Value), Pair.Key) < 0)
			{
				Error = FString::Printf(TEXT("Invalid shader library input %ls"), *Pair.Key);
				return false;
			}
		}
		if (Database->GetArchives().IsEmpty())
		{
			Error = TEXT("Selected ProjectStore has no shader inputs matching this session format");
			return false;
		}
		return true;
	});
	const bool bOpened = JoinWithProgress(OpenTask);
	if (bCancelled) { return; }
	if (!bOpened)
	{
		UE_LOGF(LogTemp, Error, "Cannot load ProjectStore %ls: %ls", *Filename, *Error);
		return;
	}
	// First resolve shader-format modules on the game thread without reading payloads.
	TArray<UE::ShaderAudit::FShaderPlatformHash> Hashes;
	if (!UE::ShaderAudit::ComputePlatformShaderHashes(*Database, {}, Hashes))
	{
		UE_LOGF(LogTemp, Error, "Cannot compute ProjectStore shader hashes: this session format is unavailable");
		return;
	}
	Progress.EnterProgressFrame(1.f, LOCTEXT("HashingProjectStore", "Reading and hashing selected shader payloads..."));
	if (Progress.ShouldCancel() || IsEngineExitRequested()) { return; }
	TFuture<bool> HashTask = Async(EAsyncExecution::Thread, [&]()
	{
		return UE::ShaderAudit::ComputePlatformShaderHashes(*Database, Database->GetHashes(), Hashes);
	});
	const bool bHashed = JoinWithProgress(HashTask);
	if (bCancelled) { return; }
	if (!bHashed)
	{
		UE_LOGF(LogTemp, Error, "Cannot read or decode selected ProjectStore shader payloads: %ls", *Filename);
		return;
	}
	// Unsupported platform-hash hooks return success with omitted hashes. Actual
	// acquisition/decompression failures above leave the previously selected source intact.
	FShaderAuditSession& TargetSession = *SelectedSession;
	TargetSession.BytecodeDatabase = MakeShareable(Database.Release());
	TargetSession.RefreshBytecodeStats();
	for (FShaderAuditSession::FUniqueShader& Shader : TargetSession.UniqueShaders)
	{
		Shader.PlatformHash.Reset();
		Shader.PlatformHashSecondary.Reset();
	}
	for (UE::ShaderAudit::FShaderPlatformHash& Hash : Hashes)
	{
		if (const int32* Index = TargetSession.ShaderHashToIndex.Find(Hash.OutputHash))
		{
			TargetSession.UniqueShaders[*Index].PlatformHash = MoveTemp(Hash.PlatformHash);
			TargetSession.UniqueShaders[*Index].PlatformHashSecondary = MoveTemp(Hash.PlatformHashSecondary);
		}
	}
	TargetSession.NotifyBytecodeChanged();
}

void SShaderSessionView::AddExtensionContributions(IShaderAuditExtension& Extension)
{
	if (!ToolbarBox.IsValid() || !ViewSwitcher.IsValid())
	{
		return;
	}

	TArray<FShaderAuditExtensionContribution> Contributions = Extension.GetContributions();
	for (const FShaderAuditExtensionContribution& Contribution : Contributions)
	{
		// Add a view tab if the extension provides one
		if (!Contribution.ViewTabLabel.IsEmpty() && Contribution.CreateViewWidget)
		{
			const int32 ViewIndex = NextExtensionViewIndex++;
			TSharedRef<SWidget> ViewWidget = Contribution.CreateViewWidget(Session);
			ViewSwitcher->AddSlot()[ViewWidget];

			FText Label = Contribution.ViewTabLabel;
			ToolbarBox->AddSlot()
				.AutoWidth()
				.Padding(2.f)
				[
					SNew(SButton)
					.Text(Label)
					.OnClicked_Lambda([this, ViewIndex]()
					{
						if (ViewSwitcher.IsValid()) { ViewSwitcher->SetActiveWidgetIndex(ViewIndex); }
						return FReply::Handled();
					})
				];
		}

		// Add toolbar widgets if the extension provides them
		if (Contribution.CreateToolbarWidget)
		{
			TSharedRef<SWidget> ToolbarWidget = Contribution.CreateToolbarWidget(Session);
			ToolbarBox->AddSlot()
				.AutoWidth()
				.Padding(2.f)
				[
					ToolbarWidget
				];
		}
	}
}

void SShaderSessionView::OnModularFeatureRegistered(const FName& Type, IModularFeature* Feature)
{
	if (Type == IShaderAuditExtension::FeatureName)
	{
		AddExtensionContributions(*static_cast<IShaderAuditExtension*>(Feature));
	}
}

void SShaderSessionView::OnModularFeatureUnregistered(const FName& Type, IModularFeature* Feature)
{
	// Extensions are expected to live for the duration of the module.
	// If dynamic removal becomes needed, we can rebuild the toolbar here.
}
#undef LOCTEXT_NAMESPACE
