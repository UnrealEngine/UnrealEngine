// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorToolbox.h"
#include "Algo/Find.h"
#include "Algo/StableSort.h"
#include "DoodleEditorAnalytics.h"
#include "DoodleEditorCommands.h"
#include "DoodleEditorStyle.h"
#include "DoodleEditorToolboxContext.h"
#include "DoodleEditorToolboxNames.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandList.h"
#include "Modes/DoodleEditorContext.h"
#include "Modes/DoodleEditorMode.h"
#include "Modes/DoodleEditorModeRegistry.h"
#include "Share/DoodleEditorShareRequest.h"
#include "Share/DoodleEditorShareTarget.h"
#include "Share/DoodleEditorShareTargetRegistry.h"
#include "Templates/Greater.h"
#include "ToolMenus.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SDoodleEditorOverlay.h"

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
					if (InShareTarget->Share(FShareRequest(Context)))
					{
						Analytics::RecordShared(InShareTarget->GetMetadata().Name, Context->GetOverlayContextDescription());
					}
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

void FEditorToolbox::Initialize(TSharedRef<SEditorOverlay> InOwner)
{
	OwnerWeak = InOwner;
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
	ToolMenuContext.AppendCommandList(InCommandList);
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

void FEditorToolbox::PopulateToolbox(UToolMenu* InToolMenu) const
{
	if (!InToolMenu)
	{
		return;
	}

	PopulateModeSection(InToolMenu);

	if (const TSharedPtr<SEditorOverlay> Overlay = GetEditorOverlay())
	{
		if (const TSharedPtr<FMode> Mode = Overlay->GetActiveMode())
		{
			Mode->PopulateToolbox(InToolMenu);
		}
	}

	const FEditorCommands& Commands = FEditorCommands::Get();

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

void FEditorToolbox::PopulateModeSection(UToolMenu* InToolMenu) const
{
	const TSharedPtr<SEditorOverlay> Overlay = GetEditorOverlay();
	if (!Overlay.IsValid())
	{
		return;
	}

	const FModeRegistry* const ModeRegistry = FModeRegistry::GetPtr();
	if (!ModeRegistry)
	{
		return;
	}

	// For single mode support (i.e. default), do not show mode menu
	if (ModeRegistry->GetSupportedModeNames(*Overlay->GetOverlayContext()).Num() <= 1)
	{
		return;
	}

	FModeMetadata ActiveMetadata;
	if (const TSharedPtr<FMode> ActiveMode = Overlay->GetActiveMode())
	{
		ActiveMetadata = ModeRegistry->GetModeMetadata(ActiveMode->GetModeName()).Get(FModeMetadata());
	}

	FToolMenuSection& ModeSection = InToolMenu->FindOrAddSection(ModeSectionName, LOCTEXT("ModeSection", "Mode"));
	FToolMenuEntry& ModeEntry = ModeSection.AddEntry(FToolMenuEntry::InitComboButton("Modes"
		, FUIAction()
		, FNewToolMenuDelegate::CreateSP(this, &FEditorToolbox::PopulateModes)
		, ActiveMetadata.DisplayName
		, LOCTEXT("ModesToolTip", "Switches to another of the available modes")
		, ActiveMetadata.Icon));

	ModeEntry.StyleNameOverride = "CalloutToolbar";
}

void FEditorToolbox::PopulateModes(UToolMenu* InToolMenu) const
{
	if (!InToolMenu)
	{
		return;
	}

	const TSharedPtr<SEditorOverlay> Overlay = GetEditorOverlay();
	if (!Overlay.IsValid())
	{
		return;
	}

	const FModeRegistry* const ModeRegistry = FModeRegistry::GetPtr();
	if (!ModeRegistry)
	{
		return;
	}

	SEditorOverlay* const OverlayPtr = Overlay.Get();
	check(OverlayPtr);

	FToolMenuSection& Section = InToolMenu->FindOrAddSection("Modes", LOCTEXT("ModesSection", "Modes"));

	struct FModeMenuEntry
	{
		FName ModeName;
		FModeMetadata Metadata;
	};

	TArray<FModeMenuEntry> ModeMenuEntries;
	{
		const TArray<FName> ModeNames = ModeRegistry->GetSupportedModeNames(*Overlay->GetOverlayContext());
		ModeMenuEntries.Reserve(ModeNames.Num());

		for (const FName ModeName : ModeNames)
		{
			TOptional<FModeMetadata> Metadata = ModeRegistry->GetModeMetadata(ModeName);
			if (ensure(Metadata.IsSet()))
			{
				ModeMenuEntries.Add(
					{
						.ModeName = ModeName,
						.Metadata = *MoveTemp(Metadata) 
					});
			}
		}
	}

	Algo::StableSortBy(ModeMenuEntries,
		[](const FModeMenuEntry& InModeMenuEntry)
		{
			return InModeMenuEntry.Metadata.DisplayPriority;
		}
		, TGreater<int32>());

	for (const FModeMenuEntry& ModeMenuEntry : ModeMenuEntries)
	{
		const FName ModeName = ModeMenuEntry.ModeName;
		const FModeMetadata& Metadata = ModeMenuEntry.Metadata;

		Section.AddMenuEntry(ModeName
			, Metadata.DisplayName
			, Metadata.ToolTip
			, Metadata.Icon
			, FUIAction(
				FExecuteAction::CreateSPLambda(OverlayPtr,
					[OverlayPtr, ModeName]
					{
						OverlayPtr->ActivateMode(ModeName);
						OverlayPtr->RequestKeyboardFocus();
					})
				, FCanExecuteAction()
				, FIsActionChecked::CreateSPLambda(OverlayPtr,
					[OverlayPtr, ModeName]
					{
						return OverlayPtr->CastActiveMode(ModeName).IsValid();
				}))
			, EUserInterfaceActionType::RadioButton);
	}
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

} // UE::Doodle

#undef LOCTEXT_NAMESPACE
