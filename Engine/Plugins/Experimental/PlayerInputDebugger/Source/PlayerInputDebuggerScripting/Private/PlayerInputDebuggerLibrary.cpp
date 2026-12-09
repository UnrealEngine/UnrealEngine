// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayerInputDebuggerLibrary.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "IInputDebugSession.h"
#include "InputReplaySerialization.h"
#include "InputReplayService.h"
#include "InputReplayTypes.h"
#include "Logging/LogMacros.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PlayerInputDebuggerAnalysis.h"
#include "PlayerInputDebuggerModel.h"
#include "PlayerInputReplayConversion.h"
#include "Templates/Function.h"
#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayerInputDebuggerLibrary)

DEFINE_LOG_CATEGORY_STATIC(LogPlayerInputDebuggerScripting, Log, All);

static_assert(static_cast<uint8>(EInputDebugSessionState::Disconnected) == static_cast<uint8>(EPlayerInputDebuggerSessionState::Disconnected));
static_assert(static_cast<uint8>(EInputDebugSessionState::Connecting) == static_cast<uint8>(EPlayerInputDebuggerSessionState::Connecting));
static_assert(static_cast<uint8>(EInputDebugSessionState::Connected) == static_cast<uint8>(EPlayerInputDebuggerSessionState::Connected));
static_assert(static_cast<uint8>(EInputDebugSessionState::Lost) == static_cast<uint8>(EPlayerInputDebuggerSessionState::Lost));

namespace UE::PlayerInputDebugger::Scripting::Private
{
	static const TCHAR* ReplayFileExtension = TEXT(".jsonl");

	static IInputDebugSession* GetSession()
	{
		return FPlayerInputDebuggerModel::Get().GetSession().Get();
	}

	static FString& GetLastErrorStorage()
	{
		static FString LastError;
		return LastError;
	}

	static void SetLastError(FString Error)
	{
		GetLastErrorStorage() = MoveTemp(Error);
	}

	static void ClearLastError()
	{
		GetLastErrorStorage().Reset();
	}

	/** GetSession for calls that fail without one, so GetLastError can say why. */
	static IInputDebugSession* GetSessionOrSetError()
	{
		IInputDebugSession* Session = GetSession();
		if (Session)
		{
			ClearLastError();
		}
		else
		{
			SetLastError(TEXT("Not connected to an instance."));
		}
		return Session;
	}

	static FPlayerInputDebuggerInstanceInfo ToScriptInstance(const FPlayerInputDebuggerServicePong& Info, const bool bIsThisProcess)
	{
		FPlayerInputDebuggerInstanceInfo Out;
		Out.InstanceId = Info.InstanceId;
		Out.SessionId = Info.SessionId;
		Out.InstanceName = Info.InstanceName;
		Out.SessionName = Info.SessionName;
		Out.ProjectName = Info.ProjectName;
		Out.DeviceName = Info.DeviceName;
		Out.PlatformName = Info.PlatformName;
		Out.BuildConfiguration = Info.BuildConfiguration;
		Out.TargetType = Info.TargetType;
		Out.bIsEditor = Info.bIsEditor;
		Out.bIsThisProcess = bIsThisProcess;
		Out.EngineVersion = Info.EngineVersion;
		Out.NumPlayerControllers = Info.NumPlayerControllers;
		Out.bSupportsSlateEvents = (Info.CapabilityFlags & ECapability::SlateEvents) != 0;
		Out.bSupportsSlateRoutingEvents = (Info.CapabilityFlags & ECapability::SlateRoutingEvents) != 0;
		Out.bSupportsPlayerInputEvents = (Info.CapabilityFlags & ECapability::PlayerInputEvents) != 0;
		Out.bSupportsCommonUI = (Info.CapabilityFlags & ECapability::CommonUI) != 0;
		Out.bSupportsInputComponentStack = (Info.CapabilityFlags & ECapability::InputComponentStack) != 0;
		return Out;
	}

	static void SetEventFilterFlag(const uint32 Flag, const bool bSet)
	{
		FPlayerInputDebuggerModel& Model = FPlayerInputDebuggerModel::Get();
		const uint32 Flags = Model.GetEventFilterFlags();
		Model.SetEventFilterFlags(bSet ? (Flags | Flag) : (Flags & ~Flag));
	}

	static bool IsEventFilterFlagSet(const uint32 Flag)
	{
		return (FPlayerInputDebuggerModel::Get().GetEventFilterFlags() & Flag) != 0;
	}

	static FPlayerInputDebuggerCommandResult MakeResult(const bool bSuccess, FString Message)
	{
		if (bSuccess)
		{
			ClearLastError();
		}
		else
		{
			SetLastError(Message);
		}

		FPlayerInputDebuggerCommandResult Result;
		Result.bSuccess = bSuccess;
		Result.Message = MoveTemp(Message);
		return Result;
	}

	/** Splits "A, B" style class lists; empty entries are dropped. */
	static TArray<FString> ParseClassList(const FString& ClassList)
	{
		TArray<FString> Classes;
		ClassList.ParseIntoArray(Classes, TEXT(","), /*InCullEmpty*/ true);
		for (FString& Class : Classes)
		{
			Class.TrimStartAndEndInline();
		}
		Classes.RemoveAll([](const FString& Class) { return Class.IsEmpty(); });
		return Classes;
	}

	static FPlayerInputDebuggerEnhancedInputCommandRequest MakeEnhancedInputRequest(const EInputDebugEnhancedInputOperation Operation, const int32 PlayerControllerId)
	{
		FPlayerInputDebuggerEnhancedInputCommandRequest Request;
		Request.Operation = Operation;
		Request.PlayerControllerId = PlayerControllerId;
		return Request;
	}

	static void SetModifyContextOptions(FPlayerInputDebuggerEnhancedInputCommandRequest& Request, const bool bIgnoreAllPressedKeysUntilRelease, const bool bForceImmediately, const bool bNotifyUserSettings)
	{
		Request.bIgnoreAllPressedKeysUntilRelease = bIgnoreAllPressedKeysUntilRelease;
		Request.bForceImmediately                 = bForceImmediately;
		Request.bNotifyUserSettings               = bNotifyUserSettings;
	}

	static void SetInjection(FPlayerInputDebuggerEnhancedInputCommandRequest& Request, const FVector& Value, const FString& ModifierClasses, const FString& TriggerClasses)
	{
		Request.Value = Value;
		Request.ModifierClasses = ParseClassList(ModifierClasses);
		Request.TriggerClasses = ParseClassList(TriggerClasses);
	}

	/** Sends through the session, explaining an invalid id (no session, or an instance without the capability) in GetLastError. */
	static FGuid SendEnhancedInputRequest(FPlayerInputDebuggerEnhancedInputCommandRequest&& Request)
	{
		IInputDebugSession* Session = GetSessionOrSetError();
		if (!Session)
		{
			return FGuid();
		}

		const FGuid CommandId = Session->SendEnhancedInputCommand(MoveTemp(Request));
		if (!CommandId.IsValid())
		{
			SetLastError((Session->GetCapabilityFlags() & ECapability::EnhancedInputCommands)
				? TEXT("The session has no message endpoint.")
				: TEXT("The connected instance does not support Enhanced Input commands (older build)."));
		}
		return CommandId;
	}

