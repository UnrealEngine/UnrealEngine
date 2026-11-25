// Copyright Epic Games, Inc. All Rights Reserved.

#include "SProxyTool.h"

#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/ByteSwap.h"
#include "Misc/DateTime.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#include <type_traits>

#define LOCTEXT_NAMESPACE "IaxProxyTool"

namespace UE::IoStore::ProxyTool
{

namespace Colors
{
static const FLinearColor Background = FLinearColor::FromSRGBColor(FColor(21, 21, 21));
static const FLinearColor Panel = FLinearColor::FromSRGBColor(FColor(28, 28, 28));
static const FLinearColor Header = FLinearColor::FromSRGBColor(FColor(36, 36, 36));
static const FLinearColor Selected = FLinearColor::FromSRGBColor(FColor(20, 60, 90));
static const FLinearColor Text = FLinearColor::FromSRGBColor(FColor(220, 220, 220));
static const FLinearColor Dim = FLinearColor::FromSRGBColor(FColor(120, 120, 120));
static const FLinearColor Pending = FLinearColor::FromSRGBColor(FColor(240, 160, 30));
static const FLinearColor Good = FLinearColor::FromSRGBColor(FColor(70, 200, 100));
static const FLinearColor Bad = FLinearColor::FromSRGBColor(FColor(235, 80, 70));
static const FLinearColor Active = FLinearColor::FromSRGBColor(FColor(255, 190, 60));
static const FLinearColor Tag = FLinearColor::FromSRGBColor(FColor(110, 80, 20));
static const FLinearColor BlockTag = FLinearColor::FromSRGBColor(FColor(120, 30, 30));
} // namespace Colors

static const FName ColumnId("Id");
static const FName ColumnSource("Source");
static const FName ColumnDestination("Destination");
static const FName ColumnState("State");
static const FName ColumnEffects("Effects");
static const FName ColumnDownload("Download");
static const FName ColumnUpload("Upload");
static const FName ColumnAge("Age");

static constexpr double RefreshIntervalSeconds = 0.25;
static constexpr int32 MaxLogItems = 500;

static constexpr float ResetColumnWidth = 32.0f;
static const FLinearColor InheritedRowColor(1.0f, 1.0f, 1.0f, 0.5f);
static constexpr float EffectColumnWidth = 150.0f;
static constexpr float SettingsColumnWidth = 390.0f;
static constexpr float DirectionColumnWidth = 95.0f;

////////////////////////////////////////////////////////////////////////////////
static const FSlateBrush* GetWhiteBrush()
{
	return FCoreStyle::Get().GetBrush("WhiteBrush");
}

////////////////////////////////////////////////////////////////////////////////
static FSlateFontInfo GetMonoFont()
{
	return FCoreStyle::GetDefaultFontStyle("Mono", 9);
}

////////////////////////////////////////////////////////////////////////////////
static TSharedRef<SWidget> MakeDot(TAttribute<FSlateColor> Color, TAttribute<EVisibility> Visibility = EVisibility::Visible)
{
	return SNew(SBox)
		.WidthOverride(8.0f)
		.HeightOverride(8.0f)
		.Visibility(Visibility)
		[
			SNew(SBorder)
			.BorderImage(GetWhiteBrush())
			.BorderBackgroundColor(Color)
		];
}

////////////////////////////////////////////////////////////////////////////////
/** Draws an orange frame around Content while IsChanged returns true. */
static TSharedRef<SWidget> MakeChangeMarker(TFunction<bool()> IsChanged, TSharedRef<SWidget> Content)
{
	return SNew(SBorder)
		.BorderImage(GetWhiteBrush())
		.Padding(1.0f)
		.BorderBackgroundColor_Lambda([IsChanged] ()
		{
			return FSlateColor(IsChanged() ? Colors::Pending : FLinearColor::Transparent);
		})
		[
			SNew(SBorder)
			.BorderImage(GetWhiteBrush())
			.BorderBackgroundColor(Colors::Panel)
			.Padding(2.0f)
			[
				Content
			]
		];
}

////////////////////////////////////////////////////////////////////////////////
static TSharedRef<SWidget> MakeTag(const FText& Label, const FLinearColor& Color, TAttribute<EVisibility> Visibility)
{
	return SNew(SBorder)
		.BorderImage(GetWhiteBrush())
		.BorderBackgroundColor(Color)
		.Padding(FMargin(4.0f, 0.0f))
		.VAlign(VAlign_Center)
		.Visibility(Visibility)
		[
			SNew(STextBlock)
			.Text(Label)
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
			.ColorAndOpacity(Colors::Text)
		];
}

////////////////////////////////////////////////////////////////////////////////
static FText GetStateText(Proxy::EProxyConnectionState State)
{
	switch (State)
	{
	case Proxy::EProxyConnectionState::Connecting:
		return LOCTEXT("StateConnecting", "connecting");

	case Proxy::EProxyConnectionState::Open:
		return LOCTEXT("StateOpen", "open");

	case Proxy::EProxyConnectionState::Closing:
		return LOCTEXT("StateClosing", "closing");
	}

	return FText::GetEmpty();
}

////////////////////////////////////////////////////////////////////////////////
static const TCHAR* GetEffectName(Proxy::EProxyEffect Effect)
{
	switch (Effect)
	{
	case Proxy::EProxyEffect::Lag:
		return TEXT("lag");

	case Proxy::EProxyEffect::Stall:
		return TEXT("stall");

	case Proxy::EProxyEffect::Bandwidth:
		return TEXT("bw");

	case Proxy::EProxyEffect::Corruption:
		return TEXT("corrupt");

	case Proxy::EProxyEffect::Block:
		return TEXT("block");

	default:
		return TEXT("");
	}
}

////////////////////////////////////////////////////////////////////////////////
/** Connections table row. */
class SConnectionRow : public SMultiColumnTableRow<TSharedPtr<SProxyTool::FConnectionItem>>
{
public:
	SLATE_BEGIN_ARGS(SConnectionRow)
	{
	}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable, TSharedPtr<SProxyTool::FConnectionItem> InItem)
	{
		Item = InItem;
		SMultiColumnTableRow<TSharedPtr<SProxyTool::FConnectionItem>>::Construct(FSuperRowType::FArguments(), InOwnerTable);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		const Proxy::FProxyConnectionInfo& Info = Item->Info;
		FString Text;
		FLinearColor Color = Colors::Text;

		if (ColumnName == ColumnId)
		{
			Text = FString::Printf(TEXT("%04d"), Info.Id);
		}
		else if (ColumnName == ColumnSource)
		{
			Text = FString::Printf(TEXT("%s:%u"), *FormatIp(Info.SourceIp), Info.SourcePort);
		}
		else if (ColumnName == ColumnDestination)
		{
			Text = (Info.DestinationIp != 0) ? FString::Printf(TEXT("%s:%u"), *FormatIp(Info.DestinationIp), Info.DestinationPort) : FString();
		}
		else if (ColumnName == ColumnState)
		{
			Text = GetStateText(Info.State).ToString();
			Color = (Info.State == Proxy::EProxyConnectionState::Open) ? Colors::Good : Colors::Dim;
		}
		else if (ColumnName == ColumnEffects)
		{
			return MakeEffectsCell();
		}
		else if (ColumnName == ColumnDownload)
		{
			Text = FormatBytes(Info.DownloadBytes);
		}
		else if (ColumnName == ColumnUpload)
		{
			Text = FormatBytes(Info.UploadBytes);
		}
		else if (ColumnName == ColumnAge)
		{
			Text = FString::Printf(TEXT("%.0f s"), FMath::Max(Item->SnapshotTimeSeconds - Info.OpenTimeSeconds, 0.0));
		}

		const bool bRightAlign = (ColumnName == ColumnDownload || ColumnName == ColumnUpload || ColumnName == ColumnAge);
		return SNew(SBox)
			.Padding(FMargin(4.0f, 1.0f))
			.HAlign(bRightAlign ? HAlign_Right : HAlign_Left)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Text))
				.Font(GetMonoFont())
				.ColorAndOpacity(Color)
			];
	}

