// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SInputDevicesTab.h"

#include "IInputDebugSession.h"
#include "PlayerInputDebuggerMessages.h"
#include "PlayerInputDebuggerUIStyle.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SInputDevicesTab"

// Brushes come from FPlayerInputDebuggerUIStyle, not FAppStyle: the editor
// icons these mirror are unavailable in the standalone program's core style.
static FName GetDeviceIconBrushName(EInputDebugHardwareDeviceType PrimaryType)
{
	switch (PrimaryType)
	{
		case EInputDebugHardwareDeviceType::KeyboardAndMouse: return "PlayerInputDebugger.Device.KeyboardMouse";
		case EInputDebugHardwareDeviceType::Gamepad:          return "PlayerInputDebugger.Device.Gamepad";
		case EInputDebugHardwareDeviceType::Touch:            return "PlayerInputDebugger.Device.Touch";
		case EInputDebugHardwareDeviceType::MotionTracking:   return "PlayerInputDebugger.Device.Gamepad";
		case EInputDebugHardwareDeviceType::RacingWheel:      return "PlayerInputDebugger.Device.Gamepad";
		case EInputDebugHardwareDeviceType::FlightStick:      return "PlayerInputDebugger.Device.Gamepad";
		case EInputDebugHardwareDeviceType::Instrument:       return "PlayerInputDebugger.Device.Instrument";
		default:                                              return "PlayerInputDebugger.Device.Gamepad";
	}
}

static FText BuildSupportedFeaturesText(int32 Mask)
{
	if (Mask == 0)
	{
		return NSLOCTEXT("SInputDevicesTab", "FeaturesNone", "(none)");
	}

	// Mirrors EHardwareDeviceSupportedFeatures::Type (Engine); kept as bit/name
	// pairs so this module needs no Engine dependency.
	static const TPair<int32, FStringView> FeatureList[] =
	{
		{ 1 << 0,  TEXTVIEW("Keypress") },
		{ 1 << 1,  TEXTVIEW("Pointer") },
		{ 1 << 2,  TEXTVIEW("Gamepad") },
		{ 1 << 3,  TEXTVIEW("Touch") },
		{ 1 << 4,  TEXTVIEW("Camera") },
		{ 1 << 5,  TEXTVIEW("Motion Tracking") },
		{ 1 << 6,  TEXTVIEW("Lights") },
		{ 1 << 7,  TEXTVIEW("Trigger Haptics") },
		{ 1 << 8,  TEXTVIEW("Force Feedback") },
		{ 1 << 9,  TEXTVIEW("Audio Vibrations") },
		{ 1 << 10, TEXTVIEW("Acceleration") },
		{ 1 << 11, TEXTVIEW("Virtual") },
		{ 1 << 12, TEXTVIEW("Microphone") },
		{ 1 << 13, TEXTVIEW("Orientation") },
		{ 1 << 14, TEXTVIEW("Guitar") },
		{ 1 << 15, TEXTVIEW("Drums") },
		{ 1 << 16, TEXTVIEW("Custom A") },
		{ 1 << 17, TEXTVIEW("Custom B") },
		{ 1 << 18, TEXTVIEW("Custom C") },
		{ 1 << 19, TEXTVIEW("Custom D") },
	};

	FString Out;
	for (const auto& [Flag, Name] : FeatureList)
	{
		if (Mask & Flag)
		{
			if (!Out.IsEmpty()) { Out += TEXT(", "); }
			Out += Name;
		}
	}
	return FText::FromString(Out);
}

// ── Column IDs ────────────────────────────────────────────────────────────────
namespace DevicesTab
{
	static const FName Col_Device   = "Device";
	static const FName Col_Type     = "Type";
	static const FName Col_Hardware = "Hardware";
	static const FName Col_State    = "State";
}

// ── State / type helpers (free functions used by both tab and row class) ──────

static FText GetConnectionStateText(EInputDebugDeviceConnectionState State)
{
	switch (State)
	{
		case EInputDebugDeviceConnectionState::Connected:    return LOCTEXT("StateConnected",    "Connected");
		case EInputDebugDeviceConnectionState::Disconnected: return LOCTEXT("StateDisconnected", "Disconnected");
		case EInputDebugDeviceConnectionState::Unknown:      return LOCTEXT("StateUnknown",      "Unknown");
		default:                                             return LOCTEXT("StateInvalid",      "Invalid");
	}
}

