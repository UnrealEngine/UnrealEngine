// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanManager.h"

#include "MetaHumanAssetReport.h"
#include "ProjectUtilities/MetaHumanAssetManager.h"
#include "UI/MetaHumanStyleSet.h"
#include "UI/SAssetGroupItemView.h"
#include "UI/SAssetGroupNavigation.h"
#include "UI/SPackageDestinationDialog.h"
#include "UI/SPackagingInstructions.h"
#include "Verification/MetaHumanVerificationRuleCollection.h"
#include "Verification/VerifyMetaHumanCharacter.h"
#include "Verification/VerifyMetaHumanGroom.h"
#include "Verification/VerifyMetaHumanOutfitClothing.h"
#include "Verification/VerifyMetaHumanSkeletalClothing.h"
#include "Verification/VerifyMetaHumanPackageSource.h"
#include "Verification/VerifyObjectValid.h"

#include "DesktopPlatformModule.h"
#include "EngineAnalytics.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IMainFrameModule.h"
#include "Interfaces/IPluginManager.h"
#include "MetaHumanSDKEditor.h"
#include "Misc/ScopedSlowTask.h"
#include "Misc/MessageDialog.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "ToolMenus.h"
#include "Algo/AllOf.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Widgets/Layout/SWidgetSwitcher.h"

#define LOCTEXT_NAMESPACE "MetaHumanManager"

namespace UE::MetaHuman
{

/**
 * The main MetaHuman Manager window.
 */
class SMetaHumanManagerWindow final : public SWindow
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanManagerWindow)
		{
		}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		AnalyticsEvent(TEXT("ManagerShown"));

		SWindow::Construct(
			SWindow::FArguments()
			.Title(LOCTEXT("MetaHumanManagerTitle", "MetaHuman Manager"))
			.SupportsMinimize(true)
			.SupportsMaximize(true)
			.ClientSize(FMetaHumanStyleSet::Get().GetVector("MetaHumanManager.WindowSize"))
			.MinWidth(FMetaHumanStyleSet::Get().GetFloat("MetaHumanManager.WindowMinWidth"))
			.MinHeight(FMetaHumanStyleSet::Get().GetFloat("MetaHumanManager.WindowMinHeight"))
			[
				SNew(SWidgetSwitcher)
				.WidgetIndex(this, &SMetaHumanManagerWindow::GetMainSwitcherIndex)
				+ SWidgetSwitcher::Slot()
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				[
					SNew(SPackagingInstructions)
				]
				+ SWidgetSwitcher::Slot()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.MinWidth(FMetaHumanStyleSet::Get().GetFloat("MetaHumanManager.NavigationWidth"))
					.MaxWidth(FMetaHumanStyleSet::Get().GetFloat("MetaHumanManager.NavigationWidth"))
					.FillContentWidth(0)
					[
						SAssignNew(Navigation, SAssetGroupNavigation)
						.OnNavigate(FOnNavigate::CreateSP(this, &SMetaHumanManagerWindow::OnNavigationChanged))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.FillContentWidth(1)
					.Padding(FMetaHumanStyleSet::Get().GetMargin("MetaHumanManager.ItemViewPadding"))
					[
						SAssignNew(ItemView, SAssetGroupItemView)
						.EnablePackageButton(this, &SMetaHumanManagerWindow::EnablePackageButton)
						.VerifyButtonText(this, &SMetaHumanManagerWindow::GetVerifyButtonText)
						.PackageButtonText(this, &SMetaHumanManagerWindow::GetPackageButtonText)
						.OnVerify(FOnVerify::CreateSP(this, &SMetaHumanManagerWindow::VerifyItems))
						.OnPackage(FOnPackage::CreateSP(this, &SMetaHumanManagerWindow::PackageItems))
					]
				]
			]
		);

		// Populate the navigation sections and trigger the initial OnNavigate so
		// that the widget switcher flips to the content view and the detail pane
		// shows the first item.
		Refresh();
	}

	virtual bool OnIsActiveChanged(const FWindowActivateEvent& ActivateEvent) override
	{
		// IsActive is updated after this function is called, so this catches only events which change us from
		// a non-active to an active state. This avoids too much churn.
		if (!IsActive() && ActivateEvent.GetActivationType() != FWindowActivateEvent::EA_Deactivate)
		{
			Refresh();
		}
		return SWindow::OnIsActiveChanged(ActivateEvent);
	}

