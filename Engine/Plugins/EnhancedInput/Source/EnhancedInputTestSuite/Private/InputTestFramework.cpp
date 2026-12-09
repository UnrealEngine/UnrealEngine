// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputTestFramework.h"

#include "Engine/Level.h"
#include "Engine/World.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputDeveloperSettings.h"
#include "GameFramework/PlayerController.h"
#include "InputMappingContext.h"
#include "InputTriggers.h"
#include "Misc/AutomationTest.h"
#include "UserSettings/EnhancedInputUserSettings.h"
#include "NativeGameplayTags.h"

#if WITH_EDITOR
#include "Tests/AutomationEditorCommon.h"
#else
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(InputTestFramework)

int32 UInputBindingTarget::NextCallOrder = 0;

void UMockedEnhancedInputSubsystem::Init(const UControllablePlayer& PlayerData)
{
	PlayerInput = PlayerData.PlayerInput;
	UserSettings = PlayerData.UserSettings;
	InitializeUserSettings();
}

UEnhancedInputUserSettings* UMockedEnhancedInputSubsystem::GetUserSettings() const
{
	return UserSettings.Get();
}

void UMockedEnhancedInputSubsystem::InitializeUserSettings()
{
	ULocalPlayer* LP = PlayerInput->GetOwningLocalPlayer();
	
	UserSettings->Initialize(LP);
	UserSettings->ApplySettings();
}

void UMockInputUserSettings::Initialize(ULocalPlayer* LP)
{
	// Create a default key mapping profile in the case where one doesn't exist
	if (!GetActiveKeyProfile())
	{
		const FString Profile_Default_Requested_ID = TEXT("input.test.profile.default");

		FPlayerMappableKeyProfileCreationArgs Args = {};
		Args.bSetAsCurrentProfile = true;
		Args.ProfileStringIdentifier = Profile_Default_Requested_ID;
	
		CreateNewKeyProfile(Args);
	}
}

UWorld* AnEmptyWorld()
{
#if WITH_EDITOR && WITH_AUTOMATION_TESTS
	return FAutomationEditorCommonUtils::CreateNewMap();
#elif WITH_AUTOMATION_TESTS
	// Standalone test programs (e.g. EnhancedInputTests) have no editor map facilities. The input
	// tests only need the world as an outer with a persistent level for the test player controller
	// and never tick or render it, so skip world initialization entirely - this also avoids creating
	// world subsystems that would otherwise be torn down uncleanly at exit.
	const FName WorldName = MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("EnhancedInputTestWorld"));
	const UWorld::InitializationValues IVS = UWorld::InitializationValues()
		.InitializeScenes(false)
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(false)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.CreateFXSystem(false)
		.SetTransactional(false);
	return UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, WorldName, GetTransientPackage(), /*bAddToRoot*/ true, SP_NumPlatforms, &IVS, /*bInSkipInitWorld*/ true);
#else
	return nullptr;
#endif
}

UControllablePlayer& AControllablePlayer(UWorld* World, TSubclassOf<UEnhancedPlayerInput> PlayerInputClass)
{
	EKeys::Initialize();

	UControllablePlayer* PlayerData = NewObject<UControllablePlayer>(World);

	PlayerData->Player = NewObject<APlayerController>(World->GetCurrentLevel());
	PlayerData->Player->InputComponent = NewObject<UEnhancedInputComponent>(PlayerData->Player);
	PlayerData->Player->PlayerInput = NewObject<UEnhancedPlayerInput>(PlayerData->Player, PlayerInputClass ? PlayerInputClass.Get() : UEnhancedPlayerInput::StaticClass());
	PlayerData->PlayerInput = Cast<UEnhancedPlayerInput>(PlayerData->Player->PlayerInput);
	PlayerData->InputComponent = Cast<UEnhancedInputComponent>(PlayerData->Player->InputComponent);
	PlayerData->Player->InitInputSystem();
	PlayerData->UserSettings = NewObject<UMockInputUserSettings>(GetTransientPackage(), UMockInputUserSettings::StaticClass());

	PlayerData->Subsystem = NewObject<UMockedEnhancedInputSubsystem>(PlayerData->Player);
	PlayerData->Subsystem->Init(*PlayerData);

	check(PlayerData->IsValid());

	return *PlayerData;
}

UInputMappingContext* AnInputContextIsAppliedToAPlayer(UControllablePlayer& PlayerData, FName ContextName, int32 WithPriority)
{
	UInputMappingContext* Context = PlayerData.InputContext.Emplace(ContextName, NewObject<UTestInputMappingContext>(PlayerData.Player, ContextName));
	PlayerData.Subsystem->AddMappingContext(Context, WithPriority);
	return Context;
}