static FSlateColor GetConnectionStateColor(EInputDebugDeviceConnectionState State)
{
	switch (State)
	{
		case EInputDebugDeviceConnectionState::Connected:    return FLinearColor(0.2f, 0.9f, 0.2f);
		case EInputDebugDeviceConnectionState::Disconnected: return FLinearColor(0.9f, 0.2f, 0.2f);
		case EInputDebugDeviceConnectionState::Unknown:      return FLinearColor(0.9f, 0.5f, 0.1f);
		default:                                             return FLinearColor(0.9f, 0.1f, 0.1f);
	}
}

static FText GetDeviceTypeText(EInputDebugHardwareDeviceType Type)
{
	switch (Type)
	{
		case EInputDebugHardwareDeviceType::KeyboardAndMouse: return LOCTEXT("TypeKBM",            "Keyboard & Mouse");
		case EInputDebugHardwareDeviceType::Gamepad:          return LOCTEXT("TypeGamepad",        "Gamepad");
		case EInputDebugHardwareDeviceType::Touch:            return LOCTEXT("TypeTouch",          "Touch");
		case EInputDebugHardwareDeviceType::MotionTracking:   return LOCTEXT("TypeMotionTracking", "Motion Tracking");
		case EInputDebugHardwareDeviceType::RacingWheel:      return LOCTEXT("TypeRacingWheel",    "Racing Wheel");
		case EInputDebugHardwareDeviceType::FlightStick:      return LOCTEXT("TypeFlightStick",    "Flight Stick");
		case EInputDebugHardwareDeviceType::Camera:           return LOCTEXT("TypeCamera",         "Camera");
		case EInputDebugHardwareDeviceType::Instrument:       return LOCTEXT("TypeInstrument",     "Instrument");
		case EInputDebugHardwareDeviceType::CustomTypeA:      return LOCTEXT("TypeCustomA",        "Custom A");
		case EInputDebugHardwareDeviceType::CustomTypeB:      return LOCTEXT("TypeCustomB",        "Custom B");
		case EInputDebugHardwareDeviceType::CustomTypeC:      return LOCTEXT("TypeCustomC",        "Custom C");
		case EInputDebugHardwareDeviceType::CustomTypeD:      return LOCTEXT("TypeCustomD",        "Custom D");
		case EInputDebugHardwareDeviceType::Unspecified:
		default:                                              return LOCTEXT("TypeUnspec",         "Unspecified");
	}
}

// ── Per-device list row ───────────────────────────────────────────────────────

namespace
{

class SDeviceTableRow : public SMultiColumnTableRow<TSharedPtr<FDeviceListItem>>
{
public:
	SLATE_BEGIN_ARGS(SDeviceTableRow) {}
		SLATE_ARGUMENT(TSharedPtr<FDeviceListItem>, Item)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable)
	{
		Item = InArgs._Item;
		SMultiColumnTableRow<TSharedPtr<FDeviceListItem>>::Construct(
			FSuperRowType::FArguments().Padding(FMargin(4.f, 2.f)), InOwnerTable);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		const FInputDebugDeviceRecord& Device = Item->Device;
		const bool bIsSimulated = Device.bHasSimulatedDescriptor;

		// ── Device (icon + index) ────────────────────────────────────────────
		if (ColumnName == DevicesTab::Col_Device)
		{
			static const FLinearColor SimColor(1.0f, 0.6f, 0.1f);
			const FName TypeIconBrush = GetDeviceIconBrushName(Device.PrimaryDeviceType);
			// When simulated: show the debug icon tinted orange in place of the device type icon.
			const FName ActiveIconBrush = bIsSimulated ? FName("PlayerInputDebugger.Device.Simulated") : TypeIconBrush;

			return SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 6.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(SImage)
					.Image(FPlayerInputDebuggerUIStyle::Get().GetBrush(ActiveIconBrush))
					.DesiredSizeOverride(FVector2D(16.f, 16.f))
					.ColorAndOpacity(bIsSimulated ? SimColor : FLinearColor::White)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::Format(LOCTEXT("DeviceId", "Device {0}"), FText::AsNumber(Device.InputDeviceId)))
					.Font(FAppStyle::GetFontStyle("NormalFont"))
					.ColorAndOpacity(bIsSimulated ? SimColor : FLinearColor::White)
				];
		}

		// ── Type ──────────────────────────────────────────────────────────────
		if (ColumnName == DevicesTab::Col_Type)
		{
			return SNew(STextBlock)
				.Text(GetDeviceTypeText(Device.PrimaryDeviceType))
				.Font(FAppStyle::GetFontStyle("NormalFont"))
				.ColorAndOpacity(FLinearColor(0.7f, 0.7f, 0.7f));
		}

		// ── Hardware FNames (stacked) ─────────────────────────────────────────
		if (ColumnName == DevicesTab::Col_Hardware)
		{
			return SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(Device.InputClassName.IsNone()
						? LOCTEXT("UnknownInputClass", "(unknown class)")
						: FText::FromName(Device.InputClassName))
					.Font(FAppStyle::GetFontStyle("SmallFont"))
					.ColorAndOpacity(FLinearColor(0.7f, 0.7f, 0.7f))
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(Device.HardwareDeviceIdentifierName.IsNone()
						? LOCTEXT("UnknownHardware", "(unknown hardware)")
						: FText::FromName(Device.HardwareDeviceIdentifierName))
					.Font(FAppStyle::GetFontStyle("SmallFont"))
					.ColorAndOpacity(FLinearColor(0.5f, 0.5f, 0.5f))
				];
		}

		// ── Connection State ──────────────────────────────────────────────────
		if (ColumnName == DevicesTab::Col_State)
		{
			return SNew(STextBlock)
				.Text(GetConnectionStateText(Device.ConnectionState))
				.Font(FAppStyle::GetFontStyle("NormalFont"))
				.ColorAndOpacity(GetConnectionStateColor(Device.ConnectionState));
		}

		return SNullWidget::NullWidget;
	}

