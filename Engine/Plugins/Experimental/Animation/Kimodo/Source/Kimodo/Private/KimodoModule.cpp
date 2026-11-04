// Copyright Epic Games, Inc. All Rights Reserved.

#include "KimodoModule.h"
#include "KimodoPoseGenerator.h"
#include "KimodoPoseGeneratorEditor.h"
#include "KimodoSettings.h"
#include "AnimGenOfflineModule.h"
#include "AnimGenOfflineCharacterFavorite.h"
#include "AnimGenOfflineRegistry.h"
#include "AnimGenOfflineStyle.h"
#include "Dialog/SCustomDialog.h"
#include "HAL/PlatformProcess.h"
#include "ISettingsModule.h"
#include "Styling/CoreStyle.h"
#include "ToolMenus.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AnimGenOfflineTestFixtures.h"
#endif

#define LOCTEXT_NAMESPACE "Kimodo"

DEFINE_LOG_CATEGORY(LogKimodo);

namespace
{
	// One hyperlink row of the About dialog, opening Url in the default browser.
	TSharedRef<SWidget> MakeAboutKimodoLinkRow(const FText& Label, const TCHAR* Url)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SHyperlink)
				.Text(Label)
				.ToolTipText(FText::FromString(Url))
				.OnNavigate_Lambda([UrlString = FString(Url)]()
					{
						FPlatformProcess::LaunchURL(*UrlString, nullptr, nullptr);
					})
			];
	}

	void ShowAboutKimodoDialog()
	{
		const TSharedRef<SCustomDialog> AboutDialog = SNew(SCustomDialog)
			.Title(LOCTEXT("AboutKimodoTitle", "About Kimodo"))
			.Content()
			[
				SNew(SBox)
				.MaxDesiredWidth(560.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 0.0f, 0.0f, 10.0f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("AboutKimodoSummary",
							"Kimodo is a motion diffusion model created by NVIDIA. "
							"This Unreal Engine plugin which integrates Kimodo is developed by Epic Games, Inc."))
						.AutoWrapText(true)
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 0.0f, 0.0f, 10.0f)
					[
						// Required attribution under the Meta Llama 3 Community License: Kimodo encodes
						// its text prompts with a Meta Llama 3 based text encoder.
						SNew(STextBlock)
						.Text(LOCTEXT("AboutKimodoBuiltWithLlama", "Built with Meta Llama 3"))
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 0.0f, 0.0f, 10.0f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("AboutKimodoDownloadNote",
							"The Kimodo model weights and the Meta Llama 3 text encoder are downloaded from "
							"Hugging Face on first use and are not redistributed with this plugin."))
						.AutoWrapText(true)
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 0.0f, 0.0f, 4.0f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("AboutKimodoLinksHeader", "Licenses and Attributions"))
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 2.0f)
					[
						MakeAboutKimodoLinkRow(
							LOCTEXT("AboutKimodoProjectPageLink", "Kimodo project page (NVIDIA Research)"),
							TEXT("https://research.nvidia.com/labs/sil/projects/kimodo/"))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 2.0f)
					[
						MakeAboutKimodoLinkRow(
							LOCTEXT("AboutKimodoGithubLink", "Kimodo source code on GitHub (Apache License 2.0)"),
							TEXT("https://github.com/nv-tlabs/kimodo"))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 2.0f)
					[
						MakeAboutKimodoLinkRow(
							LOCTEXT("AboutKimodoModelLicenseLink", "Kimodo model weights (NVIDIA Open Model License)"),
							TEXT("https://www.nvidia.com/en-us/agreements/enterprise-software/nvidia-open-model-license/"))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 2.0f)
					[
						// The NVIDIA Open Model License requires use of the model to be consistent with these terms.
						MakeAboutKimodoLinkRow(
							LOCTEXT("AboutKimodoTrustworthyAILink", "NVIDIA Trustworthy AI terms"),
							TEXT("https://www.nvidia.com/en-us/agreements/trustworthy-ai/terms/"))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 2.0f)
					[
						MakeAboutKimodoLinkRow(
							LOCTEXT("AboutKimodoLlamaLicenseLink", "Meta Llama 3 (Meta Llama 3 Community License)"),
							TEXT("https://llama.meta.com/llama3/license/"))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 2.0f)
					[
						MakeAboutKimodoLinkRow(
							LOCTEXT("AboutKimodoLlm2VecLink", "LLM2Vec text encoder adapters by McGill NLP (MIT License)"),
							TEXT("https://github.com/McGill-NLP/llm2vec"))
					]
				]
			]
			.Buttons({
				SCustomDialog::FButton(LOCTEXT("AboutKimodoClose", "Close"), FSimpleDelegate(), SCustomDialog::EButtonRole::Confirm)
			});

		AboutDialog->ShowModal();
	}
}