private:
	int GetMainSwitcherIndex() const
	{
		return bHasItems ? 1 : 0;
	}

	bool EnablePackageButton() const
	{
		return !MultiSelectItems.IsEmpty() && Algo::AllOf(MultiSelectItems, [](const TSharedRef<FMetaHumanAssetDescription>& Item)
		{
			return IsValid(Item->VerificationReport) && Item->VerificationReport->GetReportResult() == EMetaHumanOperationResult::Success;
		});
	}

	FText GetVerifyButtonText() const
	{
		const int32 Count = MultiSelectItems.Num();
		if (Count > 1)
		{
			return FText::Format(LOCTEXT("VerifyItemsButtonFmt", "Verify {0} Items"), Count);
		}
		return LOCTEXT("VerifyButtonText", "Verify");
	}

	FText GetPackageButtonText() const
	{
		const int32 Count = MultiSelectItems.Num();
		if (Count > 1)
		{
			return FText::Format(LOCTEXT("PackageItemsButtonFmt", "Package {0} Items..."), Count);
		}
		return LOCTEXT("PackageButtonText", "Package...");
	}

	void Refresh()
	{
		Navigation->Refresh();
		RefreshItemView();
	}

	void RefreshItemView()
	{
		if (ItemView.IsValid())
		{
			// Keep the detail pane showing the last-clicked item; update the "others selected" count.
			const TSharedPtr<FMetaHumanAssetDescription> DetailItem = DetailSelection.IsValid()
				? DetailSelection
				: nullptr;

			const int32 OtherCount = MultiSelectItems.Num() > 1 ? MultiSelectItems.Num() - 1 : 0;
			ItemView->SetItem(DetailItem, OtherCount);
		}
	}

	/** Called by SAssetGroupNavigation whenever the user's selection changes. */
	void OnNavigationChanged(const FNavigatePayload& Payload)
	{
		bHasItems = true;

		DetailSelection = Payload.DetailItems.IsEmpty() ? nullptr : Payload.DetailItems[0].ToSharedPtr();
		MultiSelectItems = Payload.MultiSelectItems;

		// The subtitle count is derived here from the authoritative MultiSelectItems array.
		// Every mutation of CheckedItems in SAssetGroupNavigation fires this delegate, so this
		// value is always consistent with the navigation layer's source of truth.
		RefreshItemView();
	}

	void VerifyItems()
	{
		if (MultiSelectItems.IsEmpty())
		{
			return;
		}

		// Verification requires packages to be saved on disk for correct reference checking, so prompt the user to save
		// if there are any unsaved packages. This is important for files that have just been copied into position or
		// just generated from MHC.
		constexpr bool bPromptUserToSave = true;
		constexpr bool bSaveMapPackages = false;
		constexpr bool bSaveContentPackages = true;
		constexpr bool bFastSave = false;
		constexpr bool bNotifyNoPackagesSaved = false;
		constexpr bool bCanBeDeclined = false;
		bool bOutPackagesNeededSaving = false;
		if (!FEditorFileUtils::SaveDirtyPackages(bPromptUserToSave, bSaveMapPackages, bSaveContentPackages, bFastSave, bNotifyNoPackagesSaved, bCanBeDeclined, &bOutPackagesNeededSaving))
		{
			return;
		}

		FScopedSlowTask VerifyingTask((MultiSelectItems.Num() * 2) + 1, LOCTEXT("VerificationProgressMessage", "Verifying assets..."));
		VerifyingTask.MakeDialog();

		for (const TSharedRef<FMetaHumanAssetDescription>& SelectedItem : MultiSelectItems)
		{
			if (bOutPackagesNeededSaving)
			{
				constexpr bool bForceRescan = true;
				IAssetRegistry::GetChecked().ScanPathsSynchronous({SelectedItem->AssetData.PackagePath.ToString()}, bForceRescan);
				UMetaHumanAssetManager::UpdateAssetDependencies(SelectedItem.Get());
			}

			VerifyingTask.EnterProgressFrame(1, FText::Format(LOCTEXT("LoadingMessage", "Loading {0}."), FText::FromName(SelectedItem->Name)));

			UMetaHumanVerificationRuleCollection* VerificationCollection = NewObject<UMetaHumanVerificationRuleCollection>();

			// Common verification tests
			VerificationCollection->AddVerificationRule(NewObject<UVerifyObjectValid>());
			VerificationCollection->AddVerificationRule(NewObject<UVerifyMetaHumanPackageSource>());

			// AssetType-specific verification tests
			// Note that character assets do not currently have any asset-type-specific verification as they are
			// strongly typed and so the default asset verification is sufficient.
			if (SelectedItem->AssetType == EMetaHumanAssetType::CharacterAssembly)
			{
				VerificationCollection->AddVerificationRule(NewObject<UVerifyMetaHumanCharacter>());
			}
			if (SelectedItem->AssetType == EMetaHumanAssetType::SkeletalClothing)
			{
				VerificationCollection->AddVerificationRule(NewObject<UVerifyMetaHumanSkeletalClothing>());
			}
			if (SelectedItem->AssetType == EMetaHumanAssetType::OutfitClothing)
			{
				VerificationCollection->AddVerificationRule(NewObject<UVerifyMetaHumanOutfitClothing>());
			}
			if (SelectedItem->AssetType == EMetaHumanAssetType::Groom)
			{
				VerificationCollection->AddVerificationRule(NewObject<UVerifyMetaHumanGroom>());
			}

			// TODO: get actual export options from UI
			FMetaHumanVerificationOptions VerificationOptions{
				false, // bVerbose
				false  // bTreatWarningsAsErrors
			};

			TStrongObjectPtr<UMetaHumanAssetReport> LifetimeManager;
			LifetimeManager.Reset(NewObject<UMetaHumanAssetReport>());
			TStrongObjectPtr<UObject> Asset(SelectedItem->AssetData.GetAsset());
			VerifyingTask.EnterProgressFrame(1, FText::Format(LOCTEXT("VerifyingMessage", "Verifying {0}."), FText::FromName(SelectedItem->Name)));
			VerificationCollection->ApplyAllRules(Asset.Get(), LifetimeManager.Get(), VerificationOptions);
			SelectedItem->VerificationReport = LifetimeManager.Get();

			// Keep hold of all reports until we close the window.
			Reports.Add(LifetimeManager);
		}

		// This is just to stop it sitting at 100% completed when there is still work to do.
		VerifyingTask.EnterProgressFrame();

		// Refresh the UI
		RefreshItemView();
	}

	void PackageItems()
	{
		if (MultiSelectItems.IsEmpty())
		{
			return;
		}

		// ── Single-item fast path: no modal, behaves exactly as before ────────
		if (MultiSelectItems.Num() == 1)
		{
			PackageCombined();
			return;
		}

		// ── Multi-item: show the destination mode dialog ──────────────────────
		// ChosenMode is captured by reference into the OnModeSelected delegate and also into
		// the OnWindowClosed hook below, so it must outlive the modal. This is safe because
		// FSlateApplication::AddModalWindow is synchronous on the game thread for editor modals:
		// it pumps the Slate tick loop internally and only returns once the window is destroyed.
		// ChosenMode is therefore valid and fully written before the line after AddModalWindow.
		EPackageDestinationMode ChosenMode = EPackageDestinationMode::Cancelled;

		TSharedRef<SWindow> DialogWindow = SNew(SWindow)
			.Title(FText::Format(
				LOCTEXT("PackageDialogTitle", "Package {0} Assets"),
				MultiSelectItems.Num()))
			.SupportsMinimize(false)
			.SupportsMaximize(false)
			.SizingRule(ESizingRule::Autosized)
			.IsTopmostWindow(true)
			[
				SNew(SPackageDestinationDialog)
				.AssetCount(MultiSelectItems.Num())
				.OnModeSelected_Lambda([&ChosenMode](EPackageDestinationMode Mode)
				{
					ChosenMode = Mode;
				})
			];

		// Register an OnWindowClosed hook so that dismissing the dialog via the OS close button
		// (which bypasses the Cancel button) still results in the Cancelled state being set,
		// keeping the contract symmetric with the explicit Cancel path.
		DialogWindow->SetOnWindowClosed(FOnWindowClosed::CreateLambda([&ChosenMode](const TSharedRef<SWindow>&)
		{
			if (ChosenMode == EPackageDestinationMode::Cancelled)
			{
				// Already Cancelled — either the Cancel button was clicked or no choice was made.
				// Either way, no further action needed; the value is already correct.
			}
			// If a choice was made before the window closed (e.g. button click fires delegate
			// then RequestDestroyWindow), ChosenMode is already set — do not overwrite it.
		}));

		// Synchronous modal pump — returns only after the window is fully closed.
		FSlateApplication::Get().AddModalWindow(DialogWindow, AsShared());

		if (ChosenMode == EPackageDestinationMode::CombinedArchive)
		{
			PackageCombined();
		}
		else if (ChosenMode == EPackageDestinationMode::SeparateArchives)
		{
			PackageSeparate();
		}
		// Cancelled — do nothing.
	}

	/** Package all selected items into one combined archive chosen by SaveFileDialog. */
	void PackageCombined()
	{
		IDesktopPlatform* DesktopPlatformModule = FDesktopPlatformModule::Get();
		TArray<FString> SelectedFilenames;
		// Use the first item's name as the default filename suggestion.
		const FString DefaultName = MultiSelectItems.IsEmpty() ? TEXT("") : MultiSelectItems[0]->Name.ToString();
		if (!DesktopPlatformModule || !DesktopPlatformModule->SaveFileDialog(
			FSlateApplication::Get().FindBestParentWindowHandleForDialogs(AsShared()),
			TEXT("Save as MetaHuman Package file..."),
			TEXT(""),
			DefaultName,
			TEXT("MetaHuman Package file (*.mhpkg)|*.mhpkg"),
			EFileDialogFlags::None,
			SelectedFilenames))
		{
			return;
		}

		if (SelectedFilenames.IsEmpty())
		{
			return;
		}

		FScopedSlowTask PackagingTask(1, LOCTEXT("PackagingProgressMessage", "Packaging Assets..."));
		PackagingTask.MakeDialog();
		PackagingTask.EnterProgressFrame();

		TArray<FMetaHumanAssetDescription> ToPackage;
		for (const TSharedRef<FMetaHumanAssetDescription>& SelectedItem : MultiSelectItems)
		{
			FMetaHumanAssetDescription Item = SelectedItem.Get();
			UMetaHumanAssetManager::UpdateAssetDependencies(Item);
			UMetaHumanAssetManager::UpdateAssetDetails(Item);
			ToPackage.Add(Item);
		}

		UMetaHumanAssetManager::CreateArchive(ToPackage, SelectedFilenames[0]);
		FPlatformProcess::ExploreFolder(*SelectedFilenames[0]);
	}

	/** Package each selected item into its own archive inside a folder chosen by OpenDirectoryDialog. */
	void PackageSeparate()
	{
		IDesktopPlatform* DesktopPlatformModule = FDesktopPlatformModule::Get();
		FString SelectedFolder;
		if (!DesktopPlatformModule || !DesktopPlatformModule->OpenDirectoryDialog(
			FSlateApplication::Get().FindBestParentWindowHandleForDialogs(AsShared()),
			TEXT("Choose a folder to save MetaHuman Package files into..."),
			TEXT(""),
			SelectedFolder))
		{
			return;
		}

		FScopedSlowTask PackagingTask(static_cast<float>(MultiSelectItems.Num()),
			LOCTEXT("PackagingSeparateProgressMessage", "Packaging Assets..."));
		PackagingTask.MakeDialog();

		FString LastOutputPath;
		for (const TSharedRef<FMetaHumanAssetDescription>& SelectedItem : MultiSelectItems)
		{
			PackagingTask.EnterProgressFrame(1, FText::Format(
				LOCTEXT("PackagingSeparateItemMessage", "Packaging {0}..."),
				FText::FromName(SelectedItem->Name)));

			FMetaHumanAssetDescription Item = SelectedItem.Get();
			UMetaHumanAssetManager::UpdateAssetDependencies(Item);
			UMetaHumanAssetManager::UpdateAssetDetails(Item);

			// Derive the output filename from the leaf segment of the package path.
			const FString ArchiveFilename = FPackageName::GetShortName(Item.AssetData.PackageName) + TEXT(".mhpkg");
			LastOutputPath = FPaths::Combine(SelectedFolder, ArchiveFilename);

			// Guard against filename collisions — two assets in different sections can share
			// the same short name (e.g. a Character and a Groom both called "Ada").
			if (FPaths::FileExists(LastOutputPath))
			{
				const FText WarningMessage = FText::Format(
					LOCTEXT("OverwriteWarning",
						"The file \"{0}\" already exists in the output folder.\n\n"
						"Continuing will overwrite it. Do you want to proceed?"),
					FText::FromString(ArchiveFilename));

				if (FMessageDialog::Open(EAppMsgType::YesNo, WarningMessage) != EAppReturnType::Yes)
				{
					continue;
				}
			}

			UMetaHumanAssetManager::CreateArchive({Item}, LastOutputPath);
		}

		// Open the output folder so the user can see all the produced files.
		FPlatformProcess::ExploreFolder(*SelectedFolder);
	}

	TSharedPtr<SAssetGroupItemView> ItemView;
	TSharedPtr<SAssetGroupNavigation> Navigation;

	// Required to stop Reports being GC'd as lifetime management within Slate does not use UE GC-aware pointers
	TArray<TStrongObjectPtr<UMetaHumanAssetReport>> Reports;

	/** The single item currently shown in the detail pane (last clicked). */
	TSharedPtr<FMetaHumanAssetDescription> DetailSelection;

	/**
	 * The full set of items to operate on (verify / package).
	 * In single-select mode this always has 0 or 1 entry.
	 * In multi-select mode it contains all checked items across sections.
	 */
	TArray<TSharedRef<FMetaHumanAssetDescription>> MultiSelectItems;

	bool bHasItems = false;
};