private:
	TSharedPtr<FDeviceListItem> Item;
};

} // anonymous namespace

// ─────────────────────────────────────────────────────────────────────────────

void SInputDevicesTab::Construct(const FArguments& InArgs)
{
	Extensions = InArgs._Extensions;

	SetCanTick(false);

	TSharedRef<SVerticalBox> VBox = SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 8.f, 8.f, 4.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Header", "Connected Input Devices"))
			.Font(FAppStyle::GetFontStyle("HeadingExtraSmall"))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 0.f, 8.f, 8.f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.f, 0.f, 6.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("PolicyLabel", "Device Mapping Policy:"))
				.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text_Lambda([this]() -> FText
				{
					if (Session.IsValid() && !Session->GetDevices().DeviceMappingPolicyText.IsEmpty())
					{
						return FText::FromString(Session->GetDevices().DeviceMappingPolicyText);
					}
					return LOCTEXT("PolicyUnknown", "Unknown");
				})
			]
		];

	// Host-specific extras (e.g. the editor's PIE device-mapping-policy simulation controls).
	if (Extensions.MakeDevicesTabExtensionWidget.IsBound())
	{
		VBox->AddSlot()
		.AutoHeight()
		.Padding(8.f, 0.f, 8.f, 8.f)
		[
			Extensions.MakeDevicesTabExtensionWidget.Execute()
		];
	}

	VBox->AddSlot()
	.FillHeight(1.f)
	[
		SNew(SOverlay)

		+ SOverlay::Slot()
		[
			SAssignNew(DeviceListView, SListView<TSharedPtr<FDeviceListItem>>)
			.ListItemsSource(&DeviceDisplayItems)
			.OnGenerateRow(this, &SInputDevicesTab::OnGenerateDeviceRow)
			.SelectionMode(ESelectionMode::Single)
			.OnSelectionChanged_Lambda([this](TSharedPtr<FDeviceListItem> Item, ESelectInfo::Type)
			{
				if (!Item.IsValid() || Item->bIsUserHeader) { return; }
				SelectedDeviceId = Item->InputDeviceId;
				RebuildDetails();
			})
			.HeaderRow(
				SNew(SHeaderRow)
				+ SHeaderRow::Column(DevicesTab::Col_Device)
				.DefaultLabel(LOCTEXT("ColDevice", "Device"))
				.ManualWidth(160.f)

				+ SHeaderRow::Column(DevicesTab::Col_Type)
				.DefaultLabel(LOCTEXT("ColType", "Type"))
				.ManualWidth(130.f)

				+ SHeaderRow::Column(DevicesTab::Col_Hardware)
				.DefaultLabel(LOCTEXT("ColHardware", "Hardware Names"))
				.FillWidth(1.f)

				+ SHeaderRow::Column(DevicesTab::Col_State)
				.DefaultLabel(LOCTEXT("ColState", "State"))
				.ManualWidth(110.f)
			)
		]

		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoUsers", "No active platform users."))
			.ColorAndOpacity(FLinearColor(0.5f, 0.5f, 0.5f))
			.Visibility_Lambda([this]()
			{
				return DeviceDisplayItems.IsEmpty() ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
			})
		]
	];

	VBox->AddSlot()
	.AutoHeight()
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		[
			SNew(SBox)
			.MaxDesiredHeight(200.f)
			[
				SAssignNew(DetailsBox, SBox)
			]
		]
	];

	ChildSlot[ VBox ];

	RebuildDetails();
}