UInputMappingContext* AnInputContextWithTrackingModeIsAppliedToAPlayer(UControllablePlayer& PlayerData, FName ContextName, int32 WithPriority, EMappingContextRegistrationTrackingMode TrackingMode)
{
	// IMC Extension that allows simulating a user setting a tracking mode in the editor
	class UInputMappingContextWithTrackingSetter : public UInputMappingContext
	{
	public:
		void SetTrackingMode(EMappingContextRegistrationTrackingMode InTrackingMode)
		{
			RegistrationTrackingMode = InTrackingMode;
		}
	};
	
	UInputMappingContextWithTrackingSetter* Context = NewObject<UInputMappingContextWithTrackingSetter>(PlayerData.Player, ContextName);
	Context->SetTrackingMode(TrackingMode);
	PlayerData.InputContext.Emplace(ContextName, Context);
	PlayerData.Subsystem->AddMappingContext(Context, WithPriority);
	return Context;
}

UInputMappingContext* AnInputContextIsReappliedToAPlayer(UControllablePlayer& PlayerData, FName ContextName, int32 WithPriority)
{
	UInputMappingContext* Context = PlayerData.InputContext.FindRef(ContextName);
	if (ensureMsgf(Context, TEXT("For an IMC to be reapplied, it must already exist")))
	{
		PlayerData.Subsystem->AddMappingContext(Context, WithPriority);
	}
	return Context;
}

UInputMappingContext* AnInputContextIsRemovedFromAPlayer(UControllablePlayer& PlayerData, FName ContextName)
{
	UInputMappingContext* Context = PlayerData.InputContext.FindRef(ContextName);
	if (ensureMsgf(Context, TEXT("For an IMC to be removed, it must already exist")))
	{
		PlayerData.Subsystem->RemoveMappingContext(Context);
	}
	return Context;
}

UInputAction* AnInputAction(UControllablePlayer& PlayerData, FName ActionName, EInputActionValueType ValueType)
{
	UTestMappableKeysAction* Action = NewObject<UTestMappableKeysAction>(PlayerData.Player, ActionName);
	Action->ValueType = ValueType;
	Action->SetPlayerMappableKeyOptions(ActionName);
	
	return PlayerData.InputAction.Emplace(ActionName, Action);
}

void ControlMappingsAreRebuilt(UControllablePlayer& PlayerData)
{
	FInputTestHelper::ResetActionInstanceData(PlayerData);
	FModifyContextOptions Options;
	Options.bForceImmediately = true;
	PlayerData.Subsystem->RequestRebuildControlMappings(Options);
}

FEnhancedActionKeyMapping& AnActionIsMappedToAKey(UControllablePlayer& PlayerData, FName ContextName, FName ActionName, FKey Key)
{
	UInputMappingContext* Context = FInputTestHelper::FindContext(PlayerData, ContextName);
	UInputAction* Action = FInputTestHelper::FindAction(PlayerData, ActionName);
	if(Context && Action)
	{
		// Bind action to the binding targets so we can check if they were called correctly, but only the first time we bind the action!
		bool bAlreadyBound = false;
		PlayerData.MappedActionListeners.Add(Action, &bAlreadyBound);
		if (!bAlreadyBound)
		{
			FBindingTargets& BindingTargets = PlayerData.BindingTargets.Emplace(ActionName, FBindingTargets(PlayerData.Player));

			PlayerData.InputComponent->BindAction(Action, ETriggerEvent::Started, BindingTargets.Started.Get(), &UInputBindingTarget::MappingListener);
			PlayerData.InputComponent->BindAction(Action, ETriggerEvent::Ongoing, BindingTargets.Ongoing.Get(), &UInputBindingTarget::MappingListener);
			PlayerData.InputComponent->BindAction(Action, ETriggerEvent::Canceled, BindingTargets.Canceled.Get(), &UInputBindingTarget::MappingListener);
			PlayerData.InputComponent->BindAction(Action, ETriggerEvent::Completed, BindingTargets.Completed.Get(), &UInputBindingTarget::MappingListener);
			PlayerData.InputComponent->BindAction(Action, ETriggerEvent::Triggered, BindingTargets.Triggered.Get(), &UInputBindingTarget::MappingListener);
		}

		// Initialise mapping in context
		Context->MapKey(Action, Key);

		// Generate a live mapping on the player
		ControlMappingsAreRebuilt(PlayerData);
		if (FEnhancedActionKeyMapping* Mapping = FInputTestHelper::FindLiveActionMapping(PlayerData, ActionName, Key))
		{
			return *Mapping;
		}
	}

	// TODO: Error here.
	static FEnhancedActionKeyMapping NullMapping;
	return NullMapping;
}

