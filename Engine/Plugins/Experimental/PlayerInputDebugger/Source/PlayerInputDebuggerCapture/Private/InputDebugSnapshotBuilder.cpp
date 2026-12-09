// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputDebugSnapshotBuilder.h"

#include "Algo/Sort.h"
#include "CommonInputSubsystem.h"
#include "Components/InputComponent.h"
#include "EnhancedActionKeyMapping.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/InputSettings.h"
#include "GameFramework/PlayerController.h"
#include "GameplayTagContainer.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "GenericPlatform/InputDeviceMappingPolicy.h"
#include "Input/CommonUIActionRouterBase.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "UObject/UObjectIterator.h"
#include "UserSettings/EnhancedInputUserSettings.h"

namespace UE::PlayerInputDebugger
{

namespace Private
{
	static_assert(static_cast<uint8>(EInputDebugMappingContextFilterOptions::UseProjectDefaultQuery) == static_cast<uint8>(EMappingContextInputModeFilterOptions::UseProjectDefaultQuery)
		&& static_cast<uint8>(EInputDebugMappingContextFilterOptions::UseCustomQuery) == static_cast<uint8>(EMappingContextInputModeFilterOptions::UseCustomQuery)
		&& static_cast<uint8>(EInputDebugMappingContextFilterOptions::DoNotFilter) == static_cast<uint8>(EMappingContextInputModeFilterOptions::DoNotFilter),
		"EInputDebugMappingContextFilterOptions must mirror EMappingContextInputModeFilterOptions");

	static_assert(static_cast<uint8>(EInputDebugRegistrationTrackingMode::Untracked) == static_cast<uint8>(EMappingContextRegistrationTrackingMode::Untracked)
		&& static_cast<uint8>(EInputDebugRegistrationTrackingMode::CountRegistrations) == static_cast<uint8>(EMappingContextRegistrationTrackingMode::CountRegistrations),
		"EInputDebugRegistrationTrackingMode must mirror EMappingContextRegistrationTrackingMode");

	static_assert(static_cast<uint8>(EInputDebugDeviceConnectionState::Invalid) == static_cast<uint8>(EInputDeviceConnectionState::Invalid)
		&& static_cast<uint8>(EInputDebugDeviceConnectionState::Unknown) == static_cast<uint8>(EInputDeviceConnectionState::Unknown)
		&& static_cast<uint8>(EInputDebugDeviceConnectionState::Disconnected) == static_cast<uint8>(EInputDeviceConnectionState::Disconnected)
		&& static_cast<uint8>(EInputDebugDeviceConnectionState::Connected) == static_cast<uint8>(EInputDeviceConnectionState::Connected),
		"EInputDebugDeviceConnectionState must mirror EInputDeviceConnectionState");

	static_assert(static_cast<uint8>(EInputDebugHardwareDeviceType::Unspecified) == static_cast<uint8>(EHardwareDevicePrimaryType::Unspecified)
		&& static_cast<uint8>(EInputDebugHardwareDeviceType::KeyboardAndMouse) == static_cast<uint8>(EHardwareDevicePrimaryType::KeyboardAndMouse)
		&& static_cast<uint8>(EInputDebugHardwareDeviceType::Gamepad) == static_cast<uint8>(EHardwareDevicePrimaryType::Gamepad)
		&& static_cast<uint8>(EInputDebugHardwareDeviceType::Touch) == static_cast<uint8>(EHardwareDevicePrimaryType::Touch)
		&& static_cast<uint8>(EInputDebugHardwareDeviceType::MotionTracking) == static_cast<uint8>(EHardwareDevicePrimaryType::MotionTracking)
		&& static_cast<uint8>(EInputDebugHardwareDeviceType::RacingWheel) == static_cast<uint8>(EHardwareDevicePrimaryType::RacingWheel)
		&& static_cast<uint8>(EInputDebugHardwareDeviceType::FlightStick) == static_cast<uint8>(EHardwareDevicePrimaryType::FlightStick)
		&& static_cast<uint8>(EInputDebugHardwareDeviceType::Camera) == static_cast<uint8>(EHardwareDevicePrimaryType::Camera)
		&& static_cast<uint8>(EInputDebugHardwareDeviceType::Instrument) == static_cast<uint8>(EHardwareDevicePrimaryType::Instrument)
		&& static_cast<uint8>(EInputDebugHardwareDeviceType::CustomTypeA) == static_cast<uint8>(EHardwareDevicePrimaryType::CustomTypeA)
		&& static_cast<uint8>(EInputDebugHardwareDeviceType::CustomTypeB) == static_cast<uint8>(EHardwareDevicePrimaryType::CustomTypeB)
		&& static_cast<uint8>(EInputDebugHardwareDeviceType::CustomTypeC) == static_cast<uint8>(EHardwareDevicePrimaryType::CustomTypeC)
		&& static_cast<uint8>(EInputDebugHardwareDeviceType::CustomTypeD) == static_cast<uint8>(EHardwareDevicePrimaryType::CustomTypeD),
		"EInputDebugHardwareDeviceType must mirror EHardwareDevicePrimaryType");