private:
	/** Lists the effects in force. The ones acting right now are highlighted, a stall with its time left. */
	TSharedRef<SWidget> MakeEffectsCell() const
	{
		const Proxy::FProxyConnectionInfo& Info = Item->Info;
		TSharedRef<SHorizontalBox> EffectsBox = SNew(SHorizontalBox);

		bool bFirst = true;
		for (Proxy::EProxyEffect Effect : Proxy::AllProxyEffects)
		{
			if (!EnumHasAnyFlags(Info.EffectsInForce, Effect))
			{
				continue;
			}

			const bool bActive = EnumHasAnyFlags(Info.ActiveEffects, Effect);
			FString Text = FString::Printf(TEXT("%s%s"), bFirst ? TEXT("") : TEXT(", "), GetEffectName(Effect));
			if (bActive && Effect == Proxy::EProxyEffect::Stall && Info.StallRemainingMs > 0)
			{
				Text += FString::Printf(TEXT(" (%u ms left)"), Info.StallRemainingMs);
			}
			bFirst = false;

			const FLinearColor Color = !bActive ? Colors::Text : (Effect == Proxy::EProxyEffect::Block) ? Colors::Bad : Colors::Active;
			EffectsBox->AddSlot()
				.AutoWidth()
				[
					SNew(STextBlock)
					.Text(FText::FromString(Text))
					.Font(GetMonoFont())
					.ColorAndOpacity(Color)
				];
		}

		return SNew(SBox)
			.Padding(FMargin(4.0f, 1.0f))
			[
				EffectsBox
			];
	}

	TSharedPtr<SProxyTool::FConnectionItem> Item;
};

////////////////////////////////////////////////////////////////////////////////
void SProxyTool::Construct(const FArguments& InArgs, TSharedRef<FProxyToolModel> InModel)
{
	Model = InModel;

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(GetWhiteBrush())
		.BorderBackgroundColor(Colors::Background)
		.Padding(0.0f)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeHeader()
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SNew(SSplitter)
				.Orientation(Orient_Vertical)

				+ SSplitter::Slot()
				.Value(0.45f)
				[
					SNew(SSplitter)
					.Orientation(Orient_Horizontal)

					+ SSplitter::Slot()
					.Value(0.27f)
					[
						MakeTargetsPanel()
					]

					+ SSplitter::Slot()
					.Value(0.73f)
					[
						MakeFunctionsPanel()
					]
				]

				+ SSplitter::Slot()
				.Value(0.37f)
				[
					MakeConnectionsPanel()
				]

				+ SSplitter::Slot()
				.Value(0.18f)
				[
					MakeLogPanel()
				]
			]
		]
	];

	RefreshFromModel();
	TargetList->SetSelection(TargetItems[0]);
}

////////////////////////////////////////////////////////////////////////////////
TSharedRef<SWidget> SProxyTool::MakeHeader()
{
	const TSharedRef<FProxyToolModel> ModelRef = Model.ToSharedRef();

	return SNew(SBorder)
		.BorderImage(GetWhiteBrush())
		.BorderBackgroundColor(Colors::Header)
		.Padding(FMargin(10.0f, 6.0f))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 6.0f, 0.0f)
			[
				MakeDot(TAttribute<FSlateColor>::CreateLambda([ModelRef] ()
				{
					return FSlateColor(ModelRef->IsRunning() ? Colors::Good : Colors::Bad);
				}))
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 16.0f, 0.0f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				.Text_Lambda([ModelRef] ()
				{
					return FText::FromString(ModelRef->GetStatusText());
				})
				.ColorAndOpacity_Lambda([ModelRef] ()
				{
					return FSlateColor(ModelRef->HasStatusProblem() ? Colors::Bad : Colors::Text);
				})
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text_Lambda([ModelRef] ()
				{
					const Proxy::FProxySnapshot& Snapshot = ModelRef->GetSnapshot();
					return FText::FromString(FString::Printf(
						TEXT("Open %d   Total %d   Download %s   Upload %s"),
						Snapshot.Connections.Num(),
						Snapshot.TotalConnections,
						*FormatBytes(Snapshot.DownloadBytes),
						*FormatBytes(Snapshot.UploadBytes)));
				})
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(8.0f, 0.0f)
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("AllowLanTip", "Listen on every network adapter so other devices on the LAN can connect. Otherwise only this PC can."))
				.IsChecked_Lambda([ModelRef] ()
				{
					return ModelRef->IsLanAllowed() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this] (ECheckBoxState NewState)
				{
					OnLanToggled(NewState == ECheckBoxState::Checked);
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("AllowLan", "Allow LAN clients"))
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(8.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("Port", "Port"))
				.ColorAndOpacity(Colors::Dim)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(70.0f)
				[
					SNew(SNumericEntryBox<int32>)
					.ToolTipText(LOCTEXT("PortTip", "Changing the port restarts the proxy, which closes the open connections"))
					.AllowSpin(false)
					.MinValue(1)
					.MaxValue(MAX_uint16)
					.Value_Lambda([ModelRef] ()
					{
						return TOptional<int32>(ModelRef->GetPort());
					})
					.OnValueCommitted_Lambda([this] (int32 NewValue, ETextCommit::Type)
					{
						OnPortCommitted(static_cast<uint16>(FMath::Clamp(NewValue, 1, static_cast<int32>(MAX_uint16))));
					})
				]
			]

		];
}

