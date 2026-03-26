// Copyright Epic Games, Inc. All Rights Reserved.

#include "SInputDevicesTab.h"

#include "GameFramework/InputDeviceSubsystem.h"
#include "GameFramework/InputSettings.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "Misc/CoreMiscDefines.h"
#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SInputDevicesTab"

static FText GetMappingPolicyText(EInputDeviceMappingPolicy Policy)
{
	switch (Policy)
	{
		case EInputDeviceMappingPolicy::UseManagedPlatformLogin:
			return LOCTEXT("PolicyManaged",   "UseManagedPlatformLogin");
		case EInputDeviceMappingPolicy::PrimaryUserSharesKeyboardAndFirstGamepad:
			return LOCTEXT("PolicyPrimary",   "PrimaryUserSharesKeyboardAndFirstGamepad");
		case EInputDeviceMappingPolicy::CreateUniquePlatformUserForEachDevice:
			return LOCTEXT("PolicyUnique",    "CreateUniquePlatformUserForEachDevice");
		case EInputDeviceMappingPolicy::MapAllDevicesToPrimaryUser:
			return LOCTEXT("PolicyMapAll",    "MapAllDevicesToPrimaryUser");
		default:
			return LOCTEXT("PolicyInvalid",   "Invalid");
	}
}

void SInputDevicesTab::Construct(const FArguments& InArgs)
{
	SetCanTick(false);

	ChildSlot
	[
		SNew(SVerticalBox)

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
				.Text_Lambda([]() -> FText
				{
					if (const UInputPlatformSettings* Settings = UInputPlatformSettings::Get())
					{
						return GetMappingPolicyText(Settings->DeviceMappingPolicy);
					}
					return LOCTEXT("PolicyUnknown", "Unknown");
				})
			]
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot()
			[
				SAssignNew(DeviceListContainer, SVerticalBox)
			]
		]
	];

	ConnectionChangedHandle = IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().AddRaw(
		this, &SInputDevicesTab::OnDeviceConnectionChanged);

	PairingChangeHandle = IPlatformInputDeviceMapper::Get().GetOnInputDevicePairingChange().AddRaw(
		this, &SInputDevicesTab::OnDevicePairingChanged);

	if (UInputDeviceSubsystem* DeviceSubsystem = UInputDeviceSubsystem::Get())
	{
		HardwareDeviceChangedHandle = DeviceSubsystem->OnInputHardwareDeviceChangedNative.AddRaw(
			this, &SInputDevicesTab::OnHardwareDeviceChanged);
	}

	// Seed KnownDevices from currently active devices.
	{
		IPlatformInputDeviceMapper& Mapper = IPlatformInputDeviceMapper::Get();
		UInputDeviceSubsystem* DeviceSubsystem = UInputDeviceSubsystem::Get();

		TArray<FPlatformUserId> ActiveUsers;
		Mapper.GetAllActiveUsers(ActiveUsers);

		for (const FPlatformUserId& UserId : ActiveUsers)
		{
			TArray<FInputDeviceId> Devices;
			Mapper.GetAllInputDevicesForUser(UserId, Devices);

			for (const FInputDeviceId& DeviceId : Devices)
			{
				TSharedPtr<FKnownDevice> Entry = MakeShared<FKnownDevice>();
				Entry->UserId = UserId;
				Entry->LastState = Mapper.GetInputDeviceConnectionState(DeviceId);
				if (DeviceSubsystem)
				{
					Entry->HardwareId = DeviceSubsystem->GetInputDeviceHardwareIdentifier(DeviceId);
				}
				KnownDevices.Add(DeviceId, MoveTemp(Entry));
			}
		}
	}

	RebuildDeviceList();
}

SInputDevicesTab::~SInputDevicesTab()
{
	IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().Remove(ConnectionChangedHandle);
	IPlatformInputDeviceMapper::Get().GetOnInputDevicePairingChange().Remove(PairingChangeHandle);

	if (UInputDeviceSubsystem* DeviceSubsystem = UInputDeviceSubsystem::Get())
	{
		DeviceSubsystem->OnInputHardwareDeviceChangedNative.Remove(HardwareDeviceChangedHandle);
	}
}