	// Worlds whose player controllers are exposed to debugger tools.
	static bool IsDebuggableWorld(const FWorldContext& Context)
	{
		return (Context.WorldType == EWorldType::Game || Context.WorldType == EWorldType::PIE) && Context.World() != nullptr;
	}

	template <typename CallableType>
	static void ForEachDebuggablePlayerController(CallableType&& Callable)
	{
		if (!GEngine)
		{
			return;
		}

		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (!IsDebuggableWorld(Context))
			{
				continue;
			}

			UWorld* World = Context.World();
			for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
			{
				if (APlayerController* PC = It->Get())
				{
					Callable(Context, PC);
				}
			}
		}
	}

	static uint32 HashCombineString(uint32 Hash, const FString& Value)
	{
		return HashCombine(Hash, GetTypeHash(Value));
	}
}

void BuildPlayerControllerList(TArray<FInputDebugPlayerControllerInfo>& OutControllers)
{
	OutControllers.Reset();

	Private::ForEachDebuggablePlayerController([&OutControllers](const FWorldContext& Context, APlayerController* PC)
	{
		FInputDebugPlayerControllerInfo& Info = OutControllers.AddDefaulted_GetRef();
		Info.PlayerControllerId = static_cast<int32>(PC->GetUniqueID());
		Info.DisplayName        = PC->GetName();
		Info.WorldName          = Context.World()->GetMapName();
		Info.PIEInstance        = (Context.WorldType == EWorldType::PIE) ? Context.PIEInstance : INDEX_NONE;
		Info.bIsLocalController = PC->IsLocalController();
		Info.PlatformUserId     = PC->GetPlatformUserId().GetInternalId();
	});
}

APlayerController* ResolvePlayerController(int32 PlayerControllerId)
{
	APlayerController* Result = nullptr;

	Private::ForEachDebuggablePlayerController([PlayerControllerId, &Result](const FWorldContext& Context, APlayerController* PC)
	{
		if (Result)
		{
			return;
		}

		if (PlayerControllerId == INDEX_NONE)
		{
			if (PC->IsLocalController())
			{
				Result = PC;
			}
		}
		else if (static_cast<int32>(PC->GetUniqueID()) == PlayerControllerId)
		{
			Result = PC;
		}
	});

	return Result;
}