SInputDevicesTab::~SInputDevicesTab()
{
	SetSession(nullptr);
}

void SInputDevicesTab::SetSession(TSharedPtr<IInputDebugSession> InSession)
{
	if (Session.IsValid())
	{
		Session->OnDevicesChanged().Remove(DevicesChangedHandle);
		DevicesChangedHandle.Reset();
	}

	Session = InSession;
	PendingSimDescriptors.Empty();
	SelectedDeviceId.Reset();

	if (Session.IsValid())
	{
		DevicesChangedHandle = Session->OnDevicesChanged().AddSP(this, &SInputDevicesTab::OnDevicesChanged);
	}

	OnDevicesChanged();
}

void SInputDevicesTab::OnDevicesChanged()
{
	AvailableHardwareDevices.Reset();
	if (Session.IsValid())
	{
		for (const FInputDebugHardwareDeviceOption& Option : Session->GetDevices().AvailableHardwareDevices)
		{
			AvailableHardwareDevices.Add(MakeShared<FInputDebugHardwareDeviceOption>(Option));
		}
	}

	RebuildDeviceList();
	RebuildDetails();
}

const FInputDebugDeviceRecord* SInputDevicesTab::FindDeviceRecord(int32 InputDeviceId) const
{
	if (Session.IsValid())
	{
		return Session->GetDevices().Devices.FindByPredicate([InputDeviceId](const FInputDebugDeviceRecord& Record)
		{
			return Record.InputDeviceId == InputDeviceId;
		});
	}
	return nullptr;
}

void SInputDevicesTab::RebuildDeviceList()
{
	DeviceDisplayItems.Empty();

	if (Session.IsValid())
	{
		const TArray<FInputDebugDeviceRecord>& Devices = Session->GetDevices().Devices;

		// Group devices by platform user; the capture side sends them pre-sorted
		// by user then device id.
		int32 Index = 0;
		while (Index < Devices.Num())
		{
			const int32 UserId = Devices[Index].PlatformUserId;

			int32 EndIndex = Index;
			bool bAnyConnected = false;
			while (EndIndex < Devices.Num() && Devices[EndIndex].PlatformUserId == UserId)
			{
				bAnyConnected |= (Devices[EndIndex].ConnectionState == EInputDebugDeviceConnectionState::Connected);
				++EndIndex;
			}

			TSharedPtr<FDeviceListItem> HeaderItem = MakeShared<FDeviceListItem>();
			HeaderItem->bIsUserHeader = true;
			HeaderItem->PlatformUserId = UserId;
			HeaderItem->bAnyConnected = bAnyConnected;
			HeaderItem->DeviceCount = EndIndex - Index;
			DeviceDisplayItems.Add(MoveTemp(HeaderItem));

			for (; Index < EndIndex; ++Index)
			{
				TSharedPtr<FDeviceListItem> DevItem = MakeShared<FDeviceListItem>();
				DevItem->bIsUserHeader = false;
				DevItem->PlatformUserId = UserId;
				DevItem->InputDeviceId = Devices[Index].InputDeviceId;
				DevItem->Device = Devices[Index];
				DeviceDisplayItems.Add(MoveTemp(DevItem));
			}
		}
	}

	if (DeviceListView.IsValid())
	{
		DeviceListView->RequestListRefresh();

		// Restore the visual selection after the list rebuild.
		if (SelectedDeviceId.IsSet())
		{
			for (const TSharedPtr<FDeviceListItem>& Item : DeviceDisplayItems)
			{
				if (!Item->bIsUserHeader && Item->InputDeviceId == SelectedDeviceId.GetValue())
				{
					DeviceListView->SetSelection(Item, ESelectInfo::Direct);
					break;
				}
			}
		}
	}
}