UInputModifier* AModifierIsAppliedToAnAction(UControllablePlayer& PlayerData, class UInputModifier* Modifier, FName ActionName)
{
	if (UInputAction* Action = FInputTestHelper::FindAction(PlayerData, ActionName))
	{
		Action->Modifiers.Add(Modifier);

		// Control mapping rebuild required to recalculate modifier default values
		// TODO: This will be an issue for run time modification of modifiers
		ControlMappingsAreRebuilt(PlayerData);
		if(FInputTestHelper::HasActionData(PlayerData, ActionName))
		{
			const TArray<UInputModifier*>& TestModifiers = FInputTestHelper::GetActionData(PlayerData, ActionName).GetModifiers();
			// If the action hasn't been mapped to yet we can't get a valid instance. TODO: assert?
			if(ensure(!TestModifiers.IsEmpty()))
			{
				return TestModifiers.Last();
			}
		}
	}
	return nullptr;
}

UInputModifier* AModifierIsAppliedToAnActionMapping(UControllablePlayer& PlayerData, class UInputModifier* Modifier, FName ContextName, FName ActionName, FKey Key)
{
	if (UInputMappingContext* Context = FInputTestHelper::FindContext(PlayerData, ContextName))
	{
		TArray<FEnhancedActionKeyMapping>::SizeType MappingIdx = Context->GetMappings().IndexOfByPredicate(
			[&ActionName, &Key](const FEnhancedActionKeyMapping& Mapping) {
				return Mapping.Action->GetFName() == ActionName && Mapping.Key == Key;
			});
		if (MappingIdx != INDEX_NONE)
		{
			Context->GetMapping(MappingIdx).Modifiers.Add(Modifier);

			// Control mapping rebuild required to recalculate modifier default values
			ControlMappingsAreRebuilt(PlayerData);	// Generate the live mapping instance for this key
			if (FEnhancedActionKeyMapping* LiveMapping = FInputTestHelper::FindLiveActionMapping(PlayerData, ActionName, Key))
			{
				return !LiveMapping->Modifiers.IsEmpty() ? LiveMapping->Modifiers.Last() : nullptr;
			}
		}
	}
	return nullptr;
}

UInputTrigger* ATriggerIsAppliedToAnAction(UControllablePlayer& PlayerData, class UInputTrigger* Trigger, FName ActionName)
{
	if (UInputAction* Action = FInputTestHelper::FindAction(PlayerData, ActionName))
	{
		Action->Triggers.Add(Trigger);
		ControlMappingsAreRebuilt(PlayerData);
		if(FInputTestHelper::HasActionData(PlayerData, ActionName))
		{
			const FInputActionInstance& ActionInstance = FInputTestHelper::GetActionData(PlayerData, ActionName);
			const TArray<UInputTrigger*>& InstanceTriggers = ActionInstance.GetTriggers();
			// If the action hasn't been mapped to yet we can't get a valid instance. TODO: assert?
			if(ensure(!InstanceTriggers.IsEmpty()))
			{
				return InstanceTriggers.Last();
			}
		}
	}
	return nullptr;
}

UInputTrigger* ATriggerIsAppliedToAnActionMapping(UControllablePlayer& PlayerData, class UInputTrigger* Trigger, FName ContextName, FName ActionName, FKey Key)
{
	if (UInputMappingContext* Context = FInputTestHelper::FindContext(PlayerData, ContextName))
	{
		TArray<FEnhancedActionKeyMapping>::SizeType MappingIdx = Context->GetMappings().IndexOfByPredicate(
			[&ActionName, &Key](const FEnhancedActionKeyMapping& Mapping) {
				return Mapping.Action->GetFName() == ActionName && Mapping.Key == Key;
			});
		if (MappingIdx != INDEX_NONE)
		{
			Context->GetMapping(MappingIdx).Triggers.Add(Trigger);
			ControlMappingsAreRebuilt(PlayerData);	// Generate the live mapping instance for this key
			if (FEnhancedActionKeyMapping* LiveMapping = FInputTestHelper::FindLiveActionMapping(PlayerData, ActionName, Key))
			{
				return !LiveMapping->Triggers.IsEmpty() ? LiveMapping->Triggers.Last() : nullptr;
			}
		}
	}
	return nullptr;
}