void SInputDevicesTab::RebuildDeviceList()
{
	if (!DeviceListContainer.IsValid())
	{
		return;
	}

	DeviceListContainer->ClearChildren();

	if (KnownDevices.IsEmpty())
	{
		DeviceListContainer->AddSlot()
		.AutoHeight()
		.Padding(8.f, 4.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoUsers", "No active platform users."))
			.ColorAndOpacity(FLinearColor(0.5f, 0.5f, 0.5f))
		];
		return;
	}

	// Group known devices by platform user.
	TMap<FPlatformUserId, TArray<FInputDeviceId>> UserDevices;
	for (const TPair<FInputDeviceId, TSharedPtr<FKnownDevice>>& Pair : KnownDevices)
	{
		UserDevices.FindOrAdd(Pair.Value->UserId).Add(Pair.Key);
	}

	// Sort users: the PC's platform user first, then numerically by ID.
	const FPlatformUserId PCUserId = WeakPC.IsValid() ? WeakPC->GetPlatformUserId() : FPlatformUserId();
	const bool bHasPCUser = WeakPC.IsValid();

	TArray<FPlatformUserId> SortedUsers;
	UserDevices.GetKeys(SortedUsers);
	SortedUsers.Sort([&PCUserId, bHasPCUser](const FPlatformUserId& A, const FPlatformUserId& B)
	{
		if (bHasPCUser)
		{
			const bool bAIsPC = (A == PCUserId);
			const bool bBIsPC = (B == PCUserId);
			if (bAIsPC != bBIsPC)
			{
				return bAIsPC;
			}
		}
		return A.GetInternalId() < B.GetInternalId();
	});

	for (const FPlatformUserId& UserId : SortedUsers)
	{
		const TArray<FInputDeviceId>& Devices = UserDevices[UserId];

		// Header color: green if any device is still connected, orange if all are disconnected.
		const bool bAnyConnected = Devices.ContainsByPredicate([this](const FInputDeviceId& Id)
		{
			return KnownDevices[Id]->LastState == EInputDeviceConnectionState::Connected;
		});

		DeviceListContainer->AddSlot()
		.AutoHeight()
		.Padding(4.f, 6.f, 4.f, 2.f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(FMargin(6.f, 3.f))
			[
				SNew(STextBlock)
				.Text(FText::Format(LOCTEXT("UserHeader", "Platform User {0}  ({1} device(s))"),
					FText::AsNumber(UserId.GetInternalId()),
					FText::AsNumber(Devices.Num())))
				.Font(FAppStyle::GetFontStyle("BoldFont"))
				.ColorAndOpacity(bAnyConnected
					? FLinearColor(0.2f, 0.9f, 0.2f)
					: FLinearColor(0.9f, 0.5f, 0.1f))
			]
		];

		for (const FInputDeviceId& DeviceId : Devices)
		{
			const TSharedPtr<FKnownDevice>& Device = KnownDevices[DeviceId];
			const FText DeviceTypeText = GetDeviceTypeText(Device->HardwareId);
			const FText StateText = GetConnectionStateText(Device->LastState);
			const FSlateColor StateColor = GetConnectionStateColor(Device->LastState);

			DeviceListContainer->AddSlot()
			.AutoHeight()
			.Padding(20.f, 2.f, 4.f, 2.f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 8.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::Format(LOCTEXT("DeviceId", "Device {0}"), FText::AsNumber(DeviceId.GetId())))
					.Font(FAppStyle::GetFontStyle("NormalFont"))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 8.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(DeviceTypeText)
					.Font(FAppStyle::GetFontStyle("NormalFont"))
					.ColorAndOpacity(FLinearColor(0.7f, 0.7f, 0.7f))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 8.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(Device->HardwareId.InputClassName.IsNone()
						? LOCTEXT("UnknownInputClass", "(unknown class)")
						: FText::FromName(Device->HardwareId.InputClassName))
					.Font(FAppStyle::GetFontStyle("NormalFont"))
					.ColorAndOpacity(FLinearColor(0.5f, 0.5f, 0.5f))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.f, 0.f, 8.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(Device->HardwareId.HardwareDeviceIdentifier.IsNone()
						? LOCTEXT("UnknownHardware", "(unknown hardware)")
						: FText::FromName(Device->HardwareId.HardwareDeviceIdentifier))
					.Font(FAppStyle::GetFontStyle("NormalFont"))
					.ColorAndOpacity(FLinearColor(0.5f, 0.5f, 0.5f))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(StateText)
					.Font(FAppStyle::GetFontStyle("NormalFont"))
					.ColorAndOpacity(StateColor)
				]
			];
		}
	}
}

void SInputDevicesTab::OnDeviceConnectionChanged(EInputDeviceConnectionState NewState, FPlatformUserId UserId, FInputDeviceId DeviceId)
{
	if (TSharedPtr<FKnownDevice>* Existing = KnownDevices.Find(DeviceId))
	{
		// Update the state of an already-known device.
		(*Existing)->LastState = NewState;
	}
	else
	{
		// First time we've seen this device — add it to the cache.
		TSharedPtr<FKnownDevice> Entry = MakeShared<FKnownDevice>();
		Entry->UserId = UserId;
		Entry->LastState = NewState;
		if (UInputDeviceSubsystem* DeviceSubsystem = UInputDeviceSubsystem::Get())
		{
			Entry->HardwareId = DeviceSubsystem->GetInputDeviceHardwareIdentifier(DeviceId);
		}
		KnownDevices.Add(DeviceId, MoveTemp(Entry));
	}

	RebuildDeviceList();
}