	/**
	 * Same rule as FInputReplayService::ResolveRecordingPath, so a saved file
	 * plays under the same name: only bare names go to the recordings
	 * directory; a path with a separator is used as given.
	 */
	static FString ResolveReplayFilePathForWrite(const FString& FilePath)
	{
		const bool bBareName = !FilePath.Contains(TEXT("/")) && !FilePath.Contains(TEXT("\\"));
		FString Resolved = bBareName
			? FPaths::Combine(FInputReplayService::GetDefaultRecordingDirectory(), FilePath)
			: FilePath;
		if (FPaths::GetExtension(Resolved).IsEmpty())
		{
			Resolved += ReplayFileExtension;
		}
		return FPaths::ConvertRelativePathToFull(Resolved);
	}

	static FString ResolveReplayFilePathForRead(const FString& FilePath)
	{
		for (const FString& Candidate : { FilePath, FilePath + ReplayFileExtension })
		{
			if (FPaths::FileExists(Candidate))
			{
				return FPaths::ConvertRelativePathToFull(Candidate);
			}
		}
		return ResolveReplayFilePathForWrite(FilePath);
	}

	static FPlayerInputDebuggerCommandResult RunLocalReplayCommand(TFunctionRef<bool(FInputReplayService&, FString&)> Command)
	{
		if (!FInputReplayService::IsAvailable())
		{
			return MakeResult(false, TEXT("Input replay is not available in this process."));
		}

		FString Message;
		const bool bSuccess = Command(FInputReplayService::Get(), Message);
		return MakeResult(bSuccess, MoveTemp(Message));
	}

	/** The records stay owned by the event log, so use the result before the log changes. */
	static TArray<UE::PlayerInputDebugger::Analysis::FIndexedRecord> IndexEventLog()
	{
		const FPlayerInputDebuggerModel& Model = FPlayerInputDebuggerModel::Get();
		const TArray<TSharedPtr<const FInputDebugEventRecord>>& EventLog = Model.GetEventLog();
		const int64 FirstSequence = static_cast<int64>(Model.GetEventLogEndSequence()) - EventLog.Num();

		TArray<UE::PlayerInputDebugger::Analysis::FIndexedRecord> IndexedRecords;
		IndexedRecords.Reserve(EventLog.Num());
		for (int32 RecordIndex = 0; RecordIndex < EventLog.Num(); ++RecordIndex)
		{
			IndexedRecords.Add({ EventLog[RecordIndex].Get(), FirstSequence + RecordIndex });
		}
		return IndexedRecords;
	}

	static FPlayerInputDebuggerEnhancedInputSnapshot GetConnectedEnhancedInput()
	{
		const IInputDebugSession* Session = GetSession();
		return Session ? Session->GetEnhancedInput() : FPlayerInputDebuggerEnhancedInputSnapshot();
	}
}

// Instances and connection

TArray<FPlayerInputDebuggerInstanceInfo> UPlayerInputDebuggerLibrary::GetInstances()
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	TArray<FPlayerInputDebuggerInstanceInfo> Result;
	for (const FPlayerInputDebuggerInstance& Instance : FPlayerInputDebuggerModel::Get().GetInstances())
	{
		Result.Add(ToScriptInstance(Instance.Info, Instance.bIsThisProcess));
	}
	return Result;
}

void UPlayerInputDebuggerLibrary::RefreshInstances()
{
	FPlayerInputDebuggerModel::Get().RefreshInstances();
}

void UPlayerInputDebuggerLibrary::AddStaticEndpoint(const FString& Endpoint)
{
	FPlayerInputDebuggerModel::Get().AddStaticEndpoint(Endpoint);
}

bool UPlayerInputDebuggerLibrary::ConnectToInstance(const FGuid& InstanceId)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	if (!FPlayerInputDebuggerModel::Get().ConnectToInstance(InstanceId))
	{
		SetLastError(FPlayerInputDebuggerModel::Get().FindInstance(InstanceId)
			? FString::Printf(TEXT("Connecting to instance %s was superseded by a newer connection request."), *InstanceId.ToString())
			: FString::Printf(TEXT("Instance %s has not been discovered."), *InstanceId.ToString()));
		return false;
	}
	ClearLastError();
	return true;
}

bool UPlayerInputDebuggerLibrary::ConnectToLocalInstance()
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	if (!FPlayerInputDebuggerModel::Get().ConnectToLocalInstance())
	{
		const bool bDiscovered = FPlayerInputDebuggerModel::Get().GetInstances().ContainsByPredicate([](const FPlayerInputDebuggerInstance& Instance)
		{
			return Instance.bIsThisProcess;
		});
		SetLastError(bDiscovered
			? FString(TEXT("Connecting to this process's capture service was superseded by a newer connection request."))
			: FString(TEXT("This process's capture service has not been discovered yet.")));
		return false;
	}
	ClearLastError();
	return true;
}

void UPlayerInputDebuggerLibrary::Disconnect()
{
	FPlayerInputDebuggerModel::Get().Disconnect();
}

void UPlayerInputDebuggerLibrary::SetAutoConnectToLocalInstance(const bool bEnabled)
{
	FPlayerInputDebuggerModel::Get().SetAutoConnectToLocalInstance(bEnabled);
}

bool UPlayerInputDebuggerLibrary::IsAutoConnectToLocalInstanceEnabled()
{
	return FPlayerInputDebuggerModel::Get().IsAutoConnectToLocalInstanceEnabled();
}

bool UPlayerInputDebuggerLibrary::IsConnected()
{
	const EPlayerInputDebuggerSessionState State = GetSessionState();
	return State == EPlayerInputDebuggerSessionState::Connected || State == EPlayerInputDebuggerSessionState::Lost;
}

EPlayerInputDebuggerSessionState UPlayerInputDebuggerLibrary::GetSessionState()
{
	const IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSession();
	return Session ? static_cast<EPlayerInputDebuggerSessionState>(Session->GetState()) : EPlayerInputDebuggerSessionState::Disconnected;
}

FString UPlayerInputDebuggerLibrary::GetSessionStatusText()
{
	const IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSession();
	return Session ? Session->GetStatusText().ToString() : FString(TEXT("Not connected"));
}

bool UPlayerInputDebuggerLibrary::GetConnectedInstance(FPlayerInputDebuggerInstanceInfo& OutInstance)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	const FPlayerInputDebuggerModel& Model = FPlayerInputDebuggerModel::Get();
	const IInputDebugSession* Session = GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}

	const FPlayerInputDebuggerInstance* Instance = Model.FindInstance(Model.GetConnectedInstanceId());
	OutInstance = ToScriptInstance(Session->GetInstanceInfo(), Instance && Instance->bIsThisProcess);
	return true;
}