void AKeyIsActuated(UControllablePlayer& PlayerData, FKey Key, float Delta)
{
	if (Key.IsAnalog())
	{
		PlayerData.Player->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Axis, Delta));
	}
	else
	{
		PlayerData.Player->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Pressed, 1.0f));
	}
}

void AKeyIsReleased(UControllablePlayer& PlayerData, FKey Key)
{
	if (Key.IsAnalog())
	{
		PlayerData.Player->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Axis, 0.0f));
	}
	else
	{
		PlayerData.Player->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Released, 0.0f));
	}
}

void AnInputIsInjected(UControllablePlayer& PlayerData, FName ActionName, FInputActionValue Value)
{
	if (UInputAction* Action = FInputTestHelper::FindAction(PlayerData, ActionName))
	{
		PlayerData.PlayerInput->InjectInputForAction(Action, Value);
	}
}

void InputIsTicked(UControllablePlayer& PlayerData, float Delta)
{
	// Reset any binding triggered state before the tick
	for (TPair<FName, FBindingTargets>& BindingPair : PlayerData.BindingTargets)
	{
		FBindingTargets& BindingTarget = BindingPair.Value;
		BindingTarget.Started->bTriggered = false;
		BindingTarget.Ongoing->bTriggered = false;
		BindingTarget.Canceled->bTriggered = false;
		BindingTarget.Completed->bTriggered = false;
		BindingTarget.Triggered->bTriggered = false;

		BindingTarget.Started->CallOrder = INDEX_NONE;
		BindingTarget.Ongoing->CallOrder = INDEX_NONE;
		BindingTarget.Canceled->CallOrder = INDEX_NONE;
		BindingTarget.Completed->CallOrder = INDEX_NONE;
		BindingTarget.Triggered->CallOrder = INDEX_NONE;
	}
	UInputBindingTarget::NextCallOrder = 0;

	PlayerData.Player->PlayerTick(Delta);
}

UInputMappingContext* FInputTestHelper::FindContext(UControllablePlayer& Data, FName ContextName)
{
	TObjectPtr<UInputMappingContext>* Context = Data.InputContext.Find(ContextName);
	return Context ? *Context : nullptr;
}

UInputAction* FInputTestHelper::FindAction(UControllablePlayer& Data, FName ActionName)
{
	TObjectPtr<UInputAction>* Action = Data.InputAction.Find(ActionName);
	return Action ? *Action : nullptr;
}

FEnhancedActionKeyMapping* FInputTestHelper::FindLiveActionMapping(UControllablePlayer& Data, FName ActionName, FKey Key)
{
	// TODO: Potential failure when two identical action/key mappings are applied (but with different modifiers/triggers)
	return Data.PlayerInput->EnhancedActionMappings.FindByPredicate([&ActionName, &Key](FEnhancedActionKeyMapping& Test) {
			return Test.Action->GetFName() == ActionName && Test.Key == Key;
		});
}

bool FInputTestHelper::HasActionData(UControllablePlayer& Data, FName ActionName)
{
	UInputAction* Action = FInputTestHelper::FindAction(Data, ActionName);
	return Action && Data.PlayerInput->ActionInstanceData.Find(Action) != nullptr;
}

void FInputTestHelper::ResetActionInstanceData(UControllablePlayer& Data)
{
	Data.PlayerInput->ActionInstanceData.Empty();
}

const FInputActionInstance& FInputTestHelper::GetActionData(UControllablePlayer& Data, FName ActionName)
{
	if(UInputAction* Action = FInputTestHelper::FindAction(Data, ActionName))
	{
		if (FInputActionInstance* EventData = Data.PlayerInput->ActionInstanceData.Find(Action))
		{
			return *EventData;
		}
	}

	static FInputActionInstance NoActionData;
	return NoActionData;
}

bool FInputTestHelper::HasAppliedInputMappingContext(UControllablePlayer& Data, FName ContextName)
{
	return Data.PlayerInput->GetAppliedInputContextData().Contains(FInputTestHelper::FindContext(Data, ContextName));
}

void FInputTestHelper::ApplyForcedInput(UControllablePlayer& Data, FKey Key, FInputActionValue Value)
{
	Data.Subsystem->ApplyForcedInput(Key, Value);
}

void FInputTestHelper::RemoveForcedInput(UControllablePlayer& Data, FKey Key)
{
	Data.Subsystem->RemoveForcedInput(Key);
}

void FInputTestHelper::TickForcedInput(UControllablePlayer& Data, float Delta)
{
	// In production FEnhancedInputModule::Tick drives this for every registered subsystem;
	// the mocked subsystem is not registered with the module, so tests tick it explicitly.
	Data.Subsystem->TickForcedInput(Delta);
}