void SInputDevicesTab::OnHardwareDeviceChanged(FPlatformUserId UserId, FInputDeviceId DeviceId)
{
	if (TSharedPtr<FKnownDevice>* Existing = KnownDevices.Find(DeviceId))
	{
		if (UInputDeviceSubsystem* DeviceSubsystem = UInputDeviceSubsystem::Get())
		{
			(*Existing)->HardwareId = DeviceSubsystem->GetInputDeviceHardwareIdentifier(DeviceId);
		}
		RebuildDeviceList();
	}
}

void SInputDevicesTab::OnDevicePairingChanged(FInputDeviceId DeviceId, FPlatformUserId NewUserId, FPlatformUserId OldUserId)
{
	if (TSharedPtr<FKnownDevice>* Existing = KnownDevices.Find(DeviceId))
	{
		// The device moved from one platform user to another — update our cached owner.
		(*Existing)->UserId = NewUserId;
	}
	else
	{
		// First time seeing this device via a pairing change — add it to the cache.
		TSharedPtr<FKnownDevice> Entry = MakeShared<FKnownDevice>();
		Entry->UserId = NewUserId;
		Entry->LastState = IPlatformInputDeviceMapper::Get().GetInputDeviceConnectionState(DeviceId);
		if (UInputDeviceSubsystem* DeviceSubsystem = UInputDeviceSubsystem::Get())
		{
			Entry->HardwareId = DeviceSubsystem->GetInputDeviceHardwareIdentifier(DeviceId);
		}
		KnownDevices.Add(DeviceId, MoveTemp(Entry));
	}

	RebuildDeviceList();
}

FText SInputDevicesTab::GetConnectionStateText(EInputDeviceConnectionState State) const
{
	switch (State)
	{
		case EInputDeviceConnectionState::Connected:    return LOCTEXT("StateConnected",    "Connected");
		case EInputDeviceConnectionState::Disconnected: return LOCTEXT("StateDisconnected", "Disconnected");
		case EInputDeviceConnectionState::Unknown:      return LOCTEXT("StateUnknown",      "Unknown");
		default:                                        return LOCTEXT("StateInvalid",      "Invalid");
	}
}

FSlateColor SInputDevicesTab::GetConnectionStateColor(EInputDeviceConnectionState State) const
{
	switch (State)
	{
		case EInputDeviceConnectionState::Connected:    return FLinearColor(0.2f, 0.9f, 0.2f);
		case EInputDeviceConnectionState::Disconnected: return FLinearColor(0.9f, 0.2f, 0.2f);
		case EInputDeviceConnectionState::Unknown:      return FLinearColor(0.9f, 0.5f, 0.1f);
		default:                                        return FLinearColor(0.9f, 0.1f, 0.1f);
	}
}

FText SInputDevicesTab::GetDeviceTypeText(const FHardwareDeviceIdentifier& HardwareId) const
{
	switch (HardwareId.PrimaryDeviceType)
	{
		case EHardwareDevicePrimaryType::KeyboardAndMouse: return LOCTEXT("TypeKBM",           "[Keyboard & Mouse]");
		case EHardwareDevicePrimaryType::Gamepad:          return LOCTEXT("TypeGamepad",        "[Gamepad]");
		case EHardwareDevicePrimaryType::Touch:            return LOCTEXT("TypeTouch",          "[Touch]");
		case EHardwareDevicePrimaryType::MotionTracking:   return LOCTEXT("TypeMotionTracking", "[Motion Tracking]");
		case EHardwareDevicePrimaryType::RacingWheel:      return LOCTEXT("TypeRacingWheel",    "[Racing Wheel]");
		case EHardwareDevicePrimaryType::FlightStick:      return LOCTEXT("TypeFlightStick",    "[Flight Stick]");
		case EHardwareDevicePrimaryType::Camera:           return LOCTEXT("TypeCamera",         "[Camera]");
		case EHardwareDevicePrimaryType::Instrument:       return LOCTEXT("TypeInstrument",     "[Instrument]");
		case EHardwareDevicePrimaryType::CustomTypeA:      return LOCTEXT("TypeCustomA",        "[Custom Type A]");
		case EHardwareDevicePrimaryType::CustomTypeB:      return LOCTEXT("TypeCustomB",        "[Custom Type B]");
		case EHardwareDevicePrimaryType::CustomTypeC:      return LOCTEXT("TypeCustomC",        "[Custom Type C]");
		case EHardwareDevicePrimaryType::CustomTypeD:      return LOCTEXT("TypeCustomD",        "[Custom Type D]");
		case EHardwareDevicePrimaryType::Unspecified:
		default:                                           return LOCTEXT("TypeUnspec",         "[Unspecified]");
	}
}

#undef LOCTEXT_NAMESPACE