// Player controllers

TArray<FInputDebugPlayerControllerInfo> UPlayerInputDebuggerLibrary::GetPlayerControllers()
{
	const IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSession();
	return Session ? Session->GetPlayerControllers() : TArray<FInputDebugPlayerControllerInfo>();
}

void UPlayerInputDebuggerLibrary::SetTargetPlayerController(const int32 PlayerControllerId)
{
	FPlayerInputDebuggerModel::Get().SetTargetPlayerController(PlayerControllerId);
}

int32 UPlayerInputDebuggerLibrary::GetTargetPlayerController()
{
	return FPlayerInputDebuggerModel::Get().GetTargetPlayerController();
}

// Snapshots

bool UPlayerInputDebuggerLibrary::GetGlobalSnapshot(FPlayerInputDebuggerGlobalSnapshot& OutSnapshot)
{
	const IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}
	OutSnapshot = Session->GetGlobalInfo();
	return true;
}

TArray<FInputDebugStackRow> UPlayerInputDebuggerLibrary::GetInputComponentStack()
{
	const IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSession();
	return Session ? Session->GetGlobalInfo().InputComponentStack : TArray<FInputDebugStackRow>();
}

FString UPlayerInputDebuggerLibrary::GetFocusedWidgetType()
{
	const IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSession();
	return Session ? Session->GetGlobalInfo().FocusedWidgetType : FString();
}

bool UPlayerInputDebuggerLibrary::GetEnhancedInputSnapshot(FPlayerInputDebuggerEnhancedInputSnapshot& OutSnapshot)
{
	const IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}
	OutSnapshot = Session->GetEnhancedInput();
	return true;
}

bool UPlayerInputDebuggerLibrary::GetDeviceSnapshot(FPlayerInputDebuggerDeviceSnapshot& OutSnapshot)
{
	const IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}
	OutSnapshot = Session->GetDevices();
	return true;
}

int32 UPlayerInputDebuggerLibrary::GetCapabilityFlags()
{
	const IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSession();
	return Session ? static_cast<int32>(Session->GetCapabilityFlags()) : 0;
}

// Commands

bool UPlayerInputDebuggerLibrary::ExecuteConsoleCommand(const FString& Command)
{
	IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}
	Session->ExecuteConsoleCommand(Command);
	return true;
}

bool UPlayerInputDebuggerLibrary::SetSimulatedDeviceDescriptor(const int32 InputDeviceId, const FName InputClassName, const FName HardwareDeviceIdentifierName)
{
	IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}
	Session->SetSimulatedDeviceDescriptor(InputDeviceId, InputClassName, HardwareDeviceIdentifierName, false);
	return true;
}

bool UPlayerInputDebuggerLibrary::ClearSimulatedDeviceDescriptor(const int32 InputDeviceId)
{
	IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}
	Session->SetSimulatedDeviceDescriptor(InputDeviceId, NAME_None, NAME_None, true);
	return true;
}

bool UPlayerInputDebuggerLibrary::SetKeyProfile(const int32 PlayerControllerId, const FString& ProfileId)
{
	IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}
	Session->SetKeyProfile(PlayerControllerId, ProfileId, false);
	return true;
}

bool UPlayerInputDebuggerLibrary::ResetKeyProfile(const int32 PlayerControllerId)
{
	IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}
	Session->SetKeyProfile(PlayerControllerId, FString(), true);
	return true;
}

// Enhanced Input

FGuid UPlayerInputDebuggerLibrary::SendEnhancedInputCommand(const FPlayerInputDebuggerEnhancedInputCommandRequest& Request)
{
	return UE::PlayerInputDebugger::Scripting::Private::SendEnhancedInputRequest(FPlayerInputDebuggerEnhancedInputCommandRequest(Request));
}

bool UPlayerInputDebuggerLibrary::GetEnhancedInputCommandResponse(const FGuid& CommandId, FPlayerInputDebuggerEnhancedInputCommandResponse& OutResponse)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	const IInputDebugSession* Session = GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}
	if (Session->TryGetEnhancedInputCommandResponse(CommandId, OutResponse))
	{
		return true;
	}
	SetLastError(Session->IsEnhancedInputCommandPending(CommandId)
		? TEXT("The command has not been answered yet.")
		: TEXT("Unknown command id: never sent from this session, dropped by a disconnect, or older than the retained responses."));
	return false;
}

bool UPlayerInputDebuggerLibrary::IsEnhancedInputCommandPending(const FGuid& CommandId)
{
	const IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSession();
	return Session && Session->IsEnhancedInputCommandPending(CommandId);
}

FGuid UPlayerInputDebuggerLibrary::AddMappingContext(const FString& MappingContext, const int32 Priority, const int32 PlayerControllerId, const bool bIgnoreAllPressedKeysUntilRelease, const bool bForceImmediately, const bool bNotifyUserSettings)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	FPlayerInputDebuggerEnhancedInputCommandRequest Request = MakeEnhancedInputRequest(EInputDebugEnhancedInputOperation::AddMappingContext, PlayerControllerId);
	Request.MappingContext = MappingContext;
	Request.Priority = Priority;
	SetModifyContextOptions(Request, bIgnoreAllPressedKeysUntilRelease, bForceImmediately, bNotifyUserSettings);
	return SendEnhancedInputRequest(MoveTemp(Request));
}

FGuid UPlayerInputDebuggerLibrary::RemoveMappingContext(const FString& MappingContext, const int32 PlayerControllerId, const bool bIgnoreAllPressedKeysUntilRelease, const bool bForceImmediately, const bool bNotifyUserSettings)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	FPlayerInputDebuggerEnhancedInputCommandRequest Request = MakeEnhancedInputRequest(EInputDebugEnhancedInputOperation::RemoveMappingContext, PlayerControllerId);
	Request.MappingContext = MappingContext;
	SetModifyContextOptions(Request, bIgnoreAllPressedKeysUntilRelease, bForceImmediately, bNotifyUserSettings);
	return SendEnhancedInputRequest(MoveTemp(Request));
}

FGuid UPlayerInputDebuggerLibrary::ClearAllMappings(const int32 PlayerControllerId)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	return SendEnhancedInputRequest(MakeEnhancedInputRequest(EInputDebugEnhancedInputOperation::ClearAllMappings, PlayerControllerId));
}

FGuid UPlayerInputDebuggerLibrary::RequestRebuildControlMappings(const int32 PlayerControllerId, const EInputDebugMappingRebuildType RebuildType, const bool bIgnoreAllPressedKeysUntilRelease, const bool bForceImmediately, const bool bNotifyUserSettings)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	FPlayerInputDebuggerEnhancedInputCommandRequest Request = MakeEnhancedInputRequest(EInputDebugEnhancedInputOperation::RequestRebuildControlMappings, PlayerControllerId);
	Request.RebuildType = RebuildType;
	SetModifyContextOptions(Request, bIgnoreAllPressedKeysUntilRelease, bForceImmediately, bNotifyUserSettings);
	return SendEnhancedInputRequest(MoveTemp(Request));
}