void FKimodoModule::StartupModule()
{
#if WITH_DEV_AUTOMATION_TESTS
	FAutomationTestFramework::Get().GetOnLeavingTestSection(TEXT("Kimodo.Slow")).AddRaw(
		this, &FKimodoModule::HandleGenerationTestsComplete);
#endif
	// Register our pose generator editor factory with the AnimGenOffline registry.
	UE::AnimGenOffline::FAnimGenOfflineModule& AnimGenOfflineModule =
		FModuleManager::LoadModuleChecked<UE::AnimGenOffline::FAnimGenOfflineModule>("AnimGenOffline");

	AnimGenOfflineModule.GetRegistry().RegisterPoseGenerator(
		UKimodoPoseGenerator::StaticClass(),
		[](UObject* Outer)
			{
				return UKimodoPoseGeneratorEditor::MakeInstance(Outer);
			}
	);

	const UKimodoPoseGenerator* Generator = GetDefault<UKimodoPoseGenerator>();
	FAnimGenOfflineCharacterFavorite Favorite;
	Favorite.FavoriteId = FName("Kimodo.SOMA");
	Favorite.Name = TEXT("SOMA");
	Favorite.Settings.PoseGeneratorClass = FSoftClassPath(UKimodoPoseGenerator::StaticClass());
	Favorite.Settings.SkeletalMeshPath = Generator->GetGenerationSkeletalMeshPath();
	Favorite.Settings.ControlRigAssetPath = Generator->GetControlRigAssetPath();
	Favorite.Settings.bCreateSpline = true;
	Favorite.Settings.bAddTransformTrack = true;
	Favorite.Settings.bSetupLayeredControlRig = true;
	AnimGenOfflineModule.GetRegistry().RegisterDefaultCharacterFavorite(Favorite, Generator->GetGenerationSkeletalMeshPath());

	// Add Tools menu entries once UToolMenus is ready. Member function so
	// UnRegisterStartupCallback(this) can clean up on hot-reload.
	UToolMenus::RegisterStartupCallback(
		FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FKimodoModule::RegisterToolsMenuEntries));
}