////////////////////////////////////////////////////////////////////////////////
TSharedRef<SWidget> SProxyTool::MakeTargetsPanel()
{
	return SNew(SBorder)
		.BorderImage(GetWhiteBrush())
		.BorderBackgroundColor(Colors::Panel)
		.Padding(0.0f)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(8.0f, 6.0f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("Targets", "Targets"))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SAssignNew(TargetList, SListView<TSharedPtr<FTargetItem>>)
				.ListItemsSource(&TargetItems)
				.SelectionMode(ESelectionMode::Single)
				.OnGenerateRow(this, &SProxyTool::OnGenerateTargetRow)
				.OnIsSelectableOrNavigable_Lambda([] (TSharedPtr<FTargetItem> Item)
				{
					return Item.IsValid() && !Item->IsHeader();
				})
				.OnSelectionChanged_Lambda([this] (TSharedPtr<FTargetItem> Item, ESelectInfo::Type)
				{
					if (Item.IsValid() && !Item->IsHeader())
					{
						SelectedTarget = Item->Target;
					}
				})
			]
		];
}

////////////////////////////////////////////////////////////////////////////////
TSharedRef<ITableRow> SProxyTool::OnGenerateTargetRow(TSharedPtr<FTargetItem> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	if (Item->IsHeader())
	{
		return SNew(STableRow<TSharedPtr<FTargetItem>>, OwnerTable)
			.Padding(FMargin(8.0f, 8.0f, 8.0f, 2.0f))
			.ShowSelection(false)
			[
				SNew(STextBlock)
				.Text(Item->HeaderText)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
				.ColorAndOpacity(Colors::Dim)
			];
	}

	const Proxy::FProxyTarget Target = Item->Target;
	const TSharedRef<FProxyToolModel> ModelRef = Model.ToSharedRef();

	auto MakeEffectTag = [ModelRef, Target] (const FText& Label, auto Member, const FLinearColor& Color)
	{
		return MakeTag(Label, Color, TAttribute<EVisibility>::CreateLambda([ModelRef, Target, Member] ()
		{
			return ((ModelRef->GetPendingRule(Target).*Member).State == Proxy::EProxyOverride::On) ? EVisibility::Visible : EVisibility::Collapsed;
		}));
	};

	TSharedRef<SHorizontalBox> Tags = SNew(SHorizontalBox);
	Tags->AddSlot().AutoWidth().Padding(2.0f, 0.0f)[MakeEffectTag(LOCTEXT("TagBlock", "block"), &Proxy::FProxyRule::Block, Colors::BlockTag)];
	Tags->AddSlot().AutoWidth().Padding(2.0f, 0.0f)[MakeEffectTag(LOCTEXT("TagLag", "lag"), &Proxy::FProxyRule::Lag, Colors::Tag)];
	Tags->AddSlot().AutoWidth().Padding(2.0f, 0.0f)[MakeEffectTag(LOCTEXT("TagStall", "stall"), &Proxy::FProxyRule::Stall, Colors::Tag)];
	Tags->AddSlot().AutoWidth().Padding(2.0f, 0.0f)[MakeEffectTag(LOCTEXT("TagBandwidth", "bw"), &Proxy::FProxyRule::Bandwidth, Colors::Tag)];
	Tags->AddSlot().AutoWidth().Padding(2.0f, 0.0f)[MakeEffectTag(LOCTEXT("TagCorruption", "corrupt"), &Proxy::FProxyRule::Corruption, Colors::Tag)];

	auto GetOpenCount = [this, Target] ()
	{
		if (Target.Kind == Proxy::EProxyTargetKind::AllTraffic)
		{
			return Model->GetSnapshot().Connections.Num();
		}

		const Proxy::FProxyTargetInfo* Info = FindTargetInfo(Target);
		return Info ? Info->OpenConnections : 0;
	};

	/** IP targets are indented to show they sit under All traffic and inherit from it. */
	const float IndentWidth = (Target.Kind == Proxy::EProxyTargetKind::AllTraffic) ? 0.0f : 16.0f;

	return SNew(STableRow<TSharedPtr<FTargetItem>>, OwnerTable)
		.Padding(FMargin(8.0f + IndentWidth, 3.0f, 8.0f, 3.0f))
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(FormatTarget(Target)))
				.ColorAndOpacity_Lambda([GetOpenCount, Target] ()
				{
					const bool bDim = (Target.Kind != Proxy::EProxyTargetKind::AllTraffic) && GetOpenCount() == 0;
					return FSlateColor(bDim ? Colors::Dim : Colors::Text);
				})
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(6.0f, 0.0f, 0.0f, 0.0f)
			[
				Tags
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(6.0f, 0.0f, 0.0f, 0.0f)
			[
				MakeDot(Colors::Pending, TAttribute<EVisibility>::CreateLambda([ModelRef, Target] ()
				{
					return ModelRef->HasPendingEdits(Target) ? EVisibility::Visible : EVisibility::Collapsed;
				}))
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.ColorAndOpacity(Colors::Dim)
				.Text_Lambda([this, Target, GetOpenCount] ()
				{
					const int32 OpenCount = GetOpenCount();
					const Proxy::FProxyTargetInfo* Info = FindTargetInfo(Target);
					if (OpenCount > 0 || Target.Kind == Proxy::EProxyTargetKind::AllTraffic || !Info)
					{
						return FText::Format(LOCTEXT("OpenCount", "{0} open"), OpenCount);
					}

					const double AgeSeconds = Model->GetSnapshot().TimeSeconds - Info->LastSeenSeconds;
					return (AgeSeconds < 120.0)
						? FText::Format(LOCTEXT("SeenSeconds", "seen {0} s ago"), static_cast<int32>(AgeSeconds))
						: FText::Format(LOCTEXT("SeenMinutes", "seen {0} min ago"), static_cast<int32>(AgeSeconds / 60.0));
				})
			]
		];
}

////////////////////////////////////////////////////////////////////////////////
bool SProxyTool::IsAllTrafficSelected() const
{
	return SelectedTarget.Kind == Proxy::EProxyTargetKind::AllTraffic;
}

////////////////////////////////////////////////////////////////////////////////
template <typename EffectType>
bool SProxyTool::IsOverridden(TEffectMember<EffectType> Member) const
{
	return IsAllTrafficSelected() || (Model->GetPendingRule(SelectedTarget).*Member).State != Proxy::EProxyOverride::Inherit;
}

////////////////////////////////////////////////////////////////////////////////
template <typename EffectType>
const Proxy::TProxyOverride<EffectType>& SProxyTool::GetShownEffect(TEffectMember<EffectType> Member) const
{
	if (IsOverridden(Member))
	{
		return Model->GetPendingRule(SelectedTarget).*Member;
	}

	return Model->GetPendingRule(Proxy::FProxyTarget::AllTraffic()).*Member;
}

////////////////////////////////////////////////////////////////////////////////
template <typename EffectType>
const Proxy::TProxyOverride<EffectType>& SProxyTool::GetAppliedShownEffect(TEffectMember<EffectType> Member) const
{
	const Proxy::TProxyOverride<EffectType>& Own = Model->GetAppliedRule(SelectedTarget).*Member;
	if (IsAllTrafficSelected() || Own.State != Proxy::EProxyOverride::Inherit)
	{
		return Own;
	}

	return Model->GetAppliedRule(Proxy::FProxyTarget::AllTraffic()).*Member;
}