FGuid UPlayerInputDebuggerLibrary::QueryHasMappingContext(const FString& MappingContext, const int32 PlayerControllerId)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	FPlayerInputDebuggerEnhancedInputCommandRequest Request = MakeEnhancedInputRequest(EInputDebugEnhancedInputOperation::HasMappingContext, PlayerControllerId);
	Request.MappingContext = MappingContext;
	return SendEnhancedInputRequest(MoveTemp(Request));
}

FGuid UPlayerInputDebuggerLibrary::QueryInputMode(const int32 PlayerControllerId)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	return SendEnhancedInputRequest(MakeEnhancedInputRequest(EInputDebugEnhancedInputOperation::GetInputMode, PlayerControllerId));
}

namespace UE::PlayerInputDebugger::Scripting::Private
{
	static FGuid SendInputModeRequest(const EInputDebugEnhancedInputOperation Operation, const TArray<FString>& Tags, const int32 PlayerControllerId, const bool bIgnoreAllPressedKeysUntilRelease, const bool bForceImmediately, const bool bNotifyUserSettings)
	{
		FPlayerInputDebuggerEnhancedInputCommandRequest Request = MakeEnhancedInputRequest(Operation, PlayerControllerId);
		Request.Tags = Tags;
		SetModifyContextOptions(Request, bIgnoreAllPressedKeysUntilRelease, bForceImmediately, bNotifyUserSettings);
		return SendEnhancedInputRequest(MoveTemp(Request));
	}

	static FGuid SendActionInjectionRequest(const EInputDebugEnhancedInputOperation Operation, const FString& InputAction, const FVector& Value, const int32 PlayerControllerId, const FString& ModifierClasses, const FString& TriggerClasses)
	{
		FPlayerInputDebuggerEnhancedInputCommandRequest Request = MakeEnhancedInputRequest(Operation, PlayerControllerId);
		Request.InputAction = InputAction;
		SetInjection(Request, Value, ModifierClasses, TriggerClasses);
		return SendEnhancedInputRequest(MoveTemp(Request));
	}

	static FGuid SendPlayerMappingInjectionRequest(const EInputDebugEnhancedInputOperation Operation, const FName MappingName, const FVector& Value, const int32 PlayerControllerId, const FString& ModifierClasses, const FString& TriggerClasses)
	{
		FPlayerInputDebuggerEnhancedInputCommandRequest Request = MakeEnhancedInputRequest(Operation, PlayerControllerId);
		Request.MappingName = MappingName;
		SetInjection(Request, Value, ModifierClasses, TriggerClasses);
		return SendEnhancedInputRequest(MoveTemp(Request));
	}
}

FGuid UPlayerInputDebuggerLibrary::SetInputMode(const TArray<FString>& Tags, const int32 PlayerControllerId, const bool bIgnoreAllPressedKeysUntilRelease, const bool bForceImmediately, const bool bNotifyUserSettings)
{
	return UE::PlayerInputDebugger::Scripting::Private::SendInputModeRequest(EInputDebugEnhancedInputOperation::SetInputMode, Tags, PlayerControllerId, bIgnoreAllPressedKeysUntilRelease, bForceImmediately, bNotifyUserSettings);
}

FGuid UPlayerInputDebuggerLibrary::AppendTagsToInputMode(const TArray<FString>& Tags, const int32 PlayerControllerId, const bool bIgnoreAllPressedKeysUntilRelease, const bool bForceImmediately, const bool bNotifyUserSettings)
{
	return UE::PlayerInputDebugger::Scripting::Private::SendInputModeRequest(EInputDebugEnhancedInputOperation::AppendTagsToInputMode, Tags, PlayerControllerId, bIgnoreAllPressedKeysUntilRelease, bForceImmediately, bNotifyUserSettings);
}

FGuid UPlayerInputDebuggerLibrary::RemoveTagsFromInputMode(const TArray<FString>& Tags, const int32 PlayerControllerId, const bool bIgnoreAllPressedKeysUntilRelease, const bool bForceImmediately, const bool bNotifyUserSettings)
{
	return UE::PlayerInputDebugger::Scripting::Private::SendInputModeRequest(EInputDebugEnhancedInputOperation::RemoveTagsFromInputMode, Tags, PlayerControllerId, bIgnoreAllPressedKeysUntilRelease, bForceImmediately, bNotifyUserSettings);
}

FGuid UPlayerInputDebuggerLibrary::InjectInputForAction(const FString& InputAction, const FVector Value, const int32 PlayerControllerId, const FString& ModifierClasses, const FString& TriggerClasses)
{
	return UE::PlayerInputDebugger::Scripting::Private::SendActionInjectionRequest(EInputDebugEnhancedInputOperation::InjectInputForAction, InputAction, Value, PlayerControllerId, ModifierClasses, TriggerClasses);
}

FGuid UPlayerInputDebuggerLibrary::InjectInputForPlayerMapping(const FName MappingName, const FVector Value, const int32 PlayerControllerId, const FString& ModifierClasses, const FString& TriggerClasses)
{
	return UE::PlayerInputDebugger::Scripting::Private::SendPlayerMappingInjectionRequest(EInputDebugEnhancedInputOperation::InjectInputForPlayerMapping, MappingName, Value, PlayerControllerId, ModifierClasses, TriggerClasses);
}

FGuid UPlayerInputDebuggerLibrary::StartContinuousInputInjectionForAction(const FString& InputAction, const FVector Value, const int32 PlayerControllerId, const FString& ModifierClasses, const FString& TriggerClasses)
{
	return UE::PlayerInputDebugger::Scripting::Private::SendActionInjectionRequest(EInputDebugEnhancedInputOperation::StartContinuousInputInjectionForAction, InputAction, Value, PlayerControllerId, ModifierClasses, TriggerClasses);
}

FGuid UPlayerInputDebuggerLibrary::StartContinuousInputInjectionForPlayerMapping(const FName MappingName, const FVector Value, const int32 PlayerControllerId, const FString& ModifierClasses, const FString& TriggerClasses)
{
	return UE::PlayerInputDebugger::Scripting::Private::SendPlayerMappingInjectionRequest(EInputDebugEnhancedInputOperation::StartContinuousInputInjectionForPlayerMapping, MappingName, Value, PlayerControllerId, ModifierClasses, TriggerClasses);
}

FGuid UPlayerInputDebuggerLibrary::UpdateValueOfContinuousInputInjectionForAction(const FString& InputAction, const FVector Value, const int32 PlayerControllerId)
{
	return UE::PlayerInputDebugger::Scripting::Private::SendActionInjectionRequest(EInputDebugEnhancedInputOperation::UpdateValueOfContinuousInputInjectionForAction, InputAction, Value, PlayerControllerId, FString(), FString());
}

