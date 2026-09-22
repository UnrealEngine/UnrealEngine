// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorToolbox.h"
#include "Algo/Find.h"
#include "DoodleEditorCommands.h"
#include "DoodleEditorStyle.h"
#include "DoodleEditorToolboxContext.h"
#include "DoodleEditorToolboxNames.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandList.h"
#include "Misc/EnumerateRange.h"
#include "Share/DoodleEditorShareRequest.h"
#include "Share/DoodleEditorShareTarget.h"
#include "Share/DoodleEditorShareTargetRegistry.h"
#include "ToolMenus.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SDoodleEditorCanvas.h"

#define LOCTEXT_NAMESPACE "DoodleEditorToolbox"

namespace UE::Doodle
{
namespace Private
{
namespace
{

FUIAction CreateShareTargetAction(TSharedRef<IShareTarget> InShareTarget, TWeakObjectPtr<const UDoodleEditorToolboxContext> InContextWeak)
{
	return FUIAction(FExecuteAction::CreateLambda(
			[InShareTarget, InContextWeak]
			{
				if (const UDoodleEditorToolboxContext* const Context = InContextWeak.Get())
				{
					InShareTarget->Share(FShareRequest(Context));
				}
			})
		, FCanExecuteAction::CreateLambda(
			[InShareTarget, InContextWeak]
			{
				const UDoodleEditorToolboxContext* const Context = InContextWeak.Get();
				return Context && InShareTarget->IsCompatible(FShareRequest(Context));
			}));
}

} // Anonymous namespace
} // Private

void FEditorToolbox::Initialize(TSharedRef<SEditorCanvas> InOwner)
{
	OwnerWeak = InOwner;

	const FEditorCommands& Commands = FEditorCommands::Get();

	const FCategorySection BrushSizeSection = 
		{
			.Name = BrushSizesSectionName,
			.Info = Commands.BrushSizesCategory,
			.Commands = 
			{
				Commands.BrushSmall,
				Commands.BrushMedium,
				Commands.BrushLarge,
			}
		};

	Categories =
	{
		// Free Draw Tools
		{
			.ParentSectionName = ToolsSectionName,
			.CategoryName = FreeDrawToolsSectionName,
			.ToolSection = 
				{
					.Name = FreeDrawToolsSectionName,
					.Info = Commands.FreeDrawToolsCategory,
					.Commands =
					{
						Commands.ToolFreeDraw,
						Commands.ToolLasso,
					},
				},
			.OtherSections =
				{
					// Settings
					{
						.Name = FreeDrawSettingsSectionName,
						.Info = Commands.FreeDrawSettingsCategory,
						.Commands =
						{
							Commands.ToolStrokeOpacity,
							Commands.ToolFillOpacity,
						},
					},
					BrushSizeSection,
				},
			.CurrentToolIndex = 0,
		},
		// Line Draw Tools
		{
			.ParentSectionName = ToolsSectionName,
			.CategoryName = LineDrawToolsSectionName,
			.ToolSection = 
				{
					.Name = LineDrawToolsSectionName,
					.Info = Commands.LineDrawToolsCategory,
					.Commands =
					{
						Commands.ToolLine,
						Commands.ToolArrow,
					},
				},
			.OtherSections = 
				{
					// Settings
					{
						.Name = LineDrawSettingsSectionName,
						.Info = Commands.LineDrawSettingsCategory,
						.Commands =
						{
							Commands.ToolStrokeOpacity,
							Commands.ToolArrowBidirectional,
						},
					},
					BrushSizeSection,
				},
			.CurrentToolIndex = 0,
		},
		// Shape Draw Tools
		{
			.ParentSectionName = ToolsSectionName,
			.CategoryName = ShapeDrawToolsSectionName,
			.ToolSection = 
				{
					.Name = ShapeDrawToolsSectionName,
					.Info = Commands.ShapeDrawToolsCategory,
					.Commands =
					{
						Commands.ToolEllipse,
						Commands.ToolRectangle,
						Commands.ToolTriangle,
					},
				},
			.OtherSections =
				{
					// Settings
					{
						.Name = ShapeDrawSettingsSectionName,
						.Info = Commands.ShapeDrawSettingsCategory,
						.Commands =
						{
							Commands.ToolStrokeOpacity,
							Commands.ToolFillOpacity,
						},
					},
					BrushSizeSection,
				},
			.CurrentToolIndex = 0,
		},
	};
}

void FEditorToolbox::SetColorBar(TSharedRef<SWidget> InColorBar)
{
	ColorBar = InColorBar;
}

void FEditorToolbox::AddWidgetOverride(TSharedPtr<FUICommandInfo> InCommandInfo, TSharedRef<SWidget> InWidget)
{
	CommandWidgets.Add(InCommandInfo, InWidget);
}

TSharedRef<SWidget> FEditorToolbox::GenerateWidget(const TSharedRef<FUICommandList>& InCommandList) const
{
	UToolMenus* const ToolMenus = UToolMenus::Get();
	if (!ensure(ToolMenus))
	{
		return SNullWidget::NullWidget;
	}

	if (!ToolMenus->IsMenuRegistered(ToolboxName))
	{
		UToolMenu* const ToolboxToolbar = ToolMenus->RegisterMenu(ToolboxName, NAME_None, EMultiBoxType::SlimHorizontalToolBar);
		ToolboxToolbar->SetStyleSet(&FEditorStyle::Get());
		ToolboxToolbar->StyleName = "ToolboxStyle";

		ToolboxToolbar->AddDynamicSection("PopulateToolbox", FNewToolMenuDelegate::CreateStatic(
			[](UToolMenu* InToolMenu)
			{
				if (InToolMenu)
				{
					if (const UDoodleEditorToolboxContext* const ContextObject = InToolMenu->FindContext<UDoodleEditorToolboxContext>())
					{
						if (TSharedPtr<const FEditorToolbox> Toolbox = ContextObject->GetToolbox())
						{
							Toolbox->PopulateToolbox(InToolMenu);
						}
					}
				}
			}));
	}

	UDoodleEditorToolboxContext* const ContextObject = NewObject<UDoodleEditorToolboxContext>();
	ContextObject->Initialize(SharedThis(this), InCommandList);

	FToolMenuContext ToolMenuContext;
	ToolMenuContext.AppendCommandList(ContextObject->GetCommandList());
	ToolMenuContext.AddObject(ContextObject);

	return SNew(SBorder)
		.BorderImage(FEditorStyle::Get().GetBrush("ToolboxBorder"))
		.Padding(1)
		.VAlign(VAlign_Center)
		.HAlign(HAlign_Center)
		[
			ToolMenus->GenerateWidget(ToolboxName, ToolMenuContext)
		];
}

void FEditorToolbox::UpdateToolboxLatestTools(const TSharedRef<FUICommandList>& InCommandList)
{
	for (FCategory& Category : Categories)
	{
		for (TConstEnumerateRef<TSharedPtr<FUICommandInfo>> Command : EnumerateRange(Category.ToolSection.Commands))
		{
			if (Command->IsValid() && InCommandList->GetCheckState(Command->ToSharedRef()) == ECheckBoxState::Checked)
			{
				Category.CurrentToolIndex = Command.GetIndex();
			}
		}
	}
}

void FEditorToolbox::PopulateToolbox(UToolMenu* InToolMenu) const
{
	if (!InToolMenu)
	{
		return;
	}

	const FEditorCommands& Commands = FEditorCommands::Get();

	FToolMenuSection& ToolsSection = InToolMenu->FindOrAddSection(ToolsSectionName, LOCTEXT("ToolsSection", "Tools"));
	ToolsSection.AddEntry(FToolMenuEntry::InitToolBarButton(Commands.ToolSelect));

	for (TConstEnumerateRef<FCategory> Category : EnumerateRange(Categories))
	{
		PopulateCategory(InToolMenu, *Category, Category.GetIndex());
	}

	FToolMenuSection& StyleSection = InToolMenu->FindOrAddSection(StyleSectionName, LOCTEXT("BrushColorSection", "Brush Color"));
	if (ColorBar.IsValid())
	{
		StyleSection.AddEntry(FToolMenuEntry::InitWidget(TEXT("Colors")
			, ColorBar.ToSharedRef()
			, LOCTEXT("ColorThemesLabel", "Colors")
			, /*NoIndent*/true
			, /*Searchable*/true
			, /*NoPadding*/false
			, LOCTEXT("ColorsTooltip", "Lists the available colors")));
	}
	StyleSection.AddEntry(FToolMenuEntry::InitToolBarButton(Commands.Reset));

	FToolMenuSection& MiscSection = InToolMenu->FindOrAddSection(MiscSectionName, LOCTEXT("MiscSection", "Misc"));

	MapShareTargetActions(InToolMenu);
	FToolMenuEntry& ShareEntry = MiscSection.AddEntry(FToolMenuEntry::InitComboButton(Commands.Share->GetCommandName()
		, FUIAction()
		, FNewToolMenuDelegate::CreateSP(this, &FEditorToolbox::PopulateShareTargets)
		, Commands.Share->GetLabel()
		, Commands.Share->GetDescription()
		, Commands.Share->GetIcon()));
	ShareEntry.StyleNameOverride = "CalloutToolbar";

	FToolMenuSection& ExitSection = InToolMenu->FindOrAddSection(ExitSectionName, LOCTEXT("ExitSection", "Exit"));
	ExitSection.AddEntry(FToolMenuEntry::InitToolBarButton(Commands.Exit));
}

void FEditorToolbox::PopulateSection(UToolMenu* InToolMenu, const FCategorySection& InSection) const
{
	if (!InToolMenu || InSection.Name.IsNone() || !InSection.Info.IsValid())
	{
		return;
	}

	FToolMenuSection& Section = InToolMenu->FindOrAddSection(InSection.Name, InSection.Info->GetLabel());
	for (const TSharedPtr<FUICommandInfo>& Command : InSection.Commands)
	{
		if (const TSharedRef<SWidget>* OverrideWidget = CommandWidgets.Find(Command))
		{
			FToolMenuEntry& Entry = Section.AddEntry(FToolMenuEntry::InitWidget(Command->GetCommandName()
				, *OverrideWidget
				, Command->GetLabel()
				, /*bNoIndent*/false
				, /*bSearchable*/true
				, /*NoPadding*/false
				, Command->GetDescription()));

			Entry.Icon = Command->GetIcon();
		}
		else
		{
			Section.AddMenuEntry(Command);
		}
	}
}

void FEditorToolbox::PopulateCategory(UToolMenu* InToolMenu, const FCategory& InCategory, int32 InCategoryIndex) const
{
	if (!InToolMenu || InCategory.CategoryName.IsNone())
	{
		return;
	}

	FToolUIAction Action;

	Action.ExecuteAction = FToolMenuExecuteAction::CreateSPLambda(this,
		[this, InCategoryIndex](const FToolMenuContext& InContext)
		{
			if (const TSharedPtr<FUICommandInfo> Command = GetCurrentTool(InCategoryIndex))
			{
				if (const FUIAction* const Action = InContext.GetActionForCommand(Command))
				{
					Action->Execute();
				}
			}
		});

	Action.GetActionCheckState = FToolMenuGetActionCheckState::CreateSPLambda(this,
		[this, InCategoryIndex](const FToolMenuContext& InContext)->ECheckBoxState
		{
			if (const TSharedPtr<FUICommandInfo> Command = GetCurrentTool(InCategoryIndex))
			{
				if (const FUIAction* const Action = InContext.GetActionForCommand(Command))
				{
					return Action->GetCheckState();
				}
			}
			return ECheckBoxState::Unchecked;
		});

	FToolMenuEntry& Entry = InToolMenu->FindOrAddSection(InCategory.ParentSectionName)
		.AddEntry(FToolMenuEntry::InitComboButton(InCategory.CategoryName
		, FToolUIActionChoice(Action)
		, FNewToolMenuDelegate::CreateSPLambda(this,
			[this, InCategoryIndex](UToolMenu* InSubMenu)
			{
				const FCategory* const Category = GetCategory(InCategoryIndex);
				if (InSubMenu && Category)
				{
					PopulateSection(InSubMenu, Category->ToolSection);
					for (const FCategorySection& Section : Category->OtherSections)
					{
						PopulateSection(InSubMenu, Section);
					}
				}
			})
		, TAttribute<FText>::CreateSP(this, &FEditorToolbox::GetCurrentToolLabel, InCategoryIndex)
		, TAttribute<FText>::CreateSP(this, &FEditorToolbox::GetCurrentToolDescription, InCategoryIndex)
		, TAttribute<FSlateIcon>::CreateSP(this, &FEditorToolbox::GetCurrentToolIcon, InCategoryIndex)
		, /*bSimpleComboBox*/false));

	Entry.UserInterfaceActionType = EUserInterfaceActionType::ToggleButton;
}

void FEditorToolbox::MapShareTargetActions(UToolMenu* InToolMenu) const
{
	if (!InToolMenu)
	{
		return;
	}

	const UDoodleEditorToolboxContext* const Context = InToolMenu->FindContext<UDoodleEditorToolboxContext>();
	if (!Context)
	{
		return;
	}

	const TSharedPtr<FUICommandList> CommandList = Context->GetCommandList();
	if (!CommandList)
	{
		return;
	}

	FShareTargetRegistry* const ShareTargetRegistry = FShareTargetRegistry::TryGet();
	if (!ShareTargetRegistry)
	{
		return;
	}

	const FShareRequest Request(Context);
	for (const TSharedRef<IShareTarget>& ShareTarget : ShareTargetRegistry->GetShareTargets())
	{
		const FShareTargetMetadata Metadata = ShareTarget->GetMetadata();
		if (Metadata.CommandInfo.IsValid())
		{
			CommandList->MapAction(Metadata.CommandInfo, Private::CreateShareTargetAction(ShareTarget, Context));
		}
	}
}

void FEditorToolbox::PopulateShareTargets(UToolMenu* InToolMenu) const
{
	if (!InToolMenu)
	{
		return;
	}

	const UDoodleEditorToolboxContext* const Context = InToolMenu->FindContext<UDoodleEditorToolboxContext>();
	if (!Context)
	{
		return;
	}

	FShareTargetRegistry* const ShareTargetRegistry = FShareTargetRegistry::TryGet();
	if (!ShareTargetRegistry)
	{
		return;
	}

	struct FSectionInfo
	{
		EShareTargetCategory Category;
		FName Name;
		FText DisplayName;
	};
	const FSectionInfo SectionInfos[] =
		{
			{
				.Category    = EShareTargetCategory::General,
				.Name        = "General",
				.DisplayName = LOCTEXT("GeneralSectionName", "General"),
			},
			{
				.Category    = EShareTargetCategory::Apps,
				.Name        = "Apps",
				.DisplayName = LOCTEXT("AppsSectionName", "Apps"),
			}
		};

	for (const FSectionInfo& SectionInfo : SectionInfos)
	{
		InToolMenu->FindOrAddSection(SectionInfo.Name, SectionInfo.DisplayName);
	}

	auto ToAttribute =
		[]<typename T>(const TOptional<T>& In)->TAttribute<T>
		{
			if (In.IsSet())
			{
				return *In;
			}
			return TAttribute<T>();
		};

	const FShareRequest Request(Context);

	for (const TSharedRef<IShareTarget>& ShareTarget : ShareTargetRegistry->GetShareTargets())
	{
		if (!ShareTarget->IsCompatible(Request))
		{
			continue;
		}

		const FShareTargetMetadata Metadata = ShareTarget->GetMetadata();

		const FSectionInfo* const SectionInfo = Algo::FindBy(SectionInfos, Metadata.Category, &FSectionInfo::Category);
		if (!ensure(SectionInfo))
		{
			continue;
		}

		TOptional<FText> InputText;
		if (Metadata.CommandInfo.IsValid())
		{
			InputText = Metadata.CommandInfo->GetInputText();
		}

		FToolMenuSection& Section = InToolMenu->FindOrAddSection(SectionInfo->Name);
		Section.AddEntry(FToolMenuEntry::InitMenuEntry(Metadata.Name
			, ToAttribute(Metadata.DisplayName)
			, ToAttribute(Metadata.ToolTip)
			, ToAttribute(Metadata.Icon)
			, Private::CreateShareTargetAction(ShareTarget, Context)
			, EUserInterfaceActionType::Button
			, NAME_None
			, InputText));
	}
}

const FEditorToolbox::FCategory* FEditorToolbox::GetCategory(int32 InCategoryIndex) const
{
	if (Categories.IsValidIndex(InCategoryIndex))
	{
		return &Categories[InCategoryIndex];
	}
	return nullptr;
}

TSharedPtr<FUICommandInfo> FEditorToolbox::GetCurrentTool(int32 InCategoryIndex) const
{
	const FCategory* const Category = GetCategory(InCategoryIndex);
	if (Category && Category->ToolSection.Commands.IsValidIndex(Category->CurrentToolIndex))
	{
		return Category->ToolSection.Commands[Category->CurrentToolIndex];
	}
	return nullptr;
}

FText FEditorToolbox::GetCurrentToolLabel(int32 InCategoryIndex) const
{
	const TSharedPtr<FUICommandInfo> Command = GetCurrentTool(InCategoryIndex);
	return Command.IsValid() ? Command->GetLabel() : FText();
}

FText FEditorToolbox::GetCurrentToolDescription(int32 InCategoryIndex) const
{
	const TSharedPtr<FUICommandInfo> Command = GetCurrentTool(InCategoryIndex);
	return Command.IsValid() ? Command->GetDescription() : FText();
}

FSlateIcon FEditorToolbox::GetCurrentToolIcon(int32 InCategoryIndex) const
{
	const TSharedPtr<FUICommandInfo> Command = GetCurrentTool(InCategoryIndex);
	return Command.IsValid() ? Command->GetIcon() : FSlateIcon();
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE
