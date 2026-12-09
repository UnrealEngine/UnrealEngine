// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SGlobalInputInfoSection.h"

#include "HAL/InputThread.h"
#include "IInputDebugSession.h"
#include "PlayerInputDebuggerMessages.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SGlobalInputInfoSection"

// ── Stack row widget ──────────────────────────────────────────────────────────

namespace
{

class SGlobalInputStackRow : public SMultiColumnTableRow<TSharedPtr<FInputDebugStackRow>>
{
public:
	SLATE_BEGIN_ARGS(SGlobalInputStackRow) {}
		SLATE_ARGUMENT(TSharedPtr<FInputDebugStackRow>, Item)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView)
	{
		Item = InArgs._Item;
		SMultiColumnTableRow<TSharedPtr<FInputDebugStackRow>>::Construct(
			FSuperRowType::FArguments().Padding(FMargin(2.f, 1.f)),
			InOwnerTableView
		);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		check(Item.IsValid());

		static const FLinearColor BlockingColor(1.0f, 0.6f, 0.1f);

		if (ColumnName == TEXT("StackPriority"))
		{
			return SNew(STextBlock)
				.Text(FText::AsNumber(Item->Priority))
				.Font(FAppStyle::GetFontStyle("NormalFont"))
				.ColorAndOpacity(Item->bIsBlockingComponent ? BlockingColor : FLinearColor::White);
		}

		if (ColumnName == TEXT("StackComponent"))
		{
			return SNew(STextBlock)
				.Text(FText::FromString(Item->ComponentName))
				.Font(FAppStyle::GetFontStyle("NormalFont"))
				.ColorAndOpacity(Item->bIsBlockingComponent ? BlockingColor : FLinearColor::White);
		}

		if (ColumnName == TEXT("StackOwner"))
		{
			return SNew(STextBlock)
				.Text(FText::FromString(Item->OwnerName))
				.Font(FAppStyle::GetFontStyle("NormalFont"))
				.ColorAndOpacity(Item->bIsBlockingComponent ? BlockingColor : FLinearColor(0.6f, 0.6f, 0.6f));
		}

		return SNew(STextBlock).Text(FText::GetEmpty());
	}

private:
	TSharedPtr<FInputDebugStackRow> Item;
};

} // anonymous namespace

// ── Construct ─────────────────────────────────────────────────────────────────