class FMetaHumanManagerImpl
{
	static void RegisterMenuItems()
	{
		// Create the MetaHumanManager entry for the main window menu
		if (UToolMenu* WindowMenu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Window")))
		{
			WindowMenu->FindOrAddSection("MetaHuman", LOCTEXT("MetaHumanSection", "MetaHuman"), {TEXT("Log"), EToolMenuInsertType::Before})
					.AddMenuEntry(
						MetaHumanManagerMenuItemName,
						MetaHumanManagerName,
						MetaHumanManagerToolTip,
						FSlateIcon(FMetaHumanStyleSet::Get().GetStyleSetName(), "MenuIcon"),
						FUIAction(
							FExecuteAction::CreateStatic(&FMetaHumanManager::CreateWindow)
						)
					);
		}
	}

	// UI management
	void InitializeStyle()
	{
		FSlateStyleRegistry::RegisterSlateStyle(FMetaHumanStyleSet::Get());
		FSlateApplication::Get().GetRenderer()->ReloadTextureResources();
	}

	void DestroyStyle()
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(FMetaHumanStyleSet::Get());
	}

	// UI strings
	static const FText MetaHumanManagerToolTip;
	static const FText MetaHumanManagerName;

	// UI element names
	static const FName MetaHumanManagerMenuItemName;