////////////////////////////////////////////////////////////////////////////////
template <typename EffectType>
Proxy::TProxyOverride<EffectType>& SProxyTool::EditEffect(TEffectMember<EffectType> Member)
{
	/** Copied before EditPendingRule, which can add a rule and move the others. */
	const Proxy::TProxyOverride<EffectType> Base = GetShownEffect(Member);

	Proxy::TProxyOverride<EffectType>& Own = Model->EditPendingRule(SelectedTarget).*Member;
	if (Own.State == Proxy::EProxyOverride::Inherit)
	{
		/** Start from what the row showed, so the edit is the only difference. */
		Own.State = (Base.State == Proxy::EProxyOverride::On) ? Proxy::EProxyOverride::On : Proxy::EProxyOverride::Off;
		Own.Value = Base.Value;
	}

	return Own;
}

////////////////////////////////////////////////////////////////////////////////
template <typename EffectType>
void SProxyTool::ResetEffect(TEffectMember<EffectType> Member)
{
	Model->EditPendingRule(SelectedTarget).*Member = Proxy::TProxyOverride<EffectType>();
}

////////////////////////////////////////////////////////////////////////////////
template <typename EffectType>
FText SProxyTool::GetEffectNote(TEffectMember<EffectType> Member) const
{
	if (IsAllTrafficSelected())
	{
		return FText::GetEmpty();
	}

	const Proxy::TProxyOverride<EffectType>& Own = Model->GetPendingRule(SelectedTarget).*Member;
	const Proxy::TProxyOverride<EffectType>& Base = Model->GetPendingRule(Proxy::FProxyTarget::AllTraffic()).*Member;
	if (Own.State == Proxy::EProxyOverride::Off && Base.State == Proxy::EProxyOverride::On)
	{
		return LOCTEXT("OffHere", "off here, on in All traffic");
	}

	return FText::GetEmpty();
}

////////////////////////////////////////////////////////////////////////////////
FText SProxyTool::GetStallDescription() const
{
	const Proxy::TProxyOverride<Proxy::FStallEffect>& Stall = GetShownEffect(&Proxy::FProxyRule::Stall);
	if (Stall.State != Proxy::EProxyOverride::On)
	{
		return FText::GetEmpty();
	}

	const float Percent = Stall.Value.PercentOfTime;
	if (Percent >= 100.0f)
	{
		return LOCTEXT("StallAlways", "held until the rule changes");
	}

	if (Percent <= 0.0f)
	{
		return LOCTEXT("StallNever", "never stalls");
	}

	const double PeriodSeconds = (Stall.Value.DurationMs / 1000.0) / (Percent / 100.0);
	return FText::FromString(FString::Printf(TEXT("a %u ms stall about every %.1f s"), Stall.Value.DurationMs, PeriodSeconds));
}

////////////////////////////////////////////////////////////////////////////////
template <typename EffectType, typename FieldType>
TSharedRef<SWidget> SProxyTool::MakeNumberField(TEffectMember<EffectType> Member, FieldType EffectType::* Field, const FText& Label, FieldType MinValue, FieldType MaxValue)
{
	TSharedPtr<SWidget> NumberBox;
	TSharedRef<SWidget> Row = SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			MakeChangeMarker(
				[this, Member, Field] ()
				{
					return GetShownEffect(Member).Value.*Field != GetAppliedShownEffect(Member).Value.*Field;
				},
				SNew(SBox)
				.WidthOverride(64.0f)
				[
					SAssignNew(NumberBox, SNumericEntryBox<FieldType>)
					.AllowSpin(false)
					.MinValue(MinValue)
					.MaxValue(MaxValue)
					.Value_Lambda([this, Member, Field] ()
					{
						return TOptional<FieldType>(GetShownEffect(Member).Value.*Field);
					})
					.OnValueCommitted_Lambda([this, Member, Field, MinValue, MaxValue] (FieldType NewValue, ETextCommit::Type)
					{
						/** Leaving the box commits too, and must not turn an inherited row into an override. */
						const FieldType ClampedValue = FMath::Clamp(NewValue, MinValue, MaxValue);
						if (ClampedValue != GetShownEffect(Member).Value.*Field)
						{
							EditEffect(Member).Value.*Field = ClampedValue;
						}
					})
				])
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(4.0f, 0.0f, 12.0f, 0.0f)
		[
			SNew(STextBlock)
			.Text(Label)
			.ColorAndOpacity(Colors::Dim)
		];

	NumberFields.Add(NumberBox);
	return Row;
}

////////////////////////////////////////////////////////////////////////////////
template <typename EffectType>
TSharedRef<SWidget> SProxyTool::MakeDirectionCheckBox(TEffectMember<EffectType> Member, bool EffectType::* Field, const FText& Label)
{
	return SNew(SBox)
		.WidthOverride(DirectionColumnWidth)
		.VAlign(VAlign_Center)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				MakeChangeMarker(
					[this, Member, Field] ()
					{
						return GetShownEffect(Member).Value.*Field != GetAppliedShownEffect(Member).Value.*Field;
					},
					SNew(SCheckBox)
					.IsEnabled_Lambda([this, Member] ()
					{
						return GetShownEffect(Member).State == Proxy::EProxyOverride::On;
					})
					.IsChecked_Lambda([this, Member, Field] ()
					{
						return (GetShownEffect(Member).Value.*Field) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([this, Member, Field] (ECheckBoxState NewState)
					{
						EditEffect(Member).Value.*Field = (NewState == ECheckBoxState::Checked);
					})
					[
						SNew(STextBlock)
						.Text(Label)
					])
			]
		];
}

////////////////////////////////////////////////////////////////////////////////
TSharedRef<SWidget> SProxyTool::MakeBlockModeField()
{
	auto GetModeText = [] (Proxy::EProxyBlockMode Mode)
	{
		return (Mode == Proxy::EProxyBlockMode::BlackHole)
			? LOCTEXT("BlackHole", "Black hole (client times out)")
			: LOCTEXT("Refuse", "Refuse (client fails at once)");
	};

	auto SetMode = [this] (Proxy::EProxyBlockMode Mode)
	{
		if (GetShownEffect(&Proxy::FProxyRule::Block).Value.Mode != Mode)
		{
			EditEffect(&Proxy::FProxyRule::Block).Value.Mode = Mode;
		}
	};

	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			MakeChangeMarker(
				[this] ()
				{
					return GetShownEffect(&Proxy::FProxyRule::Block).Value != GetAppliedShownEffect(&Proxy::FProxyRule::Block).Value;
				},
				SNew(SComboButton)
				.ButtonContent()
				[
					SNew(STextBlock)
					.Text_Lambda([this, GetModeText] ()
					{
						return GetModeText(GetShownEffect(&Proxy::FProxyRule::Block).Value.Mode);
					})
				]
				.OnGetMenuContent_Lambda([GetModeText, SetMode] ()
				{
					FMenuBuilder MenuBuilder(true, nullptr);
					for (Proxy::EProxyBlockMode Mode : { Proxy::EProxyBlockMode::BlackHole, Proxy::EProxyBlockMode::Refuse })
					{
						MenuBuilder.AddMenuEntry(GetModeText(Mode), FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([SetMode, Mode] ()
						{
							SetMode(Mode);
						})));
					}
					return MenuBuilder.MakeWidget();
				}))
		];
}

