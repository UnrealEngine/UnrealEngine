// Copyright Epic Games, Inc. All Rights Reserved.
#include "MetaHumanManager.h"

#include "MetaHumanSDKSettings.h"

#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IMainFrameModule.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "ToolMenus.h"
#include "UI/MetaHumanStyleSet.h"

#define LOCTEXT_NAMESPACE "MetaHumanManager"

namespace UE::MetaHuman
{
/**
 * The main MetaHuman Manager window. For now this is just placeholder content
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
		SWindow::Construct(
			SWindow::FArguments()
			.Title(LOCTEXT("MetaHumanManagerTitle", "MetaHuman Manager"))
			.SupportsMinimize(true)
			.SupportsMaximize(true)
			.ClientSize(FVector2D(600, 750))
			[
				SNew(STextBlock)
				.Text(LOCTEXT("ComingSoon", "MetaHuman Manager coming soon."))
			]);
	}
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
						FSlateIcon(FMetaHumanStyleSet::Get().GetStyleSetName(), FMetaHumanStyleSet::MenuItemName),
						FUIAction(
							FExecuteAction::CreateLambda([]()
							{
								IMainFrameModule& MainFrameModule = FModuleManager::LoadModuleChecked<IMainFrameModule>(TEXT("MainFrame"));
								if (MainFrameModule.GetParentWindow().IsValid())
								{
									FSlateApplication::Get().AddWindowAsNativeChild(SNew(SMetaHumanManagerWindow), MainFrameModule.GetParentWindow().ToSharedRef());
								}
								else
								{
									FSlateApplication::Get().AddWindow(SNew(SMetaHumanManagerWindow));
								}
							})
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

public:
	void Initialize()
	{
		const UMetaHumanSDKSettings* Settings = GetDefault<UMetaHumanSDKSettings>();
		if (Settings->bShowMetaHumanManager)
		{
			// Register UI entrypoints
			InitializeStyle();
			RegisterMenuItems();
		}
	}

	void Shutdown()
	{
		// Clean up UI
		DestroyStyle();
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
} // namespace UE::MetaHuman

#undef LOCTEXT_NAMESPACE