	// Handle to UI instance
	TWeakPtr<SWindow> MaybeCurrentWindow;

public:
	void Initialize()
	{
		if (FSlateApplicationBase::IsInitialized() && IPluginManager::Get().FindEnabledPlugin(TEXT("MetaHumanCharacter")))
		{
			// Register UI entrypoints
			InitializeStyle();
			RegisterMenuItems();
		}
	}

	void Shutdown()
	{
		if (FSlateApplicationBase::IsInitialized())
		{
			// Clean up UI
			DestroyStyle();
		}
	}

	void CreateWindow()
	{
		TSharedPtr<SWindow> CurrentWindow = MaybeCurrentWindow.Pin();
		if (CurrentWindow.IsValid())
		{
			CurrentWindow->BringToFront();
		}
		else
		{
			IMainFrameModule& MainFrameModule = FModuleManager::LoadModuleChecked<IMainFrameModule>(TEXT("MainFrame"));
			TSharedRef<SWindow> NewWindow = SNew(SMetaHumanManagerWindow);
			if (MainFrameModule.GetParentWindow().IsValid())
			{
				FSlateApplication::Get().AddWindowAsNativeChild(NewWindow, MainFrameModule.GetParentWindow().ToSharedRef());
			}
			else
			{
				FSlateApplication::Get().AddWindow(NewWindow);
			}
			MaybeCurrentWindow = NewWindow.ToWeakPtr();
		}
	}
};

// Statics:
TUniquePtr<FMetaHumanManagerImpl> FMetaHumanManager::Instance;
const FText FMetaHumanManagerImpl::MetaHumanManagerToolTip = LOCTEXT("MenuTooltip", "Launch MetaHuman Manager");
const FText FMetaHumanManagerImpl::MetaHumanManagerName = LOCTEXT("MenuName", "MetaHuman Manager");

// UI element names
const FName FMetaHumanManagerImpl::MetaHumanManagerMenuItemName = TEXT("OpenMetaHumanManagerTab");


void FMetaHumanManager::Initialize()
{
	if (!Instance.IsValid())
	{
		Instance = MakeUnique<FMetaHumanManagerImpl>();
	}
	Instance->Initialize();
}

void FMetaHumanManager::Shutdown()
{
	Instance.Reset();
}

void FMetaHumanManager::CreateWindow()
{
	if (Instance.IsValid())
	{
		Instance->CreateWindow();
	}
}

} // namespace UE::MetaHuman

#undef LOCTEXT_NAMESPACE