////////////////////////////////////////////////////////////////////////////////
template <typename EffectType>
TSharedRef<SWidget> SProxyTool::MakeEffectRow(TEffectMember<EffectType> Member, const FText& Name, TSharedRef<SWidget> Settings)
{
	TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(ResetColumnWidth)
			.HAlign(HAlign_Left)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					MakeDot(Colors::Pending, TAttribute<EVisibility>::CreateLambda([this, Member] ()
					{
						const bool bOwnChanged = (Model->GetPendingRule(SelectedTarget).*Member) != (Model->GetAppliedRule(SelectedTarget).*Member);
						const bool bShownChanged = GetShownEffect(Member) != GetAppliedShownEffect(Member);
						return (bOwnChanged || bShownChanged) ? EVisibility::Visible : EVisibility::Hidden;
					}))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SBox)
					.WidthOverride(18.0f)
					.HeightOverride(18.0f)
					[
						SNew(SButton)
						.ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
						.ContentPadding(0.0f)
						.ToolTipText(LOCTEXT("ResetTip", "Inherit this effect from All traffic again. This target's values for it are discarded."))
						.Visibility_Lambda([this, Member] ()
						{
							return (IsAllTrafficSelected() || !IsOverridden(Member)) ? EVisibility::Hidden : EVisibility::Visible;
						})
						.OnClicked_Lambda([this, Member] ()
						{
							ResetEffect(Member);
							return FReply::Handled();
						})
						[
							SNew(SImage)
							.Image(FCoreStyle::Get().GetBrush("Icons.Refresh"))
							.ColorAndOpacity(FSlateColor::UseForeground())
						]
					]
				]
			]
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(EffectColumnWidth)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					MakeChangeMarker(
						[this, Member] ()
						{
							const bool bPendingOn = GetShownEffect(Member).State == Proxy::EProxyOverride::On;
							const bool bAppliedOn = GetAppliedShownEffect(Member).State == Proxy::EProxyOverride::On;
							return bPendingOn != bAppliedOn;
						},
						SNew(SCheckBox)
						.IsChecked_Lambda([this, Member] ()
						{
							return (GetShownEffect(Member).State == Proxy::EProxyOverride::On) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
						})
						.OnCheckStateChanged_Lambda([this, Member] (ECheckBoxState NewState)
						{
							EditEffect(Member).State = (NewState == ECheckBoxState::Checked) ? Proxy::EProxyOverride::On : Proxy::EProxyOverride::Off;
						})
						[
							SNew(STextBlock)
							.Text(Name)
						])
				]
			]
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(SettingsColumnWidth)
			.IsEnabled_Lambda([this, Member] ()
			{
				return GetShownEffect(Member).State == Proxy::EProxyOverride::On;
			})
			[
				Settings
			]
		];

	if constexpr (std::is_same_v<EffectType, Proxy::FBlockEffect>)
	{
		Row->AddSlot()
			.AutoWidth()
			[
				SNew(SSpacer)
				.Size(FVector2D(DirectionColumnWidth * 2.0f, 1.0f))
			];
	}
	else
	{
		Row->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				MakeDirectionCheckBox(Member, &EffectType::bDownload, LOCTEXT("Download", "Download"))
			];

		Row->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				MakeDirectionCheckBox(Member, &EffectType::bUpload, LOCTEXT("Upload", "Upload"))
			];
	}

	Row->AddSlot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		.Padding(6.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SBox)
			[
				SNew(STextBlock)
				.ColorAndOpacity(Colors::Dim)
				.Text_Lambda([this, Member] ()
				{
					if constexpr (std::is_same_v<EffectType, Proxy::FStallEffect>)
					{
						const FText Note = GetEffectNote(Member);
						return Note.IsEmpty() ? GetStallDescription() : Note;
					}
					else
					{
						return GetEffectNote(Member);
					}
				})
			]
		];

	/** An inherited row is drawn dimmed. It stays editable: any edit turns it into an override. */
	return SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("NoBorder"))
		.Padding(FMargin(0.0f, 3.0f))
		.ColorAndOpacity_Lambda([this, Member] ()
		{
			return IsOverridden(Member) ? FLinearColor::White : InheritedRowColor;
		})
		[
			Row
		];
}