FGuid UPlayerInputDebuggerLibrary::UpdateValueOfContinuousInputInjectionForPlayerMapping(const FName MappingName, const FVector Value, const int32 PlayerControllerId)
{
	return UE::PlayerInputDebugger::Scripting::Private::SendPlayerMappingInjectionRequest(EInputDebugEnhancedInputOperation::UpdateValueOfContinuousInputInjectionForPlayerMapping, MappingName, Value, PlayerControllerId, FString(), FString());
}

FGuid UPlayerInputDebuggerLibrary::StopContinuousInputInjectionForAction(const FString& InputAction, const int32 PlayerControllerId)
{
	return UE::PlayerInputDebugger::Scripting::Private::SendActionInjectionRequest(EInputDebugEnhancedInputOperation::StopContinuousInputInjectionForAction, InputAction, FVector::ZeroVector, PlayerControllerId, FString(), FString());
}

FGuid UPlayerInputDebuggerLibrary::StopContinuousInputInjectionForPlayerMapping(const FName MappingName, const int32 PlayerControllerId)
{
	return UE::PlayerInputDebugger::Scripting::Private::SendPlayerMappingInjectionRequest(EInputDebugEnhancedInputOperation::StopContinuousInputInjectionForPlayerMapping, MappingName, FVector::ZeroVector, PlayerControllerId, FString(), FString());
}

FGuid UPlayerInputDebuggerLibrary::QueryKeysMappedToAction(const FString& InputAction, const int32 PlayerControllerId)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	FPlayerInputDebuggerEnhancedInputCommandRequest Request = MakeEnhancedInputRequest(EInputDebugEnhancedInputOperation::QueryKeysMappedToAction, PlayerControllerId);
	Request.InputAction = InputAction;
	return SendEnhancedInputRequest(MoveTemp(Request));
}

FGuid UPlayerInputDebuggerLibrary::QueryMapKeyInActiveContextSet(const FString& MappingContext, const FString& InputAction, const FKey& Key, const int32 PlayerControllerId, const int32 BlockingIssueFlags)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	FPlayerInputDebuggerEnhancedInputCommandRequest Request = MakeEnhancedInputRequest(EInputDebugEnhancedInputOperation::QueryMapKeyInActiveContextSet, PlayerControllerId);
	Request.MappingContext = MappingContext;
	Request.InputAction = InputAction;
	Request.Key = Key;
	Request.BlockingIssueFlags = BlockingIssueFlags;
	return SendEnhancedInputRequest(MoveTemp(Request));
}

// Event log

TArray<FInputDebugEventRecord> UPlayerInputDebuggerLibrary::GetEventLog()
{
	const TArray<TSharedPtr<const FInputDebugEventRecord>>& EventLog = FPlayerInputDebuggerModel::Get().GetEventLog();

	TArray<FInputDebugEventRecord> Result;
	Result.Reserve(EventLog.Num());
	for (const TSharedPtr<const FInputDebugEventRecord>& Record : EventLog)
	{
		Result.Add(*Record);
	}
	return Result;
}

TArray<FInputDebugEventRecord> UPlayerInputDebuggerLibrary::GetEventLogSince(const int64 SinceSequence, int64& OutNextSequence, int32& OutDroppedCount)
{
	const FPlayerInputDebuggerModel& Model = FPlayerInputDebuggerModel::Get();
	const TArray<TSharedPtr<const FInputDebugEventRecord>>& EventLog = Model.GetEventLog();
	const int64 EndSequence = static_cast<int64>(Model.GetEventLogEndSequence());
	const int64 FirstSequence = EndSequence - EventLog.Num();

	const int64 Since = (SinceSequence < 0 || SinceSequence > EndSequence) ? 0 : SinceSequence;
	const int64 StartSequence = FMath::Max(Since, FirstSequence);

	OutNextSequence = EndSequence;
	OutDroppedCount = static_cast<int32>(StartSequence - Since);

	TArray<FInputDebugEventRecord> Result;
	Result.Reserve(static_cast<int32>(EndSequence - StartSequence));
	for (int32 Index = static_cast<int32>(StartSequence - FirstSequence); Index < EventLog.Num(); ++Index)
	{
		Result.Add(*EventLog[Index]);
	}
	return Result;
}

int64 UPlayerInputDebuggerLibrary::GetEventLogEndSequence()
{
	return static_cast<int64>(FPlayerInputDebuggerModel::Get().GetEventLogEndSequence());
}

void UPlayerInputDebuggerLibrary::ClearEventLog()
{
	FPlayerInputDebuggerModel::Get().ClearEventLog();
}

void UPlayerInputDebuggerLibrary::SetEventLogCapacity(const int32 Capacity)
{
	FPlayerInputDebuggerModel::Get().SetEventLogCapacity(Capacity);
}

int32 UPlayerInputDebuggerLibrary::GetEventLogCapacity()
{
	return FPlayerInputDebuggerModel::Get().GetEventLogCapacity();
}

void UPlayerInputDebuggerLibrary::SetIncludeMouseFocusEvents(const bool bInclude)
{
	UE::PlayerInputDebugger::Scripting::Private::SetEventFilterFlag(UE::PlayerInputDebugger::EEventFilter::IncludeMouseFocusEvents, bInclude);
}

bool UPlayerInputDebuggerLibrary::GetIncludeMouseFocusEvents()
{
	return UE::PlayerInputDebugger::Scripting::Private::IsEventFilterFlagSet(UE::PlayerInputDebugger::EEventFilter::IncludeMouseFocusEvents);
}

void UPlayerInputDebuggerLibrary::SetIncludeZeroValueLegacyEvents(const bool bInclude)
{
	UE::PlayerInputDebugger::Scripting::Private::SetEventFilterFlag(UE::PlayerInputDebugger::EEventFilter::IncludeZeroValueLegacyEvents, bInclude);
}

bool UPlayerInputDebuggerLibrary::GetIncludeZeroValueLegacyEvents()
{
	return UE::PlayerInputDebugger::Scripting::Private::IsEventFilterFlagSet(UE::PlayerInputDebugger::EEventFilter::IncludeZeroValueLegacyEvents);
}

void UPlayerInputDebuggerLibrary::SetIncludeCursorEvents(const bool bInclude)
{
	UE::PlayerInputDebugger::Scripting::Private::SetEventFilterFlag(UE::PlayerInputDebugger::EEventFilter::IncludeCursorEvents, bInclude);
}

bool UPlayerInputDebuggerLibrary::GetIncludeCursorEvents()
{
	return UE::PlayerInputDebugger::Scripting::Private::IsEventFilterFlagSet(UE::PlayerInputDebugger::EEventFilter::IncludeCursorEvents);
}

int64 UPlayerInputDebuggerLibrary::GetEventRecordFrameNumber(const FInputDebugEventRecord& Record)
{
	return static_cast<int64>(Record.FrameNumber);
}

FString UPlayerInputDebuggerLibrary::DescribeEventRecord(const FInputDebugEventRecord& Record)
{
	return UE::PlayerInputDebugger::Analysis::DescribeEventRecord(Record);
}