void BuildEnhancedInputSnapshot(APlayerController* PC, FPlayerInputDebuggerEnhancedInputSnapshot& OutSnapshot)
{
	OutSnapshot = FPlayerInputDebuggerEnhancedInputSnapshot();
	OutSnapshot.PlayerControllerId = PC ? static_cast<int32>(PC->GetUniqueID()) : INDEX_NONE;

	ULocalPlayer* LocalPlayer = PC ? PC->GetLocalPlayer() : nullptr;
	UEnhancedInputLocalPlayerSubsystem* Subsystem = LocalPlayer
		? LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
	UEnhancedPlayerInput* PlayerInput = Subsystem ? Subsystem->GetPlayerInput() : nullptr;

	OutSnapshot.bSubsystemAvailable = (PlayerInput != nullptr);
	if (!PlayerInput)
	{
		return;
	}

	// Collect applied contexts and sort by priority, highest first.
	TArray<TPair<UInputMappingContext*, int32>> SortedContexts;
	for (TObjectIterator<UInputMappingContext> ContextIt; ContextIt; ++ContextIt)
	{
		UInputMappingContext* IMC = *ContextIt;
		int32 Priority = -1;
		if (IMC && Subsystem->HasMappingContext(IMC, Priority))
		{
			SortedContexts.Emplace(IMC, Priority);
		}
	}
	SortedContexts.Sort([](const TPair<UInputMappingContext*, int32>& A, const TPair<UInputMappingContext*, int32>& B)
	{
		return A.Value > B.Value;
	});

	for (const TPair<UInputMappingContext*, int32>& ContextPair : SortedContexts)
	{
		UInputMappingContext* IMC = ContextPair.Key;
		const int32 ContextIndex = OutSnapshot.Contexts.Num();

		FInputDebugMappingContextRow& ContextRow = OutSnapshot.Contexts.AddDefaulted_GetRef();
		ContextRow.ContextName      = IMC->GetName();
		ContextRow.ContextAssetPath = FSoftObjectPath(IMC);
		ContextRow.Priority         = ContextPair.Value;

		const EMappingContextInputModeFilterOptions FilterOptions = IMC->GetInputModeFilterOptions();
		ContextRow.FilterOptions          = static_cast<EInputDebugMappingContextFilterOptions>(FilterOptions);
		ContextRow.RegTrackingMode        = static_cast<EInputDebugRegistrationTrackingMode>(IMC->GetRegistrationTrackingMode());
		ContextRow.bShouldApplyModeFilter = IMC->ShouldFilterMappingByInputMode();

		if (FilterOptions == EMappingContextInputModeFilterOptions::UseCustomQuery)
		{
			const FGameplayTagQuery Query = IMC->GetInputModeQuery();
			ContextRow.ModeQueryText = Query.IsEmpty() ? TEXT("(empty)") : Query.GetDescription();
		}
		else if (FilterOptions == EMappingContextInputModeFilterOptions::UseProjectDefaultQuery)
		{
			ContextRow.ModeQueryText = TEXT("(project default)");
		}

		if (ContextRow.bShouldApplyModeFilter)
		{
			ContextRow.bPassesModeFilter = IMC->GetInputModeQuery().Matches(Subsystem->GetInputMode());
		}

		// Action rows, sorted by name within the context.
		const int32 FirstActionIndex = OutSnapshot.Actions.Num();
		for (const FEnhancedActionKeyMapping& Mapping : IMC->GetMappings())
		{
			if (!Mapping.Action)
			{
				continue;
			}

			FInputDebugActionRow& ActionRow = OutSnapshot.Actions.AddDefaulted_GetRef();
			ActionRow.ActionName         = Mapping.Action->GetName();
			ActionRow.ActionAssetPath    = FSoftObjectPath(Mapping.Action.Get());
			ActionRow.OwningContextIndex = ContextIndex;
			ActionRow.BoundKey           = Mapping.Key;

			if (const FInputActionInstance* Instance = PlayerInput->FindActionInstanceData(Mapping.Action))
			{
				ActionRow.TriggerEvent = static_cast<EInputDebugTriggerEvent>(Instance->GetTriggerEvent());
				ActionRow.ValueText    = Instance->GetValue().ToString();
			}
			else
			{
				ActionRow.ValueText = TEXT("-");
			}
		}

		TArrayView<FInputDebugActionRow> ContextActions(
			OutSnapshot.Actions.GetData() + FirstActionIndex, OutSnapshot.Actions.Num() - FirstActionIndex);
		Algo::Sort(ContextActions, [](const FInputDebugActionRow& A, const FInputDebugActionRow& B)
		{
			return A.ActionName < B.ActionName;
		});
	}

	if (UEnhancedInputUserSettings* UserSettings = Subsystem->GetUserSettings())
	{
		OutSnapshot.KeyProfile.bUserSettingsAvailable = true;
		OutSnapshot.KeyProfile.ActiveProfileId        = UserSettings->GetActiveKeyProfileId();
	}
}