////////////////////////////////////////////////////////////////////////////////
TSharedRef<SWidget> SProxyTool::MakeFunctionsPanel()
{
	TSharedRef<SWidget> StallSettings = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			MakeNumberField(&Proxy::FProxyRule::Stall, &Proxy::FStallEffect::PercentOfTime, LOCTEXT("StallPercent", "% of time stalled"), 0.0f, 100.0f)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			MakeNumberField(&Proxy::FProxyRule::Stall, &Proxy::FStallEffect::DurationMs, LOCTEXT("StallDuration", "ms per stall"), 1u, 600000u)
		];

	return SNew(SBorder)
		.BorderImage(GetWhiteBrush())
		.BorderBackgroundColor(Colors::Panel)
		.Padding(FMargin(10.0f, 6.0f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 6.0f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
					.Text_Lambda([this] ()
					{
						return FText::Format(LOCTEXT("FunctionsFor", "Functions: {0}"), FText::FromString(FormatTarget(SelectedTarget)));
					})
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(STextBlock)
					.ColorAndOpacity(Colors::Dim)
					.Text_Lambda([this] ()
					{
						return IsAllTrafficSelected()
							? LOCTEXT("AllTrafficNote", "Applies to every connection. Other targets inherit it.")
							: LOCTEXT("TargetNote", "Dimmed effects inherit from All traffic. Editing one overrides it.");
					})
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeEffectRow(&Proxy::FProxyRule::Block, LOCTEXT("Block", "Block"), MakeBlockModeField())
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeEffectRow(&Proxy::FProxyRule::Lag, LOCTEXT("Lag", "Lag"),
					MakeNumberField(&Proxy::FProxyRule::Lag, &Proxy::FLagEffect::DelayMs, LOCTEXT("LagDelay", "ms delay"), 0u, 600000u))
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeEffectRow(&Proxy::FProxyRule::Stall, LOCTEXT("Stall", "Stall"), StallSettings)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeEffectRow(&Proxy::FProxyRule::Bandwidth, LOCTEXT("Bandwidth", "Bandwidth cap"),
					MakeNumberField(&Proxy::FProxyRule::Bandwidth, &Proxy::FBandwidthEffect::KiBPerSecond, LOCTEXT("BandwidthCap", "KiB/s cap"), 1u, 4u << 20))
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeEffectRow(&Proxy::FProxyRule::Corruption, LOCTEXT("Corruption", "Corruption"),
					MakeNumberField(&Proxy::FProxyRule::Corruption, &Proxy::FCorruptionEffect::PercentPerSecond, LOCTEXT("CorruptionChance", "% chance per second"), 0.0f, 100.0f))
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 8.0f, 0.0f, 0.0f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.Text(LOCTEXT("ClearRule", "Clear rule"))
					.ToolTipText(LOCTEXT("ClearRuleTip", "Removes every override on this target and applies that at once, after asking"))
					.OnClicked_Lambda([this] ()
					{
						ClearSelectedRule();
						return FReply::Handled();
					})
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(6.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SButton)
					.Text(LOCTEXT("CopyToAll", "Copy rule to All traffic"))
					.ToolTipText(LOCTEXT("CopyToAllTip", "Copies this target's overrides to All traffic"))
					.Visibility_Lambda([this] ()
					{
						return IsAllTrafficSelected() ? EVisibility::Collapsed : EVisibility::Visible;
					})
					.OnClicked_Lambda([this] ()
					{
						CopySelectedRuleToAllTraffic();
						return FReply::Handled();
					})
				]

				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.HAlign(HAlign_Right)
				.VAlign(VAlign_Center)
				.Padding(12.0f, 0.0f)
				[
					SNew(STextBlock)
					.ColorAndOpacity(Colors::Pending)
					.Text(LOCTEXT("PendingNote", "Edits change no traffic until they are applied"))
					.Visibility_Lambda([this] ()
					{
						return (Model->GetPendingChangeCount() > 0) ? EVisibility::Visible : EVisibility::Hidden;
					})
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.Text(LOCTEXT("Revert", "Revert"))
					.ToolTipText(LOCTEXT("RevertTip", "Drops the pending edits on every target and goes back to the applied rules"))
					.IsEnabled_Lambda([this] ()
					{
						return Model->GetPendingChangeCount() > 0 || IsEditingNumber();
					})
					.OnClicked_Lambda([this] ()
					{
						FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
						Model->Revert();
						return FReply::Handled();
					})
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(6.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SButton)
					.ToolTipText(LOCTEXT("ApplyTip", "Applies the pending edits on every target at once (Ctrl+Enter)"))
					.IsEnabled_Lambda([this] ()
					{
						return Model->GetPendingChangeCount() > 0 || IsEditingNumber();
					})
					.ButtonColorAndOpacity_Lambda([this] ()
					{
						return FSlateColor(Model->GetPendingChangeCount() > 0 ? Colors::Pending : FLinearColor::White);
					})
					.OnClicked_Lambda([this] ()
					{
						FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
						ApplyPendingEdits();
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text_Lambda([this] ()
						{
							const int32 ChangeCount = Model->GetPendingChangeCount();
							return (ChangeCount == 0)
								? LOCTEXT("Applied", "Applied")
								: FText::Format(LOCTEXT("ApplyCount", "Apply ({0} {0}|plural(one=change,other=changes))"), ChangeCount);
						})
					]
				]
			]
		];
}

////////////////////////////////////////////////////////////////////////////////
void SProxyTool::ClearSelectedRule()
{
	const FText TargetText = FText::FromString(FormatTarget(SelectedTarget));
	const FText Message = IsAllTrafficSelected()
		? LOCTEXT("ClearAllTrafficQuestion", "Turn off every All traffic effect and apply it now?\n\nIP targets keep their own overrides. Pending edits on other targets stay pending.")
		: FText::Format(LOCTEXT("ClearTargetQuestion", "Clear every override on {0} and apply it now?\n\nIt inherits All traffic again. Pending edits on other targets stay pending."), TargetText);

	if (ShowConfirmDialog(LOCTEXT("ClearRuleTitle", "Clear rule"), Message, LOCTEXT("ClearAndApply", "Clear and apply"), LOCTEXT("CancelClear", "Cancel")))
	{
		Model->ClearAndApply(SelectedTarget);
	}
}

////////////////////////////////////////////////////////////////////////////////
void SProxyTool::CopySelectedRuleToAllTraffic()
{
	const Proxy::FProxyRule Source = Model->GetPendingRule(SelectedTarget);
	Proxy::FProxyRule& Destination = Model->EditPendingRule(Proxy::FProxyTarget::AllTraffic());

	auto CopyEffect = [] (const auto& From, auto& To)
	{
		if (From.State != Proxy::EProxyOverride::Inherit)
		{
			To = From;
		}
	};

	CopyEffect(Source.Lag, Destination.Lag);
	CopyEffect(Source.Stall, Destination.Stall);
	CopyEffect(Source.Bandwidth, Destination.Bandwidth);
	CopyEffect(Source.Corruption, Destination.Corruption);
	CopyEffect(Source.Block, Destination.Block);
}

////////////////////////////////////////////////////////////////////////////////
bool SProxyTool::IsEditingNumber() const
{
	for (const TWeakPtr<SWidget>& WeakField : NumberFields)
	{
		if (TSharedPtr<SWidget> NumberField = WeakField.Pin(); NumberField.IsValid() && FSlateApplication::Get().HasFocusedDescendants(NumberField.ToSharedRef()))
		{
			return true;
		}
	}

	return false;
}

////////////////////////////////////////////////////////////////////////////////
void SProxyTool::ApplyPendingEdits()
{
	if (Model->GetPendingChangeCount() > 0)
	{
		Model->Apply();
	}
}

////////////////////////////////////////////////////////////////////////////////
void SProxyTool::OnPortCommitted(uint16 NewPort)
{
	/**
	 * Enter and the loss of focus both commit the port box, and opening the window moves focus.
	 * The question waits for the next frame so it is asked once, with the box no longer focused.
	 */
	if (NewPort == Model->GetPort())
	{
		PendingPortChange.Reset();
		return;
	}

	const bool bAlreadyScheduled = PendingPortChange.IsSet();
	PendingPortChange = NewPort;
	if (bAlreadyScheduled)
	{
		return;
	}

	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSPLambda(this, [this] (float)
	{
		if (!PendingPortChange.IsSet())
		{
			return false;
		}

		const uint16 PortToConfirm = *PendingPortChange;
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
		PendingPortChange.Reset();
		ConfirmPortChange(PortToConfirm);
		return false;
	}));
}

////////////////////////////////////////////////////////////////////////////////
void SProxyTool::ConfirmPortChange(uint16 NewPort)
{
	const FText NewPortText = FText::AsNumber(NewPort, &FNumberFormattingOptions::DefaultNoGrouping());
	const FText OldPortText = FText::AsNumber(Model->GetPort(), &FNumberFormattingOptions::DefaultNoGrouping());
	const bool bConfirmed = ConfirmRestart(
		LOCTEXT("RestartForPortTitle", "Change port"),
		FText::Format(LOCTEXT("RestartForPort", "Restart the proxy on port {0}?"), NewPortText),
		FText::Format(LOCTEXT("RestartOnPort", "Restart on port {0}"), NewPortText),
		FText::Format(LOCTEXT("KeepPort", "Keep port {0}"), OldPortText));

	if (!bConfirmed)
	{
		return;
	}

	Model->SetPort(NewPort);
}