void SGlobalInputInfoSection::Construct(const FArguments& InArgs)
{
	SetCanTick(false);

	// Helper: one label + live-text value row for the config section. The value
	// lambdas read the session's latest global snapshot.
	auto MakeConfigRow = [this](const FText& Label, const FString FPlayerInputDebuggerGlobalSnapshot::* Field) -> TSharedRef<SWidget>
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Label)
				.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
				.MinDesiredWidth(160.f)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(TAttribute<FText>::CreateSP(this, &SGlobalInputInfoSection::GetSnapshotText, Field))
			];
	};

	// ── Input Configuration body ──────────────────────────────────────────────
	TSharedRef<SVerticalBox> ConfigBody = SNew(SVerticalBox)

		// Player Controller sub-header
		+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 6.f, 4.f, 4.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("PCSubHeader", "Player Controller"))
			.Font(FAppStyle::GetFontStyle("NormalFontBold"))
			.ColorAndOpacity(FLinearColor(0.9f, 0.8f, 0.3f))
		]

		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeConfigRow(LOCTEXT("InputModeLabel", "Input Mode:"), &FPlayerInputDebuggerGlobalSnapshot::InputModeText)
		]

		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeConfigRow(LOCTEXT("EnhancedInputModeLabel", "Enhanced Input Mode:"), &FPlayerInputDebuggerGlobalSnapshot::EnhancedInputModeText)
		]

		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeConfigRow(LOCTEXT("MouseLockLabel", "Mouse Lock Mode:"), &FPlayerInputDebuggerGlobalSnapshot::MouseLockModeText)
		]

		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeConfigRow(LOCTEXT("MouseCaptureLabel", "Mouse Capture Mode:"), &FPlayerInputDebuggerGlobalSnapshot::MouseCaptureModeText)
		]

		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("MousePosLabel", "Mouse Position:"))
				.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
				.MinDesiredWidth(160.f)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text_Lambda([this]() -> FText
				{
					if (!Session.IsValid())
					{
						return LOCTEXT("ConfigNA", "—");
					}
					const FPlayerInputDebuggerGlobalSnapshot& Snapshot = Session->GetGlobalInfo();
					if (!Snapshot.bMousePositionValid)
					{
						return LOCTEXT("MouseOffScreen", "(off-screen)");
					}
					return FText::FromString(FString::Printf(TEXT("%.0f, %.0f"), Snapshot.MousePosition.X, Snapshot.MousePosition.Y));
				})
			]
		]

		// UI sub-header
		+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 8.f, 4.f, 4.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("UISubHeader", "UI"))
			.Font(FAppStyle::GetFontStyle("NormalFontBold"))
			.ColorAndOpacity(FLinearColor(0.9f, 0.8f, 0.3f))
		]

		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeConfigRow(LOCTEXT("CommonInputTypeLabel", "Input Type:"), &FPlayerInputDebuggerGlobalSnapshot::CommonInputTypeText)
		]

		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeConfigRow(LOCTEXT("GamepadNameLabel", "Gamepad Name:"), &FPlayerInputDebuggerGlobalSnapshot::GamepadName)
		]

		+ SVerticalBox::Slot().AutoHeight()
		[
			MakeConfigRow(LOCTEXT("UIInputModeLabel", "Common UI Input Mode:"), &FPlayerInputDebuggerGlobalSnapshot::CommonUIInputModeText)
		]

		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
		[
			MakeConfigRow(LOCTEXT("UIInputConfigLabel", "Active Input Config:"), &FPlayerInputDebuggerGlobalSnapshot::ActiveInputConfigText)
		];

	// ── Input Component Stack body ────────────────────────────────────────────
	TSharedRef<SBox> StackBody = SNew(SBox)
		.MaxDesiredHeight(300.f)
		[
			SAssignNew(StackListView, SListView<TSharedPtr<FInputDebugStackRow>>)
			.ListItemsSource(&StackRows)
			.OnGenerateRow(this, &SGlobalInputInfoSection::OnGenerateStackRow)
			.HeaderRow(
				SNew(SHeaderRow)
				+ SHeaderRow::Column("StackPriority")
				.DefaultLabel(LOCTEXT("ColStackPriority", "Priority"))
				.ManualWidth(70.f)

				+ SHeaderRow::Column("StackComponent")
				.DefaultLabel(LOCTEXT("ColStackComponent", "Input Component"))
				.ManualWidth(260.f)

				+ SHeaderRow::Column("StackOwner")
				.DefaultLabel(LOCTEXT("ColStackOwner", "Owner"))
				.ManualWidth(260.f)
			)
			.SelectionMode(ESelectionMode::None)
		];

	// ── Root layout ───────────────────────────────────────────────────────────
	ChildSlot
	[
		SNew(SExpandableArea)
		.AreaTitle(LOCTEXT("SectionTitle", "Input Overview"))
		.InitiallyCollapsed(false)
		.BodyContent()
		[
			SNew(SVerticalBox)

			// Focused widget row
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(4.f, 4.f, 4.f, 4.f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("FocusedWidgetLabel", "Focused widget:"))
					.ColorAndOpacity(FLinearColor(0.5f, 0.5f, 0.5f))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text_Lambda([this]() -> FText
					{
						if (!Session.IsValid())
						{
							return FText::GetEmpty();
						}
						const FString& Focused = Session->GetGlobalInfo().FocusedWidgetType;
						return Focused.IsEmpty() ? LOCTEXT("FocusNone", "(none)") : FText::FromString(Focused);
					})
				]
			]

			// Input thread toggle: checkbox reflects the live FInputThread::IsRunning()
			// state and drives FInputThread::SetUseInputThread() on toggle. The two can
			// diverge (e.g. a process that can't host the thread), so we display the
			// actual running state rather than the requested intent.
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(4.f, 0.f, 4.f, 4.f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("InputThreadLabel", "Input thread running:"))
					.ColorAndOpacity(FLinearColor(0.5f, 0.5f, 0.5f))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SCheckBox)
					.ToolTipText(LOCTEXT("InputThreadTooltip", "Toggle the dedicated input thread (input.UseInputThread). The checked state reflects whether the input thread is currently running."))
					.IsChecked_Lambda([]() -> ECheckBoxState
					{
						return FInputThread::IsRunning() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([](ECheckBoxState NewState)
					{
						FInputThread::SetUseInputThread(NewState == ECheckBoxState::Checked);
					})
				]
			]

			// Input Configuration
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SExpandableArea)
				.AreaTitle(LOCTEXT("InputConfigTitle", "Input Configuration"))
				.InitiallyCollapsed(true)
				.BodyContent()
				[
					ConfigBody
				]
			]

			// Input Component Stack
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SExpandableArea)
				.AreaTitle(LOCTEXT("InputStackTitle", "Input Component Stack"))
				.InitiallyCollapsed(true)
				.BodyContent()
				[
					StackBody
				]
			]
		]
	];
}

SGlobalInputInfoSection::~SGlobalInputInfoSection()
{
	SetSession(nullptr);
}

void SGlobalInputInfoSection::SetSession(TSharedPtr<IInputDebugSession> InSession)
{
	if (Session.IsValid())
	{
		Session->OnGlobalInfoChanged().Remove(GlobalInfoChangedHandle);
		GlobalInfoChangedHandle.Reset();
	}

	Session = InSession;

	if (Session.IsValid())
	{
		GlobalInfoChangedHandle = Session->OnGlobalInfoChanged().AddSP(this, &SGlobalInputInfoSection::OnGlobalInfoChanged);
	}

	OnGlobalInfoChanged();
}

void SGlobalInputInfoSection::OnGlobalInfoChanged()
{
	RebuildStackRows();
}

FText SGlobalInputInfoSection::GetSnapshotText(const FString FPlayerInputDebuggerGlobalSnapshot::* Field) const
{
	if (Session.IsValid())
	{
		const FString& Value = Session->GetGlobalInfo().*Field;
		if (!Value.IsEmpty())
		{
			return FText::FromString(Value);
		}
	}
	return LOCTEXT("ConfigNA", "—");
}

void SGlobalInputInfoSection::RebuildStackRows()
{
	StackRows.Empty();

	if (Session.IsValid())
	{
		for (const FInputDebugStackRow& Row : Session->GetGlobalInfo().InputComponentStack)
		{
			StackRows.Add(MakeShared<FInputDebugStackRow>(Row));
		}
	}

	if (StackListView.IsValid())
	{
		StackListView->RequestListRefresh();
	}
}

TSharedRef<ITableRow> SGlobalInputInfoSection::OnGenerateStackRow(TSharedPtr<FInputDebugStackRow> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SGlobalInputStackRow, OwnerTable)
		.Item(Item);
}

#undef LOCTEXT_NAMESPACE