FPlayerInputDebuggerCommandResult UPlayerInputDebuggerLibrary::SaveEventRecordsToJsonFile(const FString& FilePath, const TArray<FInputDebugEventRecord>& Records)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	FString FullPath;
	FString Error;
	if (!UE::PlayerInputDebugger::Analysis::SaveEventRecordsToJsonFile(FilePath, Records, FullPath, Error))
	{
		return MakeResult(false, MoveTemp(Error));
	}
	return MakeResult(true, MoveTemp(FullPath));
}

bool UPlayerInputDebuggerLibrary::LoadEventRecordsFromJsonFile(const FString& FilePath, TArray<FInputDebugEventRecord>& OutRecords)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	FString Error;
	if (!UE::PlayerInputDebugger::Analysis::LoadEventRecordsFromJsonFile(FilePath, OutRecords, Error))
	{
		UE_LOGF(LogPlayerInputDebuggerScripting, Warning, "%ls", *Error);
		SetLastError(MoveTemp(Error));
		return false;
	}
	ClearLastError();
	return true;
}

FPlayerInputDebuggerEventQueryResult UPlayerInputDebuggerLibrary::FilterEventLog(const FPlayerInputDebuggerEventFilter& Filter)
{
	const FPlayerInputDebuggerModel& Model = FPlayerInputDebuggerModel::Get();
	const TArray<TSharedPtr<const FInputDebugEventRecord>>& EventLog = Model.GetEventLog();
	const int64 EndSequence = static_cast<int64>(Model.GetEventLogEndSequence());
	return UE::PlayerInputDebugger::Analysis::RunEventQuery(Filter, EndSequence - EventLog.Num(), EndSequence, /*bRestartPastEnd*/ true,
		[&EventLog](const int32 Index) -> const FInputDebugEventRecord&
		{
			return *EventLog[Index];
		});
}

FPlayerInputDebuggerEventQueryResult UPlayerInputDebuggerLibrary::FilterEventRecords(const TArray<FInputDebugEventRecord>& Records, const FPlayerInputDebuggerEventFilter& Filter)
{
	return UE::PlayerInputDebugger::Analysis::FilterEventRecords(Records, Filter);
}

FString UPlayerInputDebuggerLibrary::EventRecordToJson(const FInputDebugEventRecord& Record)
{
	using namespace UE::PlayerInputDebugger::Analysis;

	return SerializeJson(MakeCompactRecordJson(Record, INDEX_NONE));
}

FString UPlayerInputDebuggerLibrary::EventRecordsToJson(const TArray<FInputDebugEventRecord>& Records)
{
	using namespace UE::PlayerInputDebugger::Analysis;

	TArray<TSharedPtr<FJsonValue>> Values;
	Values.Reserve(Records.Num());
	for (const FInputDebugEventRecord& Record : Records)
	{
		Values.Add(MakeShared<FJsonValueObject>(MakeCompactRecordJson(Record, INDEX_NONE)));
	}
	return SerializeJson(Values);
}

// Analysis

static_assert(UPlayerInputDebuggerLibrary::MaxPlayerFrameSlack == 60, "Update the PlayerFrameSlack ClampMax metadata in PlayerInputDebuggerLibrary.h.");
static_assert(UPlayerInputDebuggerLibrary::MaxPlayerFrameSlack == UE::PlayerInputDebugger::Analysis::MaxPlayerFrameSlack);

FPlayerInputDebuggerEnhancedInputSnapshot UPlayerInputDebuggerLibrary::MakeEnhancedInputSnapshot(const TArray<FPlayerInputDebuggerActionMapping>& Mappings, const int32 PlayerControllerId)
{
	return UE::PlayerInputDebugger::Analysis::MakeEnhancedInputSnapshot(Mappings, PlayerControllerId);
}

TArray<FPlayerInputDebuggerRoutingChain> UPlayerInputDebuggerLibrary::TraceKeyRouting(const TArray<FInputDebugEventRecord>& Records, const FKey& Key, const FPlayerInputDebuggerEnhancedInputSnapshot& EnhancedInput, const int32 PlayerFrameSlack)
{
	return UE::PlayerInputDebugger::Analysis::TraceKeyRouting(Records, Key, EnhancedInput, PlayerFrameSlack);
}

TArray<FPlayerInputDebuggerRoutingChain> UPlayerInputDebuggerLibrary::TraceKeyRoutingInEventLog(const FKey& Key, const int32 PlayerFrameSlack)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	return UE::PlayerInputDebugger::Analysis::TraceKeyRouting(IndexEventLog(), Key, GetConnectedEnhancedInput(), PlayerFrameSlack);
}

FString UPlayerInputDebuggerLibrary::RoutingChainsToJson(const TArray<FPlayerInputDebuggerRoutingChain>& Chains)
{
	return UE::PlayerInputDebugger::Analysis::RoutingChainsToJson(Chains);
}

FPlayerInputDebuggerEventSummary UPlayerInputDebuggerLibrary::SummarizeEventRecords(const TArray<FInputDebugEventRecord>& Records, const FPlayerInputDebuggerEnhancedInputSnapshot& EnhancedInput, const int32 PlayerFrameSlack)
{
	return UE::PlayerInputDebugger::Analysis::SummarizeEventRecords(Records, EnhancedInput, PlayerFrameSlack);
}

FPlayerInputDebuggerEventSummary UPlayerInputDebuggerLibrary::SummarizeEventLog(const int32 PlayerFrameSlack)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	return UE::PlayerInputDebugger::Analysis::SummarizeEventRecords(IndexEventLog(), GetConnectedEnhancedInput(), PlayerFrameSlack);
}

FString UPlayerInputDebuggerLibrary::EventSummaryToJson(const FPlayerInputDebuggerEventSummary& Summary)
{
	return UE::PlayerInputDebugger::Analysis::EventSummaryToJson(Summary);
}

// Diagnostics

FString UPlayerInputDebuggerLibrary::GetLastError()
{
	return UE::PlayerInputDebugger::Scripting::Private::GetLastErrorStorage();
}