////////////////////////////////////////////////////////////////////////////////
void SProxyTool::OnLanToggled(bool bAllowLan)
{
	const bool bConfirmed = ConfirmRestart(
		LOCTEXT("RestartForLanTitle", "Allow LAN clients"),
		bAllowLan
			? LOCTEXT("RestartForLanOn", "Restart the proxy listening on every network adapter?")
			: LOCTEXT("RestartForLanOff", "Restart the proxy listening on this PC only?"),
		LOCTEXT("RestartNow", "Restart"),
		LOCTEXT("CancelRestart", "Cancel"));

	if (bConfirmed)
	{
		Model->SetLanAllowed(bAllowLan);
	}
}

////////////////////////////////////////////////////////////////////////////////
bool SProxyTool::ConfirmRestart(const FText& Title, const FText& Question, const FText& ConfirmLabel, const FText& CancelLabel)
{
	const int32 OpenCount = Model->GetOpenConnectionCount();
	if (OpenCount == 0)
	{
		return true;
	}

	const FText Message = FText::Format(
		LOCTEXT("RestartMessage", "{0}\n\nThe {1} open {1}|plural(one=connection,other=connections) will be closed. Applied rules are kept."),
		Question,
		OpenCount);

	return ShowConfirmDialog(Title, Message, ConfirmLabel, CancelLabel);
}

////////////////////////////////////////////////////////////////////////////////
bool SProxyTool::ShowConfirmDialog(const FText& Title, const FText& Message, const FText& ConfirmLabel, const FText& CancelLabel)
{
	/** FMessageDialog cannot be used: its Windows dialog template is a resource this program does not link. */
	bool bConfirmed = false;
	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(Title)
		.SizingRule(ESizingRule::Autosized)
		.SupportsMaximize(false)
		.SupportsMinimize(false);
	const TWeakPtr<SWindow> WeakWindow = Window;

	auto MakeButton = [&bConfirmed, WeakWindow] (const FText& Label, bool bConfirm, const FLinearColor& Color)
	{
		return SNew(SButton)
			.Text(Label)
			.ButtonColorAndOpacity(Color)
			.OnClicked_Lambda([&bConfirmed, WeakWindow, bConfirm] ()
			{
				bConfirmed = bConfirm;
				if (TSharedPtr<SWindow> PinnedWindow = WeakWindow.Pin())
				{
					PinnedWindow->RequestDestroyWindow();
				}
				return FReply::Handled();
			});
	};

	Window->SetContent(
		SNew(SBorder)
		.BorderImage(GetWhiteBrush())
		.BorderBackgroundColor(Colors::Panel)
		.Padding(16.0f)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(Message)
				.WrapTextAt(420.0f)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Right)
			.Padding(0.0f, 16.0f, 0.0f, 0.0f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					MakeButton(ConfirmLabel, true, Colors::Pending)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(6.0f, 0.0f, 0.0f, 0.0f)
				[
					MakeButton(CancelLabel, false, FLinearColor::White)
				]
			]
		]);

	FSlateApplication::Get().AddModalWindow(Window, AsShared());
	return bConfirmed;
}

////////////////////////////////////////////////////////////////////////////////
TSharedRef<SWidget> SProxyTool::MakeConnectionsPanel()
{
	return SNew(SBorder)
		.BorderImage(GetWhiteBrush())
		.BorderBackgroundColor(Colors::Panel)
		.Padding(0.0f)
		[
			SAssignNew(ConnectionList, SListView<TSharedPtr<FConnectionItem>>)
			.ListItemsSource(&ConnectionItems)
			.SelectionMode(ESelectionMode::None)
			.OnGenerateRow(this, &SProxyTool::OnGenerateConnectionRow)
			.HeaderRow
			(
				SNew(SHeaderRow)
				+ SHeaderRow::Column(ColumnId).DefaultLabel(LOCTEXT("ColId", "Id")).FillWidth(0.05f)
				+ SHeaderRow::Column(ColumnSource).DefaultLabel(LOCTEXT("ColSource", "Source")).FillWidth(0.16f)
				+ SHeaderRow::Column(ColumnDestination).DefaultLabel(LOCTEXT("ColDestination", "Destination")).FillWidth(0.16f)
				+ SHeaderRow::Column(ColumnState).DefaultLabel(LOCTEXT("ColState", "State")).FillWidth(0.08f)
				+ SHeaderRow::Column(ColumnEffects).DefaultLabel(LOCTEXT("ColEffects", "Effects")).FillWidth(0.25f)
				+ SHeaderRow::Column(ColumnDownload).DefaultLabel(LOCTEXT("ColDownload", "Download")).FillWidth(0.11f).HAlignHeader(HAlign_Right)
				+ SHeaderRow::Column(ColumnUpload).DefaultLabel(LOCTEXT("ColUpload", "Upload")).FillWidth(0.11f).HAlignHeader(HAlign_Right)
				+ SHeaderRow::Column(ColumnAge).DefaultLabel(LOCTEXT("ColAge", "Age")).FillWidth(0.08f).HAlignHeader(HAlign_Right)
			)
		];
}

////////////////////////////////////////////////////////////////////////////////
TSharedRef<ITableRow> SProxyTool::OnGenerateConnectionRow(TSharedPtr<FConnectionItem> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SConnectionRow, OwnerTable, Item);
}

////////////////////////////////////////////////////////////////////////////////
TSharedRef<SWidget> SProxyTool::MakeLogPanel()
{
	return SNew(SBorder)
		.BorderImage(GetWhiteBrush())
		.BorderBackgroundColor(Colors::Background)
		.Padding(0.0f)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBorder)
				.BorderImage(GetWhiteBrush())
				.BorderBackgroundColor(Colors::Panel)
				.Padding(8.0f, 6.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("EventLog", "Event log"))
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				]
			]

			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			.Padding(FMargin(6.0f, 4.0f))
			[
				SAssignNew(LogList, SListView<TSharedPtr<FLogItem>>)
				.ListItemsSource(&LogItems)
				.SelectionMode(ESelectionMode::None)
				.OnGenerateRow(this, &SProxyTool::OnGenerateLogRow)
			]
		];
}

////////////////////////////////////////////////////////////////////////////////
TSharedRef<ITableRow> SProxyTool::OnGenerateLogRow(TSharedPtr<FLogItem> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow<TSharedPtr<FLogItem>>, OwnerTable)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Item->Text))
			.Font(GetMonoFont())
			.ColorAndOpacity(Item->Color)
		];
}