void FInputTestHelper::ApplyForcedActionInput(UControllablePlayer& Data, FName ActionName, FInputActionValue Value)
{
	if (const UInputAction* Action = FindAction(Data, ActionName))
	{
		Data.Subsystem->ApplyForcedInput(Action, Value);
	}
}

void FInputTestHelper::RemoveForcedActionInput(UControllablePlayer& Data, FName ActionName)
{
	if (const UInputAction* Action = FindAction(Data, ActionName))
	{
		Data.Subsystem->RemoveForcedInput(Action);
	}
}

bool FInputTestHelper::IsKeyHandledByAction(UControllablePlayer& Data, FKey Key)
{
	return Data.PlayerInput->IsKeyHandledByAction(Key);
}

static const UInputBindingTarget* FindInputTestBindingTarget(UControllablePlayer& Data, FName ActionName, ETriggerEvent Event)
{
	const FBindingTargets* Targets = Data.BindingTargets.Find(ActionName);
	if (!Targets)
	{
		return nullptr;
	}

	switch (Event)
	{
	case ETriggerEvent::Started:
		return Targets->Started;
	case ETriggerEvent::Ongoing:
		return Targets->Ongoing;
	case ETriggerEvent::Canceled:
		return Targets->Canceled;
	case ETriggerEvent::Completed:
		return Targets->Completed;
	case ETriggerEvent::Triggered:
		return Targets->Triggered;
	default:
		return nullptr;
	}
}

float FInputTestHelper::GetEventElapsedTime(UControllablePlayer& Data, FName ActionName, ETriggerEvent Event)
{
	const UInputBindingTarget* Target = FindInputTestBindingTarget(Data, ActionName, Event);
	return Target ? Target->ElapsedTime : 0.f;
}

float FInputTestHelper::GetEventTriggeredTime(UControllablePlayer& Data, FName ActionName, ETriggerEvent Event)
{
	const UInputBindingTarget* Target = FindInputTestBindingTarget(Data, ActionName, Event);
	return Target ? Target->TriggeredTime : 0.f;
}

void ControlMappingsAreRebuiltPreservingState(UControllablePlayer& PlayerData, EInputMappingRebuildType RebuildType)
{
	FModifyContextOptions Options;
	Options.bForceImmediately = true;
	PlayerData.Subsystem->RequestRebuildControlMappings(Options, RebuildType);
}

void InputIsTickedRepeatedly(UControllablePlayer& PlayerData, int32 NumTicks, float Delta)
{
	for (int32 TickIndex = 0; TickIndex < NumTicks; ++TickIndex)
	{
		InputIsTicked(PlayerData, Delta);
	}
}

FScopedInputConsoleVariable::FScopedInputConsoleVariable(const TCHAR* Name, int32 Value)
	: Variable(IConsoleManager::Get().FindConsoleVariable(Name))
{
	if (Variable)
	{
		PreviousValue = Variable->GetString();
		PreviousSetBy = (EConsoleVariableFlags)(Variable->GetFlags() & ECVF_SetByMask);
		Variable->Set(Value, PreviousSetBy);
	}
}

FScopedInputConsoleVariable::~FScopedInputConsoleVariable()
{
	if (Variable)
	{
		Variable->Set(*PreviousValue, PreviousSetBy);
	}
}

FScopedEnhancedInputDeveloperSettings::FScopedEnhancedInputDeveloperSettings()
{
	const UEnhancedInputDeveloperSettings* Settings = GetDefault<UEnhancedInputDeveloperSettings>();
	bPreviousEnableUserSettings = Settings->bEnableUserSettings;
	bPreviousEnableInputModeFiltering = Settings->bEnableInputModeFiltering;
}

FScopedEnhancedInputDeveloperSettings::~FScopedEnhancedInputDeveloperSettings()
{
	UEnhancedInputDeveloperSettings* Settings = GetMutableDefault<UEnhancedInputDeveloperSettings>();
	Settings->bEnableUserSettings = bPreviousEnableUserSettings;
	Settings->bEnableInputModeFiltering = bPreviousEnableInputModeFiltering;
}

void FScopedEnhancedInputDeveloperSettings::SetEnableUserSettings(bool bValue)
{
	GetMutableDefault<UEnhancedInputDeveloperSettings>()->bEnableUserSettings = bValue;
}

void FScopedEnhancedInputDeveloperSettings::SetEnableInputModeFiltering(bool bValue)
{
	GetMutableDefault<UEnhancedInputDeveloperSettings>()->bEnableInputModeFiltering = bValue;
}