FString UPlayerInputDebuggerLibrary::GetDebugReportJson(const int32 IncludeRecentEvents)
{
	using namespace UE::PlayerInputDebugger::Analysis;
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	const FPlayerInputDebuggerModel& Model = FPlayerInputDebuggerModel::Get();
	const IInputDebugSession* Session = GetSession();
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();

	Root->SetStringField(TEXT("SessionState"), EnumName(GetSessionState()));
	Root->SetStringField(TEXT("SessionStatusText"), GetSessionStatusText());
	if (Session)
	{
		const FPlayerInputDebuggerInstance* Instance = Model.FindInstance(Model.GetConnectedInstanceId());
		SetStructField(*Root, TEXT("Instance"), ToScriptInstance(Session->GetInstanceInfo(), Instance && Instance->bIsThisProcess));
		Root->SetNumberField(TEXT("CapabilityFlags"), Session->GetCapabilityFlags());
		Root->SetNumberField(TEXT("TargetPlayerController"), Session->GetTargetPlayerController());

		TArray<TSharedPtr<FJsonValue>> PlayerControllerValues;
		for (const FInputDebugPlayerControllerInfo& PlayerController : Session->GetPlayerControllers())
		{
			if (const TSharedPtr<FJsonObject> PlayerControllerObject = StructToReportJson(PlayerController))
			{
				PlayerControllerValues.Add(MakeShared<FJsonValueObject>(PlayerControllerObject));
			}
		}
		Root->SetArrayField(TEXT("PlayerControllers"), PlayerControllerValues);

		SetStructField(*Root, TEXT("GlobalSnapshot"), Session->GetGlobalInfo());
		SetStructField(*Root, TEXT("EnhancedInputSnapshot"), Session->GetEnhancedInput());
		SetStructField(*Root, TEXT("DeviceSnapshot"), Session->GetDevices());
		SetStructField(*Root, TEXT("ReplayStatus"), UE::PlayerInputDebugger::Scripting::ToScriptReplayStatus(Session->GetReplayStatus()));
		SetStringFieldIfNotEmpty(*Root, TEXT("LastReplayResult"), Session->GetLastReplayResultText().ToString());
	}

	const TArray<TSharedPtr<const FInputDebugEventRecord>>& EventLog = Model.GetEventLog();
	const int64 EndSequence = static_cast<int64>(Model.GetEventLogEndSequence());
	const int64 FirstSequence = EndSequence - EventLog.Num();

	const TSharedRef<FJsonObject> EventLogObject = MakeShared<FJsonObject>();
	EventLogObject->SetNumberField(TEXT("EndSequence"), static_cast<double>(EndSequence));
	EventLogObject->SetNumberField(TEXT("Count"), EventLog.Num());
	EventLogObject->SetNumberField(TEXT("Capacity"), Model.GetEventLogCapacity());
	EventLogObject->SetBoolField(TEXT("IncludeMouseFocusEvents"), GetIncludeMouseFocusEvents());
	EventLogObject->SetBoolField(TEXT("IncludeZeroValueLegacyEvents"), GetIncludeZeroValueLegacyEvents());
	EventLogObject->SetBoolField(TEXT("IncludeCursorEvents"), GetIncludeCursorEvents());
	Root->SetObjectField(TEXT("EventLog"), EventLogObject);

	TArray<TSharedPtr<FJsonValue>> RecentEventValues;
	const int32 FirstRecentIndex = FMath::Max(EventLog.Num() - FMath::Max(IncludeRecentEvents, 0), 0);
	for (int32 Index = FirstRecentIndex; Index < EventLog.Num(); ++Index)
	{
		RecentEventValues.Add(MakeShared<FJsonValueObject>(MakeCompactRecordJson(*EventLog[Index], FirstSequence + Index)));
	}
	Root->SetArrayField(TEXT("RecentEvents"), RecentEventValues);

	SetStringFieldIfNotEmpty(*Root, TEXT("LastError"), GetLastErrorStorage());
	return SerializeJson(Root);
}

// Replay on the connected instance

bool UPlayerInputDebuggerLibrary::StartReplayRecording(const FString& FileName, const float DelaySeconds, const float DurationSeconds)
{
	IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}
	Session->StartReplayRecording(FileName, DelaySeconds, DurationSeconds);
	return true;
}

bool UPlayerInputDebuggerLibrary::StartReplayRecordingToDesktop(const FString& FileName, const float DelaySeconds, const float DurationSeconds)
{
	IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}
	Session->StartReplayRecordingToDesktop(FileName, DelaySeconds, DurationSeconds);
	return true;
}

bool UPlayerInputDebuggerLibrary::StopReplayRecording()
{
	IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}
	Session->StopReplayRecording();
	return true;
}

bool UPlayerInputDebuggerLibrary::StartReplayPlayback(const FString& FileName, const float DelaySeconds)
{
	IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}
	Session->StartReplayPlayback(FileName, DelaySeconds);
	return true;
}

bool UPlayerInputDebuggerLibrary::UploadAndPlayReplay(const FString& LocalFilePath, const float DelaySeconds)
{
	IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}
	Session->UploadAndPlayReplay(UE::PlayerInputDebugger::Scripting::Private::ResolveReplayFilePathForRead(LocalFilePath), DelaySeconds);
	return true;
}

bool UPlayerInputDebuggerLibrary::StopReplayPlayback()
{
	IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSessionOrSetError();
	if (!Session)
	{
		return false;
	}
	Session->StopReplayPlayback();
	return true;
}

FPlayerInputDebuggerReplayStatus UPlayerInputDebuggerLibrary::GetReplayStatus()
{
	const IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSession();
	return Session ? UE::PlayerInputDebugger::Scripting::ToScriptReplayStatus(Session->GetReplayStatus()) : FPlayerInputDebuggerReplayStatus();
}

FString UPlayerInputDebuggerLibrary::GetLastReplayResult()
{
	const IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSession();
	return Session ? Session->GetLastReplayResultText().ToString() : FString();
}

TArray<FString> UPlayerInputDebuggerLibrary::GetReplayEventFeed()
{
	TArray<FString> Result;
	if (const IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSession())
	{
		const TArray<TSharedPtr<FString>>& Feed = Session->GetReplayEventFeed();
		Result.Reserve(Feed.Num());
		for (const TSharedPtr<FString>& Line : Feed)
		{
			Result.Add(*Line);
		}
	}
	return Result;
}

void UPlayerInputDebuggerLibrary::ClearReplayEventFeed()
{
	if (IInputDebugSession* Session = UE::PlayerInputDebugger::Scripting::Private::GetSession())
	{
		Session->ClearReplayEventFeed();
	}
}

// Replay in this process

bool UPlayerInputDebuggerLibrary::IsLocalInputReplayAvailable()
{
	return FInputReplayService::IsAvailable();
}

FPlayerInputDebuggerCommandResult UPlayerInputDebuggerLibrary::StartLocalInputRecording(const FString& FileName, const float DelaySeconds, const float DurationSeconds)
{
	return UE::PlayerInputDebugger::Scripting::Private::RunLocalReplayCommand([&FileName, DelaySeconds, DurationSeconds](FInputReplayService& Service, FString& OutMessage)
	{
		FInputReplayStartOptions Options;
		Options.DelaySeconds = DelaySeconds;
		Options.DurationSeconds = DurationSeconds;
		return Service.StartRecording(FileName, OutMessage, Options);
	});
}

FPlayerInputDebuggerCommandResult UPlayerInputDebuggerLibrary::StopLocalInputRecording()
{
	return UE::PlayerInputDebugger::Scripting::Private::RunLocalReplayCommand([](FInputReplayService& Service, FString& OutMessage)
	{
		return Service.StopRecording(OutMessage);
	});
}

FPlayerInputDebuggerCommandResult UPlayerInputDebuggerLibrary::StartLocalInputPlayback(const FString& FileName, const float DelaySeconds)
{
	return UE::PlayerInputDebugger::Scripting::Private::RunLocalReplayCommand([&FileName, DelaySeconds](FInputReplayService& Service, FString& OutMessage)
	{
		FInputReplayStartOptions Options;
		Options.DelaySeconds = DelaySeconds;
		return Service.StartPlayback(FileName, OutMessage, Options);
	});
}