////////////////////////////////////////////////////////////////////////////////
void SProxyTool::AddEventToLog(const Proxy::FProxyEvent& Event)
{
	const FString Time = FDateTime::Now().ToString(TEXT("%H:%M:%S"));
	const FString Connection = FString::Printf(TEXT("%04d %s:%u"), Event.ConnectionId, *FormatIp(Event.DestinationIp), Event.DestinationPort);

	FString Text;
	FLinearColor Color = Colors::Dim;
	switch (Event.Type)
	{
	case Proxy::EProxyEventType::Opened:
		Text = FString::Printf(TEXT("%s %s opened"), *Time, *Connection);
		break;

	case Proxy::EProxyEventType::Closed:
		Text = FString::Printf(TEXT("%s %s closed, download %s, upload %s"), *Time, *Connection, *FormatBytes(Event.DownloadBytes), *FormatBytes(Event.UploadBytes));
		break;

	case Proxy::EProxyEventType::Refused:
		Text = FString::Printf(TEXT("%s %s refused (Block)"), *Time, *Connection);
		Color = Colors::Bad;
		break;

	case Proxy::EProxyEventType::BlackHoled:
		Text = FString::Printf(TEXT("%s %s black holed (Block)"), *Time, *Connection);
		Color = Colors::Active;
		break;

	case Proxy::EProxyEventType::RulesApplied:
		Text = FString::Printf(TEXT("%s rules applied (%d %s)"), *Time, Event.ChangeCount, (Event.ChangeCount == 1) ? TEXT("change") : TEXT("changes"));
		Color = Colors::Text;
		break;
	}

	TSharedPtr<FLogItem> Item = MakeShared<FLogItem>();
	Item->Text = MoveTemp(Text);
	Item->Color = Color;
	LogItems.Insert(MoveTemp(Item), 0);
	if (LogItems.Num() > MaxLogItems)
	{
		LogItems.SetNum(MaxLogItems);
	}
}

////////////////////////////////////////////////////////////////////////////////
void SProxyTool::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	SecondsSinceRefresh += InDeltaTime;
	if (SecondsSinceRefresh >= RefreshIntervalSeconds)
	{
		SecondsSinceRefresh = 0.0;
		RefreshFromModel();
	}
}

////////////////////////////////////////////////////////////////////////////////
const Proxy::FProxyTargetInfo* SProxyTool::FindTargetInfo(const Proxy::FProxyTarget& Target) const
{
	return (Target.Kind == Proxy::EProxyTargetKind::Ip) ? TargetInfos.Find(Target.Ip) : nullptr;
}

////////////////////////////////////////////////////////////////////////////////
void SProxyTool::RefreshFromModel()
{
	TArray<Proxy::FProxyEvent> Events;
	Model->Update(Events);
	for (const Proxy::FProxyEvent& Event : Events)
	{
		AddEventToLog(Event);
	}
	if (Events.Num() > 0)
	{
		LogList->RequestListRefresh();
	}

	const Proxy::FProxySnapshot& Snapshot = Model->GetSnapshot();
	TargetInfos.Reset();
	for (const Proxy::FProxyTargetInfo& Info : Snapshot.Targets)
	{
		TargetInfos.Add(Info.Ip, Info);
	}
	UpdateTargetItems();

	ConnectionItems.Reset(Snapshot.Connections.Num());
	for (const Proxy::FProxyConnectionInfo& Info : Snapshot.Connections)
	{
		TSharedPtr<FConnectionItem> Item = MakeShared<FConnectionItem>();
		Item->Info = Info;
		Item->SnapshotTimeSeconds = Snapshot.TimeSeconds;
		ConnectionItems.Add(MoveTemp(Item));
	}
	ConnectionItems.Sort([] (const TSharedPtr<FConnectionItem>& Lhs, const TSharedPtr<FConnectionItem>& Rhs)
	{
		return Lhs->Info.Id < Rhs->Info.Id;
	});
	ConnectionList->RebuildList();
}

////////////////////////////////////////////////////////////////////////////////
/** Keeps the item objects of targets already listed, so the selection and row widgets survive a refresh. */
void SProxyTool::UpdateTargetItems()
{
	TArray<Proxy::FProxyTarget> Targets = Model->GetRuleTargets();
	for (const TPair<uint32, Proxy::FProxyTargetInfo>& Pair : TargetInfos)
	{
		Targets.AddUnique(Proxy::FProxyTarget::ForIp(Pair.Key));
	}
	Targets.Remove(Proxy::FProxyTarget::AllTraffic());
	Targets.Sort([] (const Proxy::FProxyTarget& Lhs, const Proxy::FProxyTarget& Rhs)
	{
		return ByteSwap(Lhs.Ip) < ByteSwap(Rhs.Ip);
	});

	TArray<Proxy::FProxyTarget> ActiveTargets;
	TArray<Proxy::FProxyTarget> InactiveTargets;
	for (const Proxy::FProxyTarget& Target : Targets)
	{
		const Proxy::FProxyTargetInfo* Info = FindTargetInfo(Target);
		if (Info && Info->OpenConnections > 0)
		{
			ActiveTargets.Add(Target);
		}
		else
		{
			InactiveTargets.Add(Target);
		}
	}

	if (!ActiveHeaderItem.IsValid())
	{
		ActiveHeaderItem = MakeShared<FTargetItem>();
		ActiveHeaderItem->HeaderText = LOCTEXT("ActiveTargets", "Active");
		InactiveHeaderItem = MakeShared<FTargetItem>();
		InactiveHeaderItem->HeaderText = LOCTEXT("InactiveTargets", "Inactive");
	}

	TArray<TSharedPtr<FTargetItem>> NewItems;
	NewItems.Reserve(Targets.Num() + 3);

	auto AddTargetItem = [this, &NewItems] (const Proxy::FProxyTarget& Target)
	{
		const TSharedPtr<FTargetItem>* Existing = TargetItems.FindByPredicate([&Target] (const TSharedPtr<FTargetItem>& Item)
		{
			return !Item->IsHeader() && Item->Target == Target;
		});

		if (Existing)
		{
			NewItems.Add(*Existing);
		}
		else
		{
			TSharedPtr<FTargetItem> Item = MakeShared<FTargetItem>();
			Item->Target = Target;
			NewItems.Add(MoveTemp(Item));
		}
	};

	AddTargetItem(Proxy::FProxyTarget::AllTraffic());

	if (ActiveTargets.Num() > 0)
	{
		NewItems.Add(ActiveHeaderItem);
		for (const Proxy::FProxyTarget& Target : ActiveTargets)
		{
			AddTargetItem(Target);
		}
	}

	if (InactiveTargets.Num() > 0)
	{
		NewItems.Add(InactiveHeaderItem);
		for (const Proxy::FProxyTarget& Target : InactiveTargets)
		{
			AddTargetItem(Target);
		}
	}

	if (NewItems == TargetItems)
	{
		return;
	}

	TargetItems = MoveTemp(NewItems);
	TargetList->RequestListRefresh();
}

} // namespace UE::IoStore::ProxyTool

#undef LOCTEXT_NAMESPACE