void BuildGlobalSnapshot(APlayerController* PC, FPlayerInputDebuggerGlobalSnapshot& OutSnapshot)
{
	OutSnapshot = FPlayerInputDebuggerGlobalSnapshot();
	OutSnapshot.PlayerControllerId = PC ? static_cast<int32>(PC->GetUniqueID()) : INDEX_NONE;

	if (FSlateApplication::IsInitialized())
	{
		if (const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetUserFocusedWidget(0))
		{
			OutSnapshot.FocusedWidgetType = Focused->GetType().ToString();
		}
	}

	if (!PC)
	{
		return;
	}

#if UE_ENABLE_DEBUG_DRAWING
	OutSnapshot.InputModeText = PC->GetCurrentInputModeDebugString();
#endif

	ULocalPlayer* LocalPlayer = PC->GetLocalPlayer();
	if (LocalPlayer)
	{
		if (UEnhancedInputLocalPlayerSubsystem* Subsystem = LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
		{
			OutSnapshot.EnhancedInputModeText = Subsystem->GetInputMode().ToString();
		}

		if (UGameViewportClient* ViewportClient = LocalPlayer->ViewportClient)
		{
			OutSnapshot.MouseLockModeText    = UEnum::GetDisplayValueAsText(ViewportClient->GetMouseLockMode()).ToString();
			OutSnapshot.MouseCaptureModeText = UEnum::GetDisplayValueAsText(ViewportClient->GetMouseCaptureMode()).ToString();

			FVector2D MousePosition(EForceInit::ForceInitToZero);
			OutSnapshot.bMousePositionValid = ViewportClient->GetMousePosition(MousePosition);
			OutSnapshot.MousePosition = MousePosition;
		}

		if (UCommonInputSubsystem* CommonInput = LocalPlayer->GetSubsystem<UCommonInputSubsystem>())
		{
			OutSnapshot.CommonInputTypeText = UEnum::GetDisplayValueAsText(CommonInput->GetCurrentInputType()).ToString();
			const FName GamepadName = CommonInput->GetCurrentGamepadName();
			OutSnapshot.GamepadName = GamepadName.IsNone() ? FString() : GamepadName.ToString();
		}

		if (UCommonUIActionRouterBase* Router = LocalPlayer->GetSubsystem<UCommonUIActionRouterBase>())
		{
			OutSnapshot.CommonUIInputModeText = UEnum::GetDisplayValueAsText(Router->GetActiveInputMode()).ToString();
			if (const TOptional<FUIInputConfig>& InputConfig = Router->GetActiveInputConfigDebug())
			{
				OutSnapshot.ActiveInputConfigText = InputConfig->ToString();
			}
		}
	}

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	for (const TWeakObjectPtr<const UInputComponent>& WeakComponent : PC->Debug_GetMostRecentInputStack())
	{
		if (const UInputComponent* Component = WeakComponent.Get())
		{
			FInputDebugStackRow& Row = OutSnapshot.InputComponentStack.AddDefaulted_GetRef();
			Row.Priority             = Component->Priority;
			Row.ComponentName        = Component->GetName();
			Row.bIsBlockingComponent = Component->bBlockInput;

			if (const AActor* Owner = Component->GetOwner())
			{
				Row.OwnerName = Owner->GetActorNameOrLabel();
			}
			else if (const UObject* Outer = Component->GetOuter())
			{
				Row.OwnerName = Outer->GetName();
			}
		}
	}
#endif // !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
}

void FillDeviceSnapshotPlatformInfo(FPlayerInputDebuggerDeviceSnapshot& OutSnapshot)
{
	if (const UInputPlatformSettings* PlatformSettings = UInputPlatformSettings::Get())
	{
		OutSnapshot.DeviceMappingPolicyText = UEnum::GetDisplayValueAsText(PlatformSettings->DeviceMappingPolicy).ToString();
	}

	OutSnapshot.AvailableHardwareDevices.Reset();
	for (const FHardwareDeviceIdentifier& HardwareId : GetKnownHardwareDeviceIdentifiers())
	{
		FInputDebugHardwareDeviceOption& Option = OutSnapshot.AvailableHardwareDevices.AddDefaulted_GetRef();
		Option.InputClassName               = HardwareId.InputClassName;
		Option.HardwareDeviceIdentifierName = HardwareId.HardwareDeviceIdentifier;
	}
}

TArray<FHardwareDeviceIdentifier> GetKnownHardwareDeviceIdentifiers()
{
#if WITH_EDITOR
	return UInputPlatformSettings::GetAllHardwareDeviceIdentifiers();
#else
	if (const UInputPlatformSettings* PlatformSettings = UInputPlatformSettings::Get())
	{
		return PlatformSettings->GetHardwareDevices();
	}
	return TArray<FHardwareDeviceIdentifier>();
#endif // WITH_EDITOR
}

EInputDebugHardwareDeviceType ConvertHardwareDeviceType(EHardwareDevicePrimaryType Type)
{
	return static_cast<EInputDebugHardwareDeviceType>(Type);
}

EInputDebugDeviceConnectionState ConvertConnectionState(EInputDeviceConnectionState State)
{
	return static_cast<EInputDebugDeviceConnectionState>(State);
}

uint32 HashEnhancedInputSnapshot(const FPlayerInputDebuggerEnhancedInputSnapshot& Snapshot)
{
	using namespace Private;

	uint32 Hash = HashCombine(GetTypeHash(Snapshot.PlayerControllerId), GetTypeHash(Snapshot.bSubsystemAvailable));

	for (const FInputDebugMappingContextRow& Context : Snapshot.Contexts)
	{
		Hash = HashCombineString(Hash, Context.ContextName);
		Hash = HashCombine(Hash, GetTypeHash(Context.Priority));
		Hash = HashCombine(Hash, GetTypeHash(static_cast<uint8>(Context.FilterOptions)));
		Hash = HashCombine(Hash, GetTypeHash(static_cast<uint8>(Context.RegTrackingMode)));
		Hash = HashCombineString(Hash, Context.ModeQueryText);
		Hash = HashCombine(Hash, GetTypeHash(Context.bShouldApplyModeFilter));
		Hash = HashCombine(Hash, GetTypeHash(Context.bPassesModeFilter));
	}

	for (const FInputDebugActionRow& Action : Snapshot.Actions)
	{
		Hash = HashCombineString(Hash, Action.ActionName);
		Hash = HashCombine(Hash, GetTypeHash(Action.OwningContextIndex));
		Hash = HashCombine(Hash, GetTypeHash(Action.BoundKey));
		Hash = HashCombine(Hash, GetTypeHash(static_cast<uint8>(Action.TriggerEvent)));
		Hash = HashCombineString(Hash, Action.ValueText);
	}

	Hash = HashCombineString(Hash, Snapshot.KeyProfile.ActiveProfileId);
	Hash = HashCombine(Hash, GetTypeHash(Snapshot.KeyProfile.bUserSettingsAvailable));

	return Hash;
}

uint32 HashGlobalSnapshot(const FPlayerInputDebuggerGlobalSnapshot& Snapshot)
{
	using namespace Private;

	uint32 Hash = GetTypeHash(Snapshot.PlayerControllerId);
	Hash = HashCombineString(Hash, Snapshot.FocusedWidgetType);
	Hash = HashCombineString(Hash, Snapshot.InputModeText);
	Hash = HashCombineString(Hash, Snapshot.EnhancedInputModeText);
	Hash = HashCombineString(Hash, Snapshot.MouseLockModeText);
	Hash = HashCombineString(Hash, Snapshot.MouseCaptureModeText);
	Hash = HashCombine(Hash, GetTypeHash(Snapshot.bMousePositionValid));
	Hash = HashCombine(Hash, GetTypeHash(Snapshot.MousePosition));
	Hash = HashCombineString(Hash, Snapshot.CommonInputTypeText);
	Hash = HashCombineString(Hash, Snapshot.GamepadName);
	Hash = HashCombineString(Hash, Snapshot.CommonUIInputModeText);
	Hash = HashCombineString(Hash, Snapshot.ActiveInputConfigText);

	for (const FInputDebugStackRow& Row : Snapshot.InputComponentStack)
	{
		Hash = HashCombine(Hash, GetTypeHash(Row.Priority));
		Hash = HashCombineString(Hash, Row.ComponentName);
		Hash = HashCombineString(Hash, Row.OwnerName);
		Hash = HashCombine(Hash, GetTypeHash(Row.bIsBlockingComponent));
	}

	return Hash;
}

} // namespace UE::PlayerInputDebugger