FPlayerInputDebuggerCommandResult UPlayerInputDebuggerLibrary::StopLocalInputPlayback()
{
	return UE::PlayerInputDebugger::Scripting::Private::RunLocalReplayCommand([](FInputReplayService& Service, FString& OutMessage)
	{
		return Service.StopPlayback(OutMessage);
	});
}

FPlayerInputDebuggerReplayStatus UPlayerInputDebuggerLibrary::GetLocalInputReplayStatus()
{
	if (!FInputReplayService::IsAvailable())
	{
		return FPlayerInputDebuggerReplayStatus();
	}
	return UE::PlayerInputDebugger::Scripting::ToScriptReplayStatus(FInputReplayService::Get().GetStatus());
}

// Replay files

FString UPlayerInputDebuggerLibrary::GetInputRecordingDirectory()
{
	return FPaths::ConvertRelativePathToFull(FInputReplayService::GetDefaultRecordingDirectory());
}

TArray<FString> UPlayerInputDebuggerLibrary::ListInputRecordings(const FString& Directory)
{
	const FString SearchDirectory = Directory.IsEmpty() ? GetInputRecordingDirectory() : FPaths::ConvertRelativePathToFull(Directory);

	TArray<FString> FileNames;
	IFileManager::Get().FindFiles(FileNames, *SearchDirectory, TEXT("jsonl"));

	TArray<TPair<FDateTime, FString>> Recordings;
	Recordings.Reserve(FileNames.Num());
	for (const FString& FileName : FileNames)
	{
		FString FullPath = FPaths::Combine(SearchDirectory, FileName);
		const FDateTime TimeStamp = IFileManager::Get().GetTimeStamp(*FullPath);
		Recordings.Emplace(TimeStamp, MoveTemp(FullPath));
	}
	Recordings.Sort([](const TPair<FDateTime, FString>& A, const TPair<FDateTime, FString>& B)
	{
		return A.Key > B.Key;
	});

	TArray<FString> Result;
	Result.Reserve(Recordings.Num());
	for (TPair<FDateTime, FString>& Recording : Recordings)
	{
		Result.Add(MoveTemp(Recording.Value));
	}
	return Result;
}

bool UPlayerInputDebuggerLibrary::LoadInputReplayFile(const FString& FilePath, FPlayerInputReplayFile& OutFile)
{
	using namespace UE::PlayerInputDebugger::Scripting;

	const FString ResolvedPath = Private::ResolveReplayFilePathForRead(FilePath);

	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *ResolvedPath))
	{
		UE_LOGF(LogPlayerInputDebuggerScripting, Warning, "Could not read input replay file '%ls'.", *ResolvedPath);
		Private::SetLastError(FString::Printf(TEXT("Could not read input replay file '%s'."), *ResolvedPath));
		return false;
	}

	int32 LineIndex = 0;
	while (LineIndex < Lines.Num() && Lines[LineIndex].TrimStartAndEnd().IsEmpty())
	{
		++LineIndex;
	}

	FInputReplayFileHeader Header;
	if (LineIndex >= Lines.Num() || !UE::InputReplay::TryParseHeaderLine(Lines[LineIndex], Header))
	{
		UE_LOGF(LogPlayerInputDebuggerScripting, Warning, "'%ls' has no valid input replay header (unsupported version or not a recording).", *ResolvedPath);
		Private::SetLastError(FString::Printf(TEXT("'%s' has no valid input replay header (unsupported version or not a recording)."), *ResolvedPath));
		return false;
	}

	FPlayerInputReplayFile File;
	File.Header = ToScriptHeader(Header);
	File.Events.Reserve(Lines.Num() - LineIndex - 1);
	for (++LineIndex; LineIndex < Lines.Num(); ++LineIndex)
	{
		const FString& Line = Lines[LineIndex];
		if (Line.TrimStartAndEnd().IsEmpty())
		{
			continue;
		}

		FInputReplayEvent Event;
		if (UE::InputReplay::TryParseEventLine(Line, Event))
		{
			File.Events.Add(ToScriptEvent(Event));
		}
		else
		{
			++File.SkippedLineCount;
		}
	}

	OutFile = MoveTemp(File);
	Private::ClearLastError();
	return true;
}

FPlayerInputDebuggerCommandResult UPlayerInputDebuggerLibrary::SaveInputReplayFile(const FString& FilePath, const FPlayerInputReplayFile& File)
{
	using namespace UE::PlayerInputDebugger::Scripting;

	FString Contents = UE::InputReplay::HeaderToJsonLine(FromScriptHeader(File.Header));
	Contents += TEXT("\n");
	for (int32 Index = 0; Index < File.Events.Num(); ++Index)
	{
		FInputReplayEvent Event;
		if (!FromScriptEvent(File.Events[Index], Event))
		{
			return Private::MakeResult(false, FString::Printf(TEXT("Event %d has an invalid Type or TimeSeconds (TimeSeconds must be finite and >= 0)."), Index));
		}
		Contents += UE::InputReplay::EventToJsonLine(Event);
		Contents += TEXT("\n");
	}

	const FString ResolvedPath = Private::ResolveReplayFilePathForWrite(FilePath);
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(ResolvedPath), true);
	if (!FFileHelper::SaveStringToFile(Contents, *ResolvedPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		return Private::MakeResult(false, FString::Printf(TEXT("Could not write '%s'."), *ResolvedPath));
	}
	return Private::MakeResult(true, ResolvedPath);
}

bool UPlayerInputDebuggerLibrary::ParseInputReplayLine(const FString& Line, FPlayerInputReplayEvent& OutEvent)
{
	FString EventLine = Line.TrimStart();
	if (!EventLine.RemoveFromStart(TEXT("[REC] ")))
	{
		EventLine.RemoveFromStart(TEXT("[PLAY] "));
	}

	FInputReplayEvent Event;
	if (!UE::InputReplay::TryParseEventLine(EventLine, Event))
	{
		UE::PlayerInputDebugger::Scripting::Private::SetLastError(TEXT("Not a valid input replay event line."));
		return false;
	}
	OutEvent = UE::PlayerInputDebugger::Scripting::ToScriptEvent(Event);
	UE::PlayerInputDebugger::Scripting::Private::ClearLastError();
	return true;
}

bool UPlayerInputDebuggerLibrary::RefreshInputReplayEventText(const FPlayerInputReplayEvent& Event, FPlayerInputReplayEvent& OutEvent)
{
	using namespace UE::PlayerInputDebugger::Scripting;

	FInputReplayEvent EngineEvent;
	if (!FromScriptEvent(Event, EngineEvent))
	{
		Private::SetLastError(TEXT("The event has an invalid Type or TimeSeconds (TimeSeconds must be finite and >= 0)."));
		return false;
	}
	OutEvent = ToScriptEvent(EngineEvent);
	Private::ClearLastError();
	return true;
}