void FKimodoModule::ShutdownModule()
{
#if WITH_DEV_AUTOMATION_TESTS
	FAutomationTestFramework::Get().GetOnLeavingTestSection(TEXT("Kimodo.Slow")).RemoveAll(this);
#endif
	// Skip during engine exit: UClass memory may be freed and the registry dies with
	// AnimGenOffline anyway. Hot-reload (not exiting) still falls through.
	if (IsEngineExitRequested())
	{
		return;
	}

	// Tear down Tools menu registrations owned by this module so hot-reload does not
	// duplicate the section.
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);

	// Unregister our pose generator editor factory.
	if (FModuleManager::Get().IsModuleLoaded("AnimGenOffline"))
	{
		UE::AnimGenOffline::FAnimGenOfflineModule& AnimGenOfflineModule =
			FModuleManager::GetModuleChecked<UE::AnimGenOffline::FAnimGenOfflineModule>("AnimGenOffline");

		AnimGenOfflineModule.GetRegistry().UnregisterPoseGenerator(UKimodoPoseGenerator::StaticClass());
		AnimGenOfflineModule.GetRegistry().UnregisterDefaultCharacterFavorite(FName("Kimodo.SOMA"));
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void FKimodoModule::HandleGenerationTestsComplete(const FString& Section)
{
	UE::AnimGenOffline::Tests::ReleaseTestMemory(true);
}
#endif

void FKimodoModule::RegisterToolsMenuEntries()
{
	// Owner-scope so every entry we add here is tagged with `this`. UnregisterOwner(this)
	// in ShutdownModule then removes only Kimodo's entries.
	FToolMenuOwnerScoped OwnerScoped(this);

	// ExtendMenu and AddSubMenu find or create their menu, but the singleton itself is only there
	// once UToolMenus has initialized, which hot-reload ordering can beat.
	UToolMenus* ToolMenus = UToolMenus::Get();
	if (ToolMenus == nullptr)
	{
		return;
	}

	UToolMenu* ToolsMenu = ToolMenus->ExtendMenu("LevelEditor.MainMenu.Tools");
	if (ToolsMenu == nullptr)
	{
		return;
	}

	// The submenu goes into the Animation section shared with AnimGenOffline, so the animation
	// generation entries group together. The label is set unconditionally because whichever module
	// registers first creates the section, and FindOrAddSection keeps an existing empty label.
	FToolMenuSection& AnimationSection = ToolsMenu->FindOrAddSection("Animation");
	AnimationSection.Label = LOCTEXT("AnimationSectionLabel", "Animation");

	UToolMenu* KimodoMenu = ToolsMenu->AddSubMenu(
		this,
		"Animation",
		"Kimodo",
		LOCTEXT("KimodoSubMenu", "Kimodo"),
		LOCTEXT("KimodoSubMenuTooltip", "Kimodo settings, model management, cache management, and information."));
	if (KimodoMenu == nullptr)
	{
		return;
	}

	// Reuse the AnimGenOffline helpers window icon, so the submenu is recognizable as part of the family.
	if (FToolMenuEntry* SubMenuEntry = AnimationSection.FindEntry("Kimodo"))
	{
		SubMenuEntry->Icon = FSlateIcon(UE::AnimGenOffline::FAnimGenOfflineStyle::Get().GetStyleSetName(),
			"AnimGenOffline.ToolsMenuIcon");
	}

	FToolMenuSection& Section = KimodoMenu->FindOrAddSection("Kimodo");

	Section.AddMenuEntry(
		"KimodoOpenSettings",
		LOCTEXT("KimodoOpenSettings", "Open Kimodo Settings"),
		LOCTEXT("KimodoOpenSettingsTooltip",
			"Open Editor Preferences scrolled to the Kimodo plugin section, where the Hugging Face token, model and text encoder placement, and idle unload are configured."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Settings"),
		FUIAction(FExecuteAction::CreateLambda([]()
			{
				if (ISettingsModule* SettingsModule = FModuleManager::LoadModulePtr<ISettingsModule>("Settings"))
				{
					SettingsModule->ShowViewer(TEXT("Editor"), TEXT("Plugins"), TEXT("Kimodo"));
				}
			})));

	Section.AddMenuEntry(
		"KimodoUnloadModel",
		LOCTEXT("KimodoUnloadModel", "Unload Kimodo Model"),
		LOCTEXT("KimodoUnloadModelTooltip",
			"Shut down the inference worker process, freeing all VRAM and RAM held by the cached Kimodo model. The next Generate relaunches the worker and reloads the model. Safe to press when no model is loaded."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
		FUIAction(FExecuteAction::CreateLambda([]()
			{
				// The model lives in the out-of-process inference worker, so terminating that
				// process releases everything at once.
				UE::AnimGenOffline::FAnimGenOfflineModule::ShutdownWorkerProcess();
			})));

	// The label carries the size so the entry says what it would reclaim. Menus rebuild each time
	// they are opened, so a dynamic entry keeps the figure current after a load or a clear.
	Section.AddDynamicEntry("KimodoClearTextEncoderCache",
		FNewToolMenuSectionDelegate::CreateLambda([](FToolMenuSection& DynamicSection)
			{
				const uint64 CacheBytes = UKimodoSettings::GetTextEncoderCacheSizeBytes();
				const FText Label = CacheBytes > 0
					? FText::Format(LOCTEXT("KimodoClearTextEncoderCache",
						"Clear Kimodo Text Encoder Cache ({0})"), UKimodoSettings::GetTextEncoderCacheSizeText(CacheBytes))
					: LOCTEXT("KimodoClearTextEncoderCacheEmpty",
						"Clear Kimodo Text Encoder Cache (empty)");

				DynamicSection.AddMenuEntry(
					"KimodoClearTextEncoderCache",
					Label,
					LOCTEXT("KimodoClearTextEncoderCacheTooltip",
						"Delete the cached quantized Llama 3 text encoder. Reading it back makes a cold load about three times faster by skipping the quantization pass and the adapter merge, so clearing it costs the next Generate one rebuild. Unloads the model first, since the worker may hold the files open."),
					FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
					FUIAction(
						FExecuteAction::CreateLambda([]()
							{
								UKimodoSettings::ClearTextEncoderCache();
							}),
						FCanExecuteAction::CreateLambda([CacheBytes]()
							{
								return CacheBytes > 0;
							})));
			}));

	Section.AddMenuEntry(
		"KimodoAbout",
		LOCTEXT("KimodoAbout", "About Kimodo"),
		LOCTEXT("KimodoAboutTooltip",
			"Show information about the Kimodo motion diffusion model, including its licenses and attributions."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Info"),
		FUIAction(FExecuteAction::CreateLambda([]()
			{
				ShowAboutKimodoDialog();
			})));
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FKimodoModule, Kimodo)