TSharedRef<ITableRow> SInputDevicesTab::OnGenerateDeviceRow(
	TSharedPtr<FDeviceListItem> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	if (Item->bIsUserHeader)
	{
		return SNew(STableRow<TSharedPtr<FDeviceListItem>>, OwnerTable)
			.ShowSelection(false)
			.Padding(FMargin(4.f, 6.f, 4.f, 2.f))
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
				.Padding(FMargin(6.f, 3.f))
				[
					SNew(STextBlock)
					.Text(FText::Format(LOCTEXT("UserHeader", "Platform User {0}  ({1} device(s))"),
						FText::AsNumber(Item->PlatformUserId),
						FText::AsNumber(Item->DeviceCount)))
					.Font(FAppStyle::GetFontStyle("NormalFontBold"))
					.ColorAndOpacity(Item->bAnyConnected
						? FLinearColor(0.2f, 0.9f, 0.2f)
						: FLinearColor(0.9f, 0.5f, 0.1f))
				]
			];
	}

	return SNew(SDeviceTableRow, OwnerTable)
		.Item(Item);
}

void SInputDevicesTab::RebuildDetails()
{
	if (!DetailsBox.IsValid())
	{
		return;
	}

	const FInputDebugDeviceRecord* Device = SelectedDeviceId.IsSet() ? FindDeviceRecord(SelectedDeviceId.GetValue()) : nullptr;
	if (!Device)
	{
		DetailsBox->SetContent(
			SNew(SBox).Padding(FMargin(8.f))
			[
				SNew(STextBlock)
				.Text(LOCTEXT("NoSelection", "Select a device to view details."))
				.ColorAndOpacity(FLinearColor(0.5f, 0.5f, 0.5f))
			]
		);
		return;
	}

	const int32 DeviceId = Device->InputDeviceId;

	// ── Left panel: device info ───────────────────────────────────────────────
	TSharedRef<SScrollBox> InfoBox = SNew(SScrollBox);

	auto AddRow = [&InfoBox](FText Label, TSharedRef<SWidget> Value)
	{
		InfoBox->AddSlot().Padding(FMargin(8.f, 3.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Label)
				.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
				.MinDesiredWidth(160.f)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[ Value ]
		];
	};

	auto AddTextRow = [&AddRow](FText Label, FText Value, FLinearColor Color = FLinearColor(0.9f, 0.9f, 0.9f))
	{
		AddRow(MoveTemp(Label), SNew(STextBlock).Text(MoveTemp(Value)).ColorAndOpacity(Color));
	};

	AddTextRow(LOCTEXT("DetailDeviceId",     "Device ID:"),       FText::AsNumber(Device->InputDeviceId));
	AddTextRow(LOCTEXT("DetailPlatformUser", "Platform User:"),   FText::AsNumber(Device->PlatformUserId));
	AddTextRow(LOCTEXT("DetailState",        "Connection State:"),
		GetConnectionStateText(Device->ConnectionState), GetConnectionStateColor(Device->ConnectionState).GetSpecifiedColor());
	AddTextRow(LOCTEXT("DetailDeviceType",   "Device Type:"),
		GetDeviceTypeText(Device->PrimaryDeviceType), FLinearColor(0.7f, 0.7f, 0.7f));
	AddTextRow(LOCTEXT("DetailInputClass",   "Input Class:"),
		Device->InputClassName.IsNone()
			? LOCTEXT("DetailUnknownInputClass", "(unknown)") : FText::FromName(Device->InputClassName),
		FLinearColor(0.7f, 0.7f, 0.7f));
	AddTextRow(LOCTEXT("DetailHardwareId",   "Hardware Identifier:"),
		Device->HardwareDeviceIdentifierName.IsNone()
			? LOCTEXT("DetailUnknownHardware", "(unknown)") : FText::FromName(Device->HardwareDeviceIdentifierName),
		FLinearColor(0.7f, 0.7f, 0.7f));
	AddTextRow(LOCTEXT("DetailFeatures",     "Supported Features:"),
		BuildSupportedFeaturesText(Device->SupportedFeaturesMask), FLinearColor(0.7f, 0.7f, 0.9f));

	// ── Right panel: simulated descriptor controls ────────────────────────────
	const bool bHasSimulated = Device->bHasSimulatedDescriptor;
	const FText ActiveSimText = bHasSimulated
		? FText::Format(LOCTEXT("SimActiveFmt", "{0}  ({1})"),
			FText::FromName(Device->SimulatedHardwareIdentifierName),
			FText::FromName(Device->SimulatedInputClassName))
		: LOCTEXT("SimNone", "(none)");

	TSharedRef<SVerticalBox> SimPanel = SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 4.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("SimDescHeader", "Simulated Descriptor"))
			.Font(FAppStyle::GetFontStyle("NormalFontBold"))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 8.f)
		[
			SNew(STextBlock)
			.Text(ActiveSimText)
			.ColorAndOpacity(bHasSimulated ? FLinearColor(0.2f, 0.9f, 0.9f) : FLinearColor(0.5f, 0.5f, 0.5f))
			.AutoWrapText(true)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 4.f)
		[
			SNew(SComboBox<TSharedPtr<FInputDebugHardwareDeviceOption>>)
			.OptionsSource(&AvailableHardwareDevices)
			.InitiallySelectedItem(PendingSimDescriptors.FindOrAdd(DeviceId,
				AvailableHardwareDevices.IsEmpty() ? nullptr : AvailableHardwareDevices[0]))
			.OnSelectionChanged_Lambda([this, DeviceId](TSharedPtr<FInputDebugHardwareDeviceOption> NewItem, ESelectInfo::Type)
			{
				PendingSimDescriptors.Add(DeviceId, NewItem);
			})
			.OnGenerateWidget_Lambda([](TSharedPtr<FInputDebugHardwareDeviceOption> Opt) -> TSharedRef<SWidget>
			{
				if (!Opt.IsValid()) { return SNew(STextBlock).Text(FText::GetEmpty()); }
				return SNew(STextBlock)
					.Text(FText::Format(LOCTEXT("SimItemFmt", "{0}  ({1})"),
						FText::FromName(Opt->HardwareDeviceIdentifierName),
						FText::FromName(Opt->InputClassName)))
					.Margin(FMargin(4.f, 2.f));
			})
			.Visibility(AvailableHardwareDevices.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
			[
				SNew(STextBlock)
				.Text_Lambda([this, DeviceId]() -> FText
				{
					const TSharedPtr<FInputDebugHardwareDeviceOption>* Pending = PendingSimDescriptors.Find(DeviceId);
					if (!Pending || !Pending->IsValid()) { return LOCTEXT("NoneSelected", "(none)"); }
					return FText::Format(LOCTEXT("SimItemFmt", "{0}  ({1})"),
						FText::FromName((*Pending)->HardwareDeviceIdentifierName),
						FText::FromName((*Pending)->InputClassName));
				})
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 4.f)
		[
			SNew(SButton)
			.Text(LOCTEXT("SetSimBtn", "Set Simulated"))
			.HAlign(HAlign_Center)
			.IsEnabled_Lambda([this, DeviceId]() -> bool
			{
				const TSharedPtr<FInputDebugHardwareDeviceOption>* Pending = PendingSimDescriptors.Find(DeviceId);
				return Session.IsValid() && Pending && Pending->IsValid();
			})
			.Visibility(AvailableHardwareDevices.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
			.OnClicked_Lambda([this, DeviceId]() -> FReply
			{
				const TSharedPtr<FInputDebugHardwareDeviceOption>* Pending = PendingSimDescriptors.Find(DeviceId);
				if (Session.IsValid() && Pending && Pending->IsValid())
				{
					// The list refreshes when the service confirms via a device snapshot.
					Session->SetSimulatedDeviceDescriptor(DeviceId,
						(*Pending)->InputClassName, (*Pending)->HardwareDeviceIdentifierName, /*bClear*/ false);
				}
				return FReply::Handled();
			})
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SButton)
			.Text(LOCTEXT("ClearSimBtn", "Clear Simulated"))
			.HAlign(HAlign_Center)
			.IsEnabled_Lambda([this, DeviceId]() -> bool
			{
				const FInputDebugDeviceRecord* Record = FindDeviceRecord(DeviceId);
				return Session.IsValid() && Record && Record->bHasSimulatedDescriptor;
			})
			.Visibility(AvailableHardwareDevices.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
			.OnClicked_Lambda([this, DeviceId]() -> FReply
			{
				if (Session.IsValid())
				{
					Session->SetSimulatedDeviceDescriptor(DeviceId, NAME_None, NAME_None, /*bClear*/ true);
					PendingSimDescriptors.Remove(DeviceId);
				}
				return FReply::Handled();
			})
		];

	// ── Assemble: info left, sim controls right ───────────────────────────────
	DetailsBox->SetContent(
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		[ InfoBox ]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(12.f, 6.f, 8.f, 6.f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(FMargin(10.f, 8.f))
			[ SimPanel ]
		]
	);
}

#undef LOCTEXT_NAMESPACE
