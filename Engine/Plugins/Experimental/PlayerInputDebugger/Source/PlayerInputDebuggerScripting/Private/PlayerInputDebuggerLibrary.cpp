// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayerInputDebuggerLibrary.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Debugging/SlateDebugging.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "GenericPlatform/ICursor.h"
#include "HAL/FileManager.h"
#include "IInputDebugSession.h"
#include "InputReplaySerialization.h"
#include "InputReplayService.h"
#include "InputReplayTypes.h"
#include "JsonObjectConverter.h"
#include "Logging/LogMacros.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PlayerInputDebuggerModel.h"
#include "PlayerInputReplayConversion.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Templates/Function.h"
#include "Types/SlateEnums.h"
#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayerInputDebuggerLibrary)

DEFINE_LOG_CATEGORY_STATIC(LogPlayerInputDebuggerScripting, Log, All);

static_assert(static_cast<uint8>(EInputDebugSessionState::Disconnected) == static_cast<uint8>(EPlayerInputDebuggerSessionState::Disconnected));
static_assert(static_cast<uint8>(EInputDebugSessionState::Connecting) == static_cast<uint8>(EPlayerInputDebuggerSessionState::Connecting));
static_assert(static_cast<uint8>(EInputDebugSessionState::Connected) == static_cast<uint8>(EPlayerInputDebuggerSessionState::Connected));
static_assert(static_cast<uint8>(EInputDebugSessionState::Lost) == static_cast<uint8>(EPlayerInputDebuggerSessionState::Lost));

namespace UE::PlayerInputDebugger::Scripting::Private
{
	static constexpr int32 EventRecordFileVersion = 1;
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

	template <typename EnumType>
	static FString EnumName(const EnumType Value)
	{
		return StaticEnum<EnumType>()->GetNameStringByValue(static_cast<int64>(Value));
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

	static bool ContainsIgnoreCase(const FString& Value, const FString& Pattern)
	{
		return Value.Contains(Pattern, ESearchCase::IgnoreCase);
	}

	static bool MatchesFilter(const FInputDebugEventRecord& Record, const FPlayerInputDebuggerEventFilter& Filter)
	{
		if (Filter.Sources.Num() > 0 && !Filter.Sources.Contains(Record.Source))
		{
			return false;
		}
		// Compared by name: a key captured on another platform may not be registered in this editor.
		if (!Filter.Key.GetFName().IsNone() && Record.Key.GetFName() != Filter.Key.GetFName())
		{
			return false;
		}
		if (!Filter.ActionName.IsEmpty() && !ContainsIgnoreCase(Record.ActionName, Filter.ActionName))
		{
			return false;
		}
		if (!Filter.HandlerWidget.IsEmpty()
			&& !ContainsIgnoreCase(Record.HandlerWidgetType, Filter.HandlerWidget)
			&& !ContainsIgnoreCase(Record.UserWidgetName, Filter.HandlerWidget))
		{
			return false;
		}
		if (!Filter.InputComponent.IsEmpty()
			&& !ContainsIgnoreCase(Record.InputComponentName, Filter.InputComponent)
			&& !ContainsIgnoreCase(Record.OwnerName, Filter.InputComponent))
		{
			return false;
		}
		if ((Filter.Handled == EPlayerInputDebuggerHandledFilter::Handled && !Record.bReplyHandled)
			|| (Filter.Handled == EPlayerInputDebuggerHandledFilter::Unhandled && Record.bReplyHandled))
		{
			return false;
		}
		const int64 FrameNumber = static_cast<int64>(Record.FrameNumber);
		if ((Filter.MinFrameNumber > 0 && FrameNumber < Filter.MinFrameNumber) || (Filter.MaxFrameNumber > 0 && FrameNumber > Filter.MaxFrameNumber))
		{
			return false;
		}
		return true;
	}

	/**
	 * Records FirstSequence..EndSequence-1 are GetRecord(0)..GetRecord(EndSequence-FirstSequence-1).
	 * bRestartPastEnd treats a MinSequence past the end as a previous session's cursor and starts over, like GetEventLogSince.
	 */
	static FPlayerInputDebuggerEventQueryResult RunEventQuery(
		const FPlayerInputDebuggerEventFilter& Filter,
		const int64 FirstSequence,
		const int64 EndSequence,
		const bool bRestartPastEnd,
		TFunctionRef<const FInputDebugEventRecord&(int32 Index)> GetRecord)
	{
		const int64 RequestedStart = bRestartPastEnd && Filter.MinSequence > EndSequence ? 0 : FMath::Max<int64>(Filter.MinSequence, 0);
		const int64 Start = FMath::Max(RequestedStart, FirstSequence);
		const int64 End = Filter.MaxSequence > 0 ? FMath::Min(Filter.MaxSequence, EndSequence) : EndSequence;

		FPlayerInputDebuggerEventQueryResult Result;
		Result.EndSequence = FMath::Max(Start, End);
		Result.DroppedCount = static_cast<int32>(FMath::Max<int64>(FMath::Min(FirstSequence, End) - RequestedStart, 0));

		TArray<int32> MatchIndices;
		for (int64 Sequence = Start; Sequence < End; ++Sequence)
		{
			const int32 Index = static_cast<int32>(Sequence - FirstSequence);
			if (MatchesFilter(GetRecord(Index), Filter))
			{
				MatchIndices.Add(Index);
			}
		}

		Result.TotalMatchCount = MatchIndices.Num();
		const int32 FirstKept = Filter.MaxCount > 0 ? FMath::Max(MatchIndices.Num() - Filter.MaxCount, 0) : 0;
		Result.Records.Reserve(MatchIndices.Num() - FirstKept);
		Result.Sequences.Reserve(MatchIndices.Num() - FirstKept);
		for (int32 MatchIndex = FirstKept; MatchIndex < MatchIndices.Num(); ++MatchIndex)
		{
			Result.Records.Add(GetRecord(MatchIndices[MatchIndex]));
			Result.Sequences.Add(FirstSequence + MatchIndices[MatchIndex]);
		}
		return Result;
	}

	/**
	 * Name of SlateEventTypeOrdinal in the enum its source uses. The ordinal comes
	 * from the captured build, so an out-of-range value (enum changed between
	 * builds) yields an empty name rather than a wrong one.
	 */
	static FString GetSlateEventTypeName(const FInputDebugEventRecord& Record)
	{
		const UEnum* Enum = nullptr;
		switch (Record.Source)
		{
		case EInputDebugEventSource::Slate:
		case EInputDebugEventSource::SlatePreProcess:
			Enum = StaticEnum<ESlateDebuggingInputEvent>();
			break;
		case EInputDebugEventSource::SlateFocus:
			Enum = StaticEnum<ESlateDebuggingFocusEvent>();
			break;
		case EInputDebugEventSource::SlateNavigation:
			Enum = StaticEnum<EUINavigation>();
			break;
		case EInputDebugEventSource::SlateCursor:
			Enum = StaticEnum<EMouseCursor::Type>();
			break;
		default:
			break;
		}

		if (!Enum)
		{
			return FString();
		}
		// The last entry is the UHT-generated _MAX; hidden and explicit MAX entries are counts, not events.
		const int32 EnumIndex = Enum->GetIndexByValue(Record.SlateEventTypeOrdinal);
		if (EnumIndex == INDEX_NONE
			|| EnumIndex >= Enum->NumEnums() - 1
			|| Enum->HasMetaData(TEXT("Hidden"), EnumIndex)
			|| Enum->GetNameStringByIndex(EnumIndex) == TEXT("MAX"))
		{
			return FString();
		}
		return Enum->GetNameStringByIndex(EnumIndex);
	}

	static void SetStringFieldIfNotEmpty(FJsonObject& Object, const TCHAR* FieldName, const FString& Value)
	{
		if (!Value.IsEmpty())
		{
			Object.SetStringField(FieldName, Value);
		}
	}

	static void SetIdFieldIfSet(FJsonObject& Object, const TCHAR* FieldName, const int32 Value)
	{
		if (Value != INDEX_NONE)
		{
			Object.SetNumberField(FieldName, Value);
		}
	}

	static void SetNameFieldIfSet(FJsonObject& Object, const TCHAR* FieldName, const FName Value)
	{
		if (!Value.IsNone())
		{
			Object.SetStringField(FieldName, Value.ToString());
		}
	}

	/** Splits Text at the first Delimiter; false if it is not there. */
	static bool SplitAtFirst(const FString& Text, const TCHAR* Delimiter, FString& OutLeft, FString& OutRight)
	{
		return Text.Split(Delimiter, &OutLeft, &OutRight, ESearchCase::CaseSensitive, ESearchDir::FromStart);
	}

	/**
	 * Splits the FSlateDebugging*EventArgs::ToText() strings the capture side
	 * stores in AdditionalContent into fields. Those strings are localized
	 * display text, so on any mismatch the raw text is kept as Details.
	 */
	static void AddParsedAdditionalContent(FJsonObject& Object, const FInputDebugEventRecord& Record)
	{
		const FString& Content = Record.AdditionalContent;
		if (Content.IsEmpty())
		{
			return;
		}

		switch (Record.Source)
		{
		case EInputDebugEventSource::Slate:
			if (Record.SlateEventTypeOrdinal == static_cast<uint8>(ESlateDebuggingInputEvent::KeyChar))
			{
				Object.SetStringField(TEXT("Character"), Content);
				return;
			}
			break;
		case EInputDebugEventSource::SlateFocus:
		{
			// "{Event}({User}:{Cause}) - {OldWidget} -> {NewWidget}", with "None" for a missing widget
			FString Head;
			FString Widgets;
			FString Event;
			FString UserAndCause;
			FString User;
			FString Cause;
			FString OldWidget;
			FString NewWidget;
			if (SplitAtFirst(Content, TEXT(") - "), Head, Widgets)
				&& SplitAtFirst(Head, TEXT("("), Event, UserAndCause)
				&& SplitAtFirst(UserAndCause, TEXT(":"), User, Cause)
				&& User.IsNumeric()
				&& SplitAtFirst(Widgets, TEXT(" -> "), OldWidget, NewWidget))
			{
				Object.SetNumberField(TEXT("User"), FCString::Atoi(*User));
				Object.SetStringField(TEXT("Cause"), Cause);
				const auto SetWidgetField = [&Object](const TCHAR* FieldName, const FString& WidgetInfo)
				{
					if (WidgetInfo != TEXT("None"))
					{
						SetStringFieldIfNotEmpty(Object, FieldName, WidgetInfo);
					}
				};
				SetWidgetField(TEXT("SourceWidgetInfo"), OldWidget);
				SetWidgetField(TEXT("DestinationWidgetInfo"), NewWidget);
				return;
			}
			break;
		}
		case EInputDebugEventSource::SlateNavigation:
		{
			// "Navigation User({User}) Source({Genesis}:{Type}) | {Method} | {SourceWidget} -> {DestinationWidget}"
			FString Head;
			FString Rest;
			FString Method;
			FString Widgets;
			FString BeforeSource;
			FString SourceAndRest;
			FString GenesisAndType;
			FString AfterSource;
			FString Genesis;
			FString Type;
			FString SourceWidget;
			FString DestinationWidget;
			if (SplitAtFirst(Content, TEXT(" | "), Head, Rest)
				&& SplitAtFirst(Rest, TEXT(" | "), Method, Widgets)
				&& SplitAtFirst(Head, TEXT("Source("), BeforeSource, SourceAndRest)
				&& SplitAtFirst(SourceAndRest, TEXT(")"), GenesisAndType, AfterSource)
				&& SplitAtFirst(GenesisAndType, TEXT(":"), Genesis, Type)
				&& SplitAtFirst(Widgets, TEXT(" -> "), SourceWidget, DestinationWidget))
			{
				Object.SetStringField(TEXT("Genesis"), Genesis);
				Object.SetStringField(TEXT("Method"), Method);
				SetStringFieldIfNotEmpty(Object, TEXT("SourceWidgetInfo"), SourceWidget);
				SetStringFieldIfNotEmpty(Object, TEXT("DestinationWidgetInfo"), DestinationWidget);
				return;
			}
			break;
		}
		case EInputDebugEventSource::SlateCursor:
		{
			// "... (By Widget: {Widget})" or "... (Widget: {Widget})"
			for (const TCHAR* Marker : { TEXT("(By Widget: "), TEXT("(Widget: ") })
			{
				const int32 MarkerIndex = Content.Find(Marker, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
				if (MarkerIndex != INDEX_NONE && Content.EndsWith(TEXT(")")))
				{
					const int32 WidgetStart = MarkerIndex + FCString::Strlen(Marker);
					Object.SetStringField(TEXT("HandlerWidgetInfo"), Content.Mid(WidgetStart, Content.Len() - WidgetStart - 1));
					return;
				}
			}
			break;
		}
		default:
			break;
		}

		Object.SetStringField(TEXT("Details"), Content);
	}

	static bool IsSlateRoutingSource(const EInputDebugEventSource Source)
	{
		return Source == EInputDebugEventSource::Slate || Source == EInputDebugEventSource::SlateNavigation;
	}

	/** See UPlayerInputDebuggerLibrary::EventRecordToJson. Sequence is INDEX_NONE when unknown. */
	static TSharedRef<FJsonObject> MakeCompactRecordJson(const FInputDebugEventRecord& Record, const int64 Sequence)
	{
		const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		if (Sequence != INDEX_NONE)
		{
			Object->SetNumberField(TEXT("Sequence"), static_cast<double>(Sequence));
		}
		Object->SetNumberField(TEXT("FrameNumber"), Record.FrameNumber);
		Object->SetStringField(TEXT("Source"), EnumName(Record.Source));

		const FString TypeName = GetSlateEventTypeName(Record);
		SetStringFieldIfNotEmpty(*Object, TEXT("Type"), TypeName);
		const bool bTypeTextIsDisplayName = !TypeName.IsEmpty()
			&& (Record.Source == EInputDebugEventSource::Slate || Record.Source == EInputDebugEventSource::SlatePreProcess)
			&& Record.SlateEventTypeText == StaticEnum<ESlateDebuggingInputEvent>()->GetDisplayNameTextByValue(Record.SlateEventTypeOrdinal).ToString();
		if (Record.SlateEventTypeText != TypeName && !bTypeTextIsDisplayName)
		{
			SetStringFieldIfNotEmpty(*Object, TEXT("TypeText"), Record.SlateEventTypeText);
		}

		if (!Record.Key.GetFName().IsNone())
		{
			Object->SetStringField(TEXT("Key"), Record.Key.ToString());
		}
		if (Record.RawValue != 0.0f)
		{
			Object->SetNumberField(TEXT("RawValue"), Record.RawValue);
		}

		AddParsedAdditionalContent(*Object, Record);

		SetStringFieldIfNotEmpty(*Object, TEXT("HandlerWidgetType"), Record.HandlerWidgetType);
		SetStringFieldIfNotEmpty(*Object, TEXT("UserWidgetName"), Record.UserWidgetName);
		SetStringFieldIfNotEmpty(*Object, TEXT("UserWidgetAssetPath"), Record.UserWidgetAssetPath.ToString());
		SetStringFieldIfNotEmpty(*Object, TEXT("SourceWidgetType"), Record.SourceWidgetType);
		SetStringFieldIfNotEmpty(*Object, TEXT("RoutedWindowTitle"), Record.RoutedWindowTitle);
		if (Record.bRoutedToDebuggerUI)
		{
			Object->SetBoolField(TEXT("RoutedToDebuggerUI"), true);
		}
		if (Record.bReplyHandled || IsSlateRoutingSource(Record.Source))
		{
			Object->SetBoolField(TEXT("Handled"), Record.bReplyHandled);
		}
		SetIdFieldIfSet(*Object, TEXT("SlateUserIndex"), Record.SlateUserIndex);
		SetStringFieldIfNotEmpty(*Object, TEXT("PreprocessorName"), Record.PreprocessorName);

		SetIdFieldIfSet(*Object, TEXT("PlayerControllerId"), Record.PlayerControllerId);
		SetStringFieldIfNotEmpty(*Object, TEXT("PlayerControllerName"), Record.PlayerControllerName);
		SetStringFieldIfNotEmpty(*Object, TEXT("ActionName"), Record.ActionName);
		SetStringFieldIfNotEmpty(*Object, TEXT("ActionAssetPath"), Record.ActionAssetPath.ToString());
		if (!Record.InputComponentName.IsEmpty())
		{
			Object->SetStringField(TEXT("InputComponentName"), Record.InputComponentName);
			Object->SetNumberField(TEXT("InputComponentPriority"), Record.InputComponentPriority);
		}
		SetStringFieldIfNotEmpty(*Object, TEXT("OwnerName"), Record.OwnerName);
		SetStringFieldIfNotEmpty(*Object, TEXT("OwnerAssetPath"), Record.OwnerAssetPath.ToString());
		SetStringFieldIfNotEmpty(*Object, TEXT("ListeningObjectName"), Record.ListeningObjectName);
		SetStringFieldIfNotEmpty(*Object, TEXT("ListeningObjectAssetPath"), Record.ListeningObjectAssetPath.ToString());
		if (Record.Source == EInputDebugEventSource::Player || !Record.InputValue.IsZero())
		{
			Object->SetStringField(TEXT("InputValue"), Record.InputValue.ToCompactString());
		}
		SetStringFieldIfNotEmpty(*Object, TEXT("ScriptCallstack"), Record.ScriptCallstack);

		SetIdFieldIfSet(*Object, TEXT("InputDeviceId"), Record.InputDeviceId);
		SetIdFieldIfSet(*Object, TEXT("PlatformUserId"), Record.PlatformUserId);
		SetIdFieldIfSet(*Object, TEXT("PreviousPlatformUserId"), Record.PreviousPlatformUserId);
		SetNameFieldIfSet(*Object, TEXT("InputClassName"), Record.InputClassName);
		SetNameFieldIfSet(*Object, TEXT("HardwareDeviceIdentifierName"), Record.HardwareDeviceIdentifierName);
		if (Record.DeviceConnectionState != EInputDebugDeviceConnectionState::Unknown)
		{
			Object->SetStringField(TEXT("DeviceConnectionState"), EnumName(Record.DeviceConnectionState));
		}
		return Object;
	}

	/** Condensed: this output is mostly read by agents, where whitespace is cost. */
	static FString SerializeJson(const TSharedRef<FJsonObject>& Object)
	{
		FString Json;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
		FJsonSerializer::Serialize(Object, Writer);
		return Json;
	}

	static FString SerializeJson(const TArray<TSharedPtr<FJsonValue>>& Values)
	{
		FString Json;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
		FJsonSerializer::Serialize(Values, Writer);
		return Json;
	}

	/** Keeps the struct's property names (bools keep their b prefix) so report fields match the script-visible struct properties. */
	template <typename StructType>
	static TSharedPtr<FJsonObject> StructToReportJson(const StructType& Value)
	{
		const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		if (!FJsonObjectConverter::UStructToJsonObject(StructType::StaticStruct(), &Value, Object, 0, 0, nullptr, EJsonObjectConversionFlags::SkipStandardizeCase))
		{
			return nullptr;
		}
		return Object;
	}

	template <typename StructType>
	static void SetStructField(FJsonObject& Object, const TCHAR* FieldName, const StructType& Value)
	{
		if (const TSharedPtr<FJsonObject> StructObject = StructToReportJson(Value))
		{
			Object.SetObjectField(FieldName, StructObject);
		}
	}

	struct FIndexedRecord
	{
		const FInputDebugEventRecord* Record = nullptr;
		int64 Sequence = 0;
	};

	/** Records grouped by frame, so tracing a press looks up a few frames instead of scanning every record. */
	struct FRoutingIndex
	{
		TArray<FIndexedRecord> Records;
		/** Indices into Records, ascending. */
		TMap<int64, TArray<int32>> FrameToRecordIndices;
		TMap<FKey, TSet<FString>> KeyToActions;
		/** Player controller the mappings belong to; INDEX_NONE when unknown. */
		int32 PlayerControllerId = INDEX_NONE;
		int64 PlayerFrameSlack = 1;
	};

	static FRoutingIndex MakeRoutingIndex(TArray<FIndexedRecord> Records, const FPlayerInputDebuggerEnhancedInputSnapshot& EnhancedInput, const int32 PlayerFrameSlack)
	{
		FRoutingIndex Index;
		Index.Records = MoveTemp(Records);
		Index.PlayerControllerId = EnhancedInput.PlayerControllerId;
		Index.PlayerFrameSlack = FMath::Clamp(PlayerFrameSlack, 0, UPlayerInputDebuggerLibrary::MaxPlayerFrameSlack);
		for (int32 RecordIndex = 0; RecordIndex < Index.Records.Num(); ++RecordIndex)
		{
			Index.FrameToRecordIndices.FindOrAdd(Index.Records[RecordIndex].Record->FrameNumber).Add(RecordIndex);
		}
		for (const FInputDebugActionRow& Action : EnhancedInput.Actions)
		{
			if (!Action.BoundKey.GetFName().IsNone() && !Action.ActionName.IsEmpty())
			{
				Index.KeyToActions.FindOrAdd(Action.BoundKey).Add(Action.ActionName);
			}
		}
		return Index;
	}

	static FRoutingIndex MakeRoutingIndex(const TArray<FInputDebugEventRecord>& Records, const FPlayerInputDebuggerEnhancedInputSnapshot& EnhancedInput, const int32 PlayerFrameSlack)
	{
		TArray<FIndexedRecord> IndexedRecords;
		IndexedRecords.Reserve(Records.Num());
		for (int32 RecordIndex = 0; RecordIndex < Records.Num(); ++RecordIndex)
		{
			IndexedRecords.Add({ &Records[RecordIndex], RecordIndex });
		}
		return MakeRoutingIndex(MoveTemp(IndexedRecords), EnhancedInput, PlayerFrameSlack);
	}

	/** The records stay owned by the event log, so use the index before the log changes. */
	static FRoutingIndex MakeEventLogRoutingIndex(const int32 PlayerFrameSlack)
	{
		static const FPlayerInputDebuggerEnhancedInputSnapshot NoEnhancedInput;

		const FPlayerInputDebuggerModel& Model = FPlayerInputDebuggerModel::Get();
		const TArray<TSharedPtr<const FInputDebugEventRecord>>& EventLog = Model.GetEventLog();
		const int64 FirstSequence = static_cast<int64>(Model.GetEventLogEndSequence()) - EventLog.Num();

		TArray<FIndexedRecord> IndexedRecords;
		IndexedRecords.Reserve(EventLog.Num());
		for (int32 RecordIndex = 0; RecordIndex < EventLog.Num(); ++RecordIndex)
		{
			IndexedRecords.Add({ EventLog[RecordIndex].Get(), FirstSequence + RecordIndex });
		}

		const IInputDebugSession* Session = GetSession();
		return MakeRoutingIndex(MoveTemp(IndexedRecords), Session ? Session->GetEnhancedInput() : NoEnhancedInput, PlayerFrameSlack);
	}

	static bool IsSlateKeySource(const EInputDebugEventSource Source)
	{
		return Source == EInputDebugEventSource::Slate || Source == EInputDebugEventSource::SlatePreProcess;
	}

	/** Records that can explain what a press did besides its own routing. */
	static bool IsSlateSideEffectSource(const EInputDebugEventSource Source)
	{
		return Source == EInputDebugEventSource::SlateFocus
			|| Source == EInputDebugEventSource::SlateNavigation
			|| Source == EInputDebugEventSource::SlateMouseCapture;
	}

	/** A press handled in a preview handler records the Preview* type, since the handler's event type replaces the routed one. */
	static bool IsPressStartEvent(const FInputDebugEventRecord& Record)
	{
		switch (static_cast<ESlateDebuggingInputEvent>(Record.SlateEventTypeOrdinal))
		{
		case ESlateDebuggingInputEvent::PreviewKeyDown:
		case ESlateDebuggingInputEvent::KeyDown:
		case ESlateDebuggingInputEvent::PreviewMouseButtonDown:
		case ESlateDebuggingInputEvent::MouseButtonDown:
		case ESlateDebuggingInputEvent::MouseButtonDoubleClick:
			return true;
		default:
			return false;
		}
	}

	/** Slate broadcasts these as handled by the hovered widget, which handled nothing. */
	static bool IsHoverEvent(const FInputDebugEventRecord& Record)
	{
		const ESlateDebuggingInputEvent EventType = static_cast<ESlateDebuggingInputEvent>(Record.SlateEventTypeOrdinal);
		return EventType == ESlateDebuggingInputEvent::MouseEnter || EventType == ESlateDebuggingInputEvent::MouseLeave;
	}

	static bool IsReleaseEvent(const FInputDebugEventRecord& Record)
	{
		switch (static_cast<ESlateDebuggingInputEvent>(Record.SlateEventTypeOrdinal))
		{
		case ESlateDebuggingInputEvent::KeyUp:
		case ESlateDebuggingInputEvent::MouseButtonUp:
			return true;
		default:
			return false;
		}
	}

	/** Touch records carry no key, so they never match. */
	static bool IsKeyRecord(const FInputDebugEventRecord& Record, const FKey& Key)
	{
		return IsSlateKeySource(Record.Source) && !Record.Key.GetFName().IsNone() && Record.Key == Key;
	}

	static bool IsKeyPressStartRecord(const FInputDebugEventRecord& Record)
	{
		return IsSlateKeySource(Record.Source) && !Record.Key.GetFName().IsNone() && IsPressStartEvent(Record);
	}

	/** Widgets that forward input to the game rather than consume it. */
	static bool IsGameViewportWidget(const FString& WidgetType)
	{
		return WidgetType == TEXT("SViewport") || WidgetType == TEXT("SGameLayerManager") || WidgetType == TEXT("SPIEViewport");
	}

	static FString GetHandlerWidgetLabel(const FInputDebugEventRecord& Record)
	{
		const FString WidgetType = Record.HandlerWidgetType.IsEmpty() ? FString(TEXT("(unknown)")) : Record.HandlerWidgetType;
		return Record.UserWidgetName.IsEmpty() ? WidgetType : FString::Printf(TEXT("%s in %s"), *WidgetType, *Record.UserWidgetName);
	}

	static FString GetPreprocessorLabel(const FInputDebugEventRecord& Record)
	{
		return Record.PreprocessorName.IsEmpty() ? FString(TEXT("(unnamed)")) : Record.PreprocessorName;
	}

	static FString JoinSorted(TArray<FString> Values)
	{
		Values.Sort();
		return FString::Join(Values, TEXT(", "));
	}

	static void SetVerdict(FPlayerInputDebuggerRoutingChain& Chain, const EPlayerInputDebuggerRoutingVerdict Verdict, FString VerdictText)
	{
		Chain.Verdict = Verdict;
		Chain.VerdictText = MoveTemp(VerdictText);
	}

	/**
	 * ClaimedActionRowFrames maps Player rows already attributed to an earlier
	 * press of the key to that press's frame, so a row joined twice is flagged.
	 */
	static FPlayerInputDebuggerRoutingChain TraceKeyPressInFrame(const FRoutingIndex& Index, const FKey& Key, const int64 FrameNumber, TMap<int32, int64>& ClaimedActionRowFrames)
	{
		FPlayerInputDebuggerRoutingChain Chain;
		Chain.Key = Key;
		Chain.FrameNumber = FrameNumber;
		const FString KeyName = Key.ToString();

		// Releases are shown for context but never decide the verdict: a button that handles the press often lets the release fall through.
		TArray<int32> PressRows;
		TArray<int32> FrameSteps;
		if (const TArray<int32>* FrameRecordIndices = Index.FrameToRecordIndices.Find(FrameNumber))
		{
			for (const int32 RecordIndex : *FrameRecordIndices)
			{
				const FInputDebugEventRecord& Record = *Index.Records[RecordIndex].Record;
				if (IsKeyRecord(Record, Key) && IsPressStartEvent(Record))
				{
					PressRows.Add(RecordIndex);
					FrameSteps.Add(RecordIndex);
				}
				else if ((IsKeyRecord(Record, Key) && IsReleaseEvent(Record)) || IsSlateSideEffectSource(Record.Source))
				{
					FrameSteps.Add(RecordIndex);
				}
			}
		}

		// Enhanced Input can evaluate a press on the player tick of the frame after Slate routed it,
		// so a press up to PlayerFrameSlack frames earlier can also explain an action row in the window.
		TArray<int32> WindowRows;
		TArray<int32> WindowSlatePressStartRows;
		for (int64 WindowFrame = FrameNumber - Index.PlayerFrameSlack; WindowFrame <= FrameNumber + Index.PlayerFrameSlack; ++WindowFrame)
		{
			if (const TArray<int32>* FrameRecordIndices = Index.FrameToRecordIndices.Find(WindowFrame))
			{
				for (const int32 RecordIndex : *FrameRecordIndices)
				{
					const FInputDebugEventRecord& Record = *Index.Records[RecordIndex].Record;
					if (Record.Source == EInputDebugEventSource::Player && WindowFrame >= FrameNumber)
					{
						WindowRows.Add(RecordIndex);
					}
					else if (Record.Source == EInputDebugEventSource::Slate && IsPressStartEvent(Record))
					{
						WindowSlatePressStartRows.Add(RecordIndex);
					}
				}
			}
		}
		WindowRows.Sort();

		if (PressRows.Num() > 1)
		{
			Chain.Ambiguities.Add(FString::Printf(TEXT("%d press events for %s in frame %lld (double press or Slate re-dispatch)"), PressRows.Num(), *KeyName, FrameNumber));
		}

		TArray<int32> ActionRows;
		TSet<FString> TriggeredActions;
		if (Index.KeyToActions.IsEmpty())
		{
			ActionRows = WindowRows;
			TSet<int32> PlayerControllerIds;
			for (const int32 RecordIndex : ActionRows)
			{
				const FInputDebugEventRecord& Record = *Index.Records[RecordIndex].Record;
				TriggeredActions.Add(Record.ActionName);
				PlayerControllerIds.Add(Record.PlayerControllerId);
			}
			if (!WindowRows.IsEmpty())
			{
				Chain.Ambiguities.Add(TEXT("no Enhanced Input mappings to join on (disconnected, snapshot not received yet, or none passed in); action rows joined by frame only"));
			}
			if (PlayerControllerIds.Num() > 1)
			{
				Chain.Ambiguities.Add(FString::Printf(TEXT("action rows come from %d player controllers"), PlayerControllerIds.Num()));
			}
		}
		else if (const TSet<FString>* BoundActions = Index.KeyToActions.Find(Key))
		{
			for (const int32 RecordIndex : WindowRows)
			{
				const FInputDebugEventRecord& Record = *Index.Records[RecordIndex].Record;
				// The mappings belong to one player controller; another player's rows can share action names.
				const bool bOtherPlayerController = Index.PlayerControllerId != INDEX_NONE
					&& Record.PlayerControllerId != INDEX_NONE
					&& Record.PlayerControllerId != Index.PlayerControllerId;
				if (!bOtherPlayerController && BoundActions->Contains(Record.ActionName))
				{
					ActionRows.Add(RecordIndex);
					TriggeredActions.Add(Record.ActionName);
				}
			}

			// Another key pressed in the same window that maps to the same action makes the attribution a coin flip.
			TArray<FString> SharedKeys;
			for (const int32 RecordIndex : WindowSlatePressStartRows)
			{
				const FKey& OtherKey = Index.Records[RecordIndex].Record->Key;
				if (OtherKey.GetFName().IsNone() || OtherKey == Key)
				{
					continue;
				}
				if (const TSet<FString>* OtherActions = Index.KeyToActions.Find(OtherKey))
				{
					for (const FString& OtherAction : *OtherActions)
					{
						if (TriggeredActions.Contains(OtherAction))
						{
							SharedKeys.AddUnique(OtherKey.ToString());
							break;
						}
					}
				}
			}
			if (!SharedKeys.IsEmpty())
			{
				Chain.Ambiguities.Add(FString::Printf(TEXT("action also bound to %s, pressed within PlayerFrameSlack"), *JoinSorted(MoveTemp(SharedKeys))));
			}
		}
		else
		{
			int32 UnattributedRowCount = 0;
			for (const int32 RecordIndex : WindowRows)
			{
				const int32 RowPlayerControllerId = Index.Records[RecordIndex].Record->PlayerControllerId;
				if (Index.PlayerControllerId == INDEX_NONE || RowPlayerControllerId == INDEX_NONE || RowPlayerControllerId == Index.PlayerControllerId)
				{
					++UnattributedRowCount;
				}
			}
			if (UnattributedRowCount > 0)
			{
				Chain.Ambiguities.Add(FString::Printf(TEXT("%s has no mapping in the Enhanced Input snapshot (remapped since capture, or a different player's mappings?); %d action rows in the window were not attributed"), *KeyName, UnattributedRowCount));
			}
		}

		TArray<FString> EarlierClaimFrames;
		for (const int32 RecordIndex : ActionRows)
		{
			if (const int64* ClaimingFrame = ClaimedActionRowFrames.Find(RecordIndex))
			{
				EarlierClaimFrames.AddUnique(LexToString(*ClaimingFrame));
			}
			else
			{
				ClaimedActionRowFrames.Add(RecordIndex, FrameNumber);
			}
		}
		if (!EarlierClaimFrames.IsEmpty())
		{
			Chain.Ambiguities.Add(FString::Printf(TEXT("action rows also attributed to the press in frame %s (held key repeat or presses within PlayerFrameSlack)"), *JoinSorted(MoveTemp(EarlierClaimFrames))));
		}

		for (const TArray<int32>* StepRows : { &FrameSteps, &ActionRows })
		{
			for (const int32 RecordIndex : *StepRows)
			{
				Chain.Steps.Add(*Index.Records[RecordIndex].Record);
				Chain.StepSequences.Add(Index.Records[RecordIndex].Sequence);
			}
		}

		for (const int32 RecordIndex : PressRows)
		{
			const FInputDebugEventRecord& Record = *Index.Records[RecordIndex].Record;
			if (Record.Source == EInputDebugEventSource::SlatePreProcess)
			{
				SetVerdict(Chain, EPlayerInputDebuggerRoutingVerdict::ConsumedByPreprocessor, FString::Printf(TEXT("consumed by preprocessor %s"), *GetPreprocessorLabel(Record)));
				return Chain;
			}
		}

		// Only handled replies name their widget, so an unhandled press never shows where it was routed.
		bool bViewportHandled = false;
		for (const int32 RecordIndex : PressRows)
		{
			const FInputDebugEventRecord& Record = *Index.Records[RecordIndex].Record;
			if (Record.Source != EInputDebugEventSource::Slate || !Record.bReplyHandled)
			{
				continue;
			}
			if (IsGameViewportWidget(Record.HandlerWidgetType))
			{
				bViewportHandled = true;
			}
			else
			{
				SetVerdict(Chain, EPlayerInputDebuggerRoutingVerdict::HandledByWidget,
					FString::Printf(TEXT("handled by Slate widget %s (%s)"), *GetHandlerWidgetLabel(Record), *GetSlateEventTypeName(Record)));
				return Chain;
			}
		}

		if (!ActionRows.IsEmpty())
		{
			SetVerdict(Chain, EPlayerInputDebuggerRoutingVerdict::TriggeredAction, FString::Printf(TEXT("triggered %s"), *JoinSorted(TriggeredActions.Array())));
		}
		else if (bViewportHandled)
		{
			TSet<FString> InputComponents;
			for (const int32 RecordIndex : WindowRows)
			{
				const FString& InputComponentName = Index.Records[RecordIndex].Record->InputComponentName;
				if (!InputComponentName.IsEmpty())
				{
					InputComponents.Add(InputComponentName);
				}
			}
			const FString ActiveComponents = InputComponents.IsEmpty()
				? FString()
				: FString::Printf(TEXT(" (input components active in those frames: %s)"), *JoinSorted(InputComponents.Array()));
			SetVerdict(Chain, EPlayerInputDebuggerRoutingVerdict::ReachedGameNoAction,
				FString::Printf(TEXT("the game viewport handled %s (it is bound), but no mapped action for it fired%s"), *KeyName, *ActiveComponents));
		}
		else
		{
			SetVerdict(Chain, EPlayerInputDebuggerRoutingVerdict::Unhandled,
				FString::Printf(TEXT("no widget handled %s and no mapped action fired; the game viewport reports unbound keys as unhandled, so it may have reached the game with no binding"), *KeyName));
		}
		return Chain;
	}

	static TArray<FPlayerInputDebuggerRoutingChain> BuildRoutingChains(const FRoutingIndex& Index, const FKey& Key)
	{
		TSet<int64> PressFrames;
		for (const FIndexedRecord& IndexedRecord : Index.Records)
		{
			if (IsKeyRecord(*IndexedRecord.Record, Key) && IsPressStartEvent(*IndexedRecord.Record))
			{
				PressFrames.Add(IndexedRecord.Record->FrameNumber);
			}
		}
		TArray<int64> SortedPressFrames = PressFrames.Array();
		SortedPressFrames.Sort();

		TArray<FPlayerInputDebuggerRoutingChain> Chains;
		Chains.Reserve(SortedPressFrames.Num());
		TMap<int32, int64> ClaimedActionRowFrames;
		for (const int64 FrameNumber : SortedPressFrames)
		{
			Chains.Add(TraceKeyPressInFrame(Index, Key, FrameNumber, ClaimedActionRowFrames));
		}
		return Chains;
	}

	static FPlayerInputDebuggerEventSummary BuildEventSummary(const FRoutingIndex& Index)
	{
		FPlayerInputDebuggerEventSummary Summary;
		Summary.RecordCount = Index.Records.Num();

		TMap<FString, FPlayerInputDebuggerActionSummary> Actions;
		TSet<FKey> PressedKeys;
		for (int32 RecordIndex = 0; RecordIndex < Index.Records.Num(); ++RecordIndex)
		{
			const FInputDebugEventRecord& Record = *Index.Records[RecordIndex].Record;
			const int64 FrameNumber = Record.FrameNumber;
			Summary.FirstFrameNumber = RecordIndex == 0 ? FrameNumber : FMath::Min(Summary.FirstFrameNumber, FrameNumber);
			Summary.LastFrameNumber = RecordIndex == 0 ? FrameNumber : FMath::Max(Summary.LastFrameNumber, FrameNumber);
			++Summary.SourceCounts.FindOrAdd(Record.Source);

			switch (Record.Source)
			{
			case EInputDebugEventSource::Player:
				if (!Record.ActionName.IsEmpty())
				{
					FPlayerInputDebuggerActionSummary* Action = Actions.Find(Record.ActionName);
					if (!Action)
					{
						Action = &Actions.Add(Record.ActionName);
						Action->ActionName = Record.ActionName;
						Action->FirstFrameNumber = FrameNumber;
						Action->LastFrameNumber = FrameNumber;
					}
					++Action->Count;
					Action->FirstFrameNumber = FMath::Min(Action->FirstFrameNumber, FrameNumber);
					Action->LastFrameNumber = FMath::Max(Action->LastFrameNumber, FrameNumber);
				}
				if (!Record.InputComponentName.IsEmpty())
				{
					++Summary.InputComponentCounts.FindOrAdd(Record.InputComponentName);
				}
				break;
			case EInputDebugEventSource::Slate:
				if (Record.bReplyHandled && !IsGameViewportWidget(Record.HandlerWidgetType) && !IsHoverEvent(Record))
				{
					++Summary.HandlerWidgetCounts.FindOrAdd(GetHandlerWidgetLabel(Record));
				}
				break;
			case EInputDebugEventSource::SlatePreProcess:
				++Summary.PreprocessorCounts.FindOrAdd(GetPreprocessorLabel(Record));
				break;
			default:
				break;
			}

			if (IsKeyPressStartRecord(Record))
			{
				PressedKeys.Add(Record.Key);
			}
		}

		Actions.KeySort(TLess<FString>());
		Actions.GenerateValueArray(Summary.Actions);
		Summary.SourceCounts.KeySort(TLess<EInputDebugEventSource>());
		Summary.HandlerWidgetCounts.KeySort(TLess<FString>());
		Summary.PreprocessorCounts.KeySort(TLess<FString>());
		Summary.InputComponentCounts.KeySort(TLess<FString>());

		TArray<FKey> SortedPressedKeys = PressedKeys.Array();
		SortedPressedKeys.Sort([](const FKey& A, const FKey& B)
		{
			return A.ToString() < B.ToString();
		});
		for (const FKey& Key : SortedPressedKeys)
		{
			FPlayerInputDebuggerKeySummary& KeySummary = Summary.Keys.AddDefaulted_GetRef();
			KeySummary.Key = Key;
			bool bReachedGame = false;
			for (const FPlayerInputDebuggerRoutingChain& Chain : BuildRoutingChains(Index, Key))
			{
				++KeySummary.VerdictCounts.FindOrAdd(Chain.Verdict);
				bReachedGame |= Chain.Verdict == EPlayerInputDebuggerRoutingVerdict::TriggeredAction
					|| Chain.Verdict == EPlayerInputDebuggerRoutingVerdict::ReachedGameNoAction;
			}
			KeySummary.VerdictCounts.KeySort(TLess<EPlayerInputDebuggerRoutingVerdict>());
			if (!bReachedGame)
			{
				Summary.KeysNeverReachedGame.Add(Key);
			}
		}
		return Summary;
	}

	static TSharedRef<FJsonObject> MakeCountsJson(const TMap<FString, int32>& Counts)
	{
		const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		for (const TPair<FString, int32>& Count : Counts)
		{
			Object->SetNumberField(Count.Key, Count.Value);
		}
		return Object;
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
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	FString Details;
	switch (Record.Source)
	{
	case EInputDebugEventSource::Slate:
		Details = FString::Printf(TEXT("%s %s -> %s%s (%s)"),
			*Record.SlateEventTypeText,
			*Record.Key.ToString(),
			*Record.HandlerWidgetType,
			Record.UserWidgetName.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" [%s]"), *Record.UserWidgetName),
			Record.bReplyHandled ? TEXT("handled") : TEXT("unhandled"));
		break;
	case EInputDebugEventSource::SlateMouseCapture:
		Details = FString::Printf(TEXT("%s %s"), *Record.SlateEventTypeText, *Record.HandlerWidgetType);
		break;
	case EInputDebugEventSource::SlatePreProcess:
		Details = FString::Printf(TEXT("%s consumed %s %s"), *Record.PreprocessorName, *Record.SlateEventTypeText, *Record.Key.ToString());
		break;
	case EInputDebugEventSource::SlateFocus:
		Details = FString::Printf(TEXT("%s %s -> %s"), *Record.SlateEventTypeText, *Record.SourceWidgetType, *Record.HandlerWidgetType);
		break;
	case EInputDebugEventSource::SlateNavigation:
		Details = FString::Printf(TEXT("%s %s -> %s"),
			*Record.SlateEventTypeText,
			*Record.SourceWidgetType,
			Record.bReplyHandled ? *Record.HandlerWidgetType : TEXT("(no destination)"));
		break;
	case EInputDebugEventSource::SlateCursor:
		Details = FString::Printf(TEXT("%s from %s"), *Record.SlateEventTypeText, *Record.HandlerWidgetType);
		break;
	case EInputDebugEventSource::Player:
		Details = FString::Printf(TEXT("PC %d %s raw=%.3f value=%s action=%s component=%s (priority %d) owner=%s listener=%s"),
			Record.PlayerControllerId,
			*Record.Key.ToString(),
			Record.RawValue,
			*Record.InputValue.ToCompactString(),
			*Record.ActionName,
			*Record.InputComponentName,
			Record.InputComponentPriority,
			*Record.OwnerName,
			*Record.ListeningObjectName);
		break;
	case EInputDebugEventSource::PlayerFlush:
		Details = FString::Printf(TEXT("PC %d"), Record.PlayerControllerId);
		break;
	case EInputDebugEventSource::DeviceConnection:
		Details = FString::Printf(TEXT("device %d %s user %d (%s)"),
			Record.InputDeviceId,
			*EnumName(Record.DeviceConnectionState),
			Record.PlatformUserId,
			*Record.HardwareDeviceIdentifierName.ToString());
		break;
	case EInputDebugEventSource::DevicePairing:
		Details = FString::Printf(TEXT("device %d user %d -> %d"), Record.InputDeviceId, Record.PreviousPlatformUserId, Record.PlatformUserId);
		break;
	default:
		break;
	}

	return FString::Printf(TEXT("[frame %u] %s: %s"), Record.FrameNumber, *EnumName(Record.Source), *Details);
}

FPlayerInputDebuggerCommandResult UPlayerInputDebuggerLibrary::SaveEventRecordsToJsonFile(const FString& FilePath, const TArray<FInputDebugEventRecord>& Records)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	TArray<TSharedPtr<FJsonValue>> EventValues;
	EventValues.Reserve(Records.Num());
	for (const FInputDebugEventRecord& Record : Records)
	{
		if (const TSharedPtr<FJsonObject> EventObject = FJsonObjectConverter::UStructToJsonObject(Record))
		{
			EventValues.Add(MakeShared<FJsonValueObject>(EventObject));
		}
	}

	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("Version"), EventRecordFileVersion);
	Root->SetArrayField(TEXT("Events"), EventValues);

	FString Json;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
	if (!FJsonSerializer::Serialize(Root, Writer))
	{
		return MakeResult(false, TEXT("Failed to serialize event records."));
	}

	const FString FullPath = FPaths::ConvertRelativePathToFull(FilePath);
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(FullPath), true);
	if (!FFileHelper::SaveStringToFile(Json, *FullPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		return MakeResult(false, FString::Printf(TEXT("Could not write '%s'."), *FullPath));
	}
	return MakeResult(true, FullPath);
}

bool UPlayerInputDebuggerLibrary::LoadEventRecordsFromJsonFile(const FString& FilePath, TArray<FInputDebugEventRecord>& OutRecords)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *FilePath))
	{
		UE_LOGF(LogPlayerInputDebuggerScripting, Warning, "Could not read event record file '%ls'.", *FilePath);
		SetLastError(FString::Printf(TEXT("Could not read event record file '%s'."), *FilePath));
		return false;
	}

	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* EventValues = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid() || !Root->TryGetArrayField(TEXT("Events"), EventValues))
	{
		UE_LOGF(LogPlayerInputDebuggerScripting, Warning, "'%ls' is not an event record file.", *FilePath);
		SetLastError(FString::Printf(TEXT("'%s' is not an event record file."), *FilePath));
		return false;
	}

	OutRecords.Reset(EventValues->Num());
	for (const TSharedPtr<FJsonValue>& EventValue : *EventValues)
	{
		const TSharedPtr<FJsonObject>* EventObject = nullptr;
		FInputDebugEventRecord Record;
		if (EventValue.IsValid() && EventValue->TryGetObject(EventObject) && FJsonObjectConverter::JsonObjectToUStruct(EventObject->ToSharedRef(), &Record))
		{
			OutRecords.Add(MoveTemp(Record));
		}
	}
	ClearLastError();
	return true;
}

FPlayerInputDebuggerEventQueryResult UPlayerInputDebuggerLibrary::FilterEventLog(const FPlayerInputDebuggerEventFilter& Filter)
{
	const FPlayerInputDebuggerModel& Model = FPlayerInputDebuggerModel::Get();
	const TArray<TSharedPtr<const FInputDebugEventRecord>>& EventLog = Model.GetEventLog();
	const int64 EndSequence = static_cast<int64>(Model.GetEventLogEndSequence());
	return UE::PlayerInputDebugger::Scripting::Private::RunEventQuery(Filter, EndSequence - EventLog.Num(), EndSequence, /*bRestartPastEnd*/ true,
		[&EventLog](const int32 Index) -> const FInputDebugEventRecord&
		{
			return *EventLog[Index];
		});
}

FPlayerInputDebuggerEventQueryResult UPlayerInputDebuggerLibrary::FilterEventRecords(const TArray<FInputDebugEventRecord>& Records, const FPlayerInputDebuggerEventFilter& Filter)
{
	return UE::PlayerInputDebugger::Scripting::Private::RunEventQuery(Filter, 0, Records.Num(), /*bRestartPastEnd*/ false,
		[&Records](const int32 Index) -> const FInputDebugEventRecord&
		{
			return Records[Index];
		});
}

FString UPlayerInputDebuggerLibrary::EventRecordToJson(const FInputDebugEventRecord& Record)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	return SerializeJson(MakeCompactRecordJson(Record, INDEX_NONE));
}

FString UPlayerInputDebuggerLibrary::EventRecordsToJson(const TArray<FInputDebugEventRecord>& Records)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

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

FPlayerInputDebuggerEnhancedInputSnapshot UPlayerInputDebuggerLibrary::MakeEnhancedInputSnapshot(const TArray<FPlayerInputDebuggerActionMapping>& Mappings, const int32 PlayerControllerId)
{
	FPlayerInputDebuggerEnhancedInputSnapshot Snapshot;
	Snapshot.bSubsystemAvailable = true;
	Snapshot.PlayerControllerId = PlayerControllerId;
	Snapshot.Actions.Reserve(Mappings.Num());
	for (const FPlayerInputDebuggerActionMapping& Mapping : Mappings)
	{
		FInputDebugActionRow& Row = Snapshot.Actions.AddDefaulted_GetRef();
		Row.ActionName = Mapping.ActionName;
		Row.BoundKey = Mapping.Key;
	}
	return Snapshot;
}

TArray<FPlayerInputDebuggerRoutingChain> UPlayerInputDebuggerLibrary::TraceKeyRouting(const TArray<FInputDebugEventRecord>& Records, const FKey& Key, const FPlayerInputDebuggerEnhancedInputSnapshot& EnhancedInput, const int32 PlayerFrameSlack)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	return BuildRoutingChains(MakeRoutingIndex(Records, EnhancedInput, PlayerFrameSlack), Key);
}

TArray<FPlayerInputDebuggerRoutingChain> UPlayerInputDebuggerLibrary::TraceKeyRoutingInEventLog(const FKey& Key, const int32 PlayerFrameSlack)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	return BuildRoutingChains(MakeEventLogRoutingIndex(PlayerFrameSlack), Key);
}

FString UPlayerInputDebuggerLibrary::RoutingChainsToJson(const TArray<FPlayerInputDebuggerRoutingChain>& Chains)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	TArray<TSharedPtr<FJsonValue>> ChainValues;
	ChainValues.Reserve(Chains.Num());
	for (const FPlayerInputDebuggerRoutingChain& Chain : Chains)
	{
		const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("Key"), Chain.Key.ToString());
		Object->SetNumberField(TEXT("FrameNumber"), static_cast<double>(Chain.FrameNumber));
		Object->SetStringField(TEXT("Verdict"), EnumName(Chain.Verdict));
		Object->SetStringField(TEXT("VerdictText"), Chain.VerdictText);
		if (!Chain.Ambiguities.IsEmpty())
		{
			TArray<TSharedPtr<FJsonValue>> AmbiguityValues;
			for (const FString& Ambiguity : Chain.Ambiguities)
			{
				AmbiguityValues.Add(MakeShared<FJsonValueString>(Ambiguity));
			}
			Object->SetArrayField(TEXT("Ambiguities"), AmbiguityValues);
		}

		TArray<TSharedPtr<FJsonValue>> StepValues;
		for (int32 StepIndex = 0; StepIndex < Chain.Steps.Num(); ++StepIndex)
		{
			const int64 Sequence = Chain.StepSequences.IsValidIndex(StepIndex) ? Chain.StepSequences[StepIndex] : INDEX_NONE;
			StepValues.Add(MakeShared<FJsonValueObject>(MakeCompactRecordJson(Chain.Steps[StepIndex], Sequence)));
		}
		Object->SetArrayField(TEXT("Steps"), StepValues);
		ChainValues.Add(MakeShared<FJsonValueObject>(Object));
	}
	return SerializeJson(ChainValues);
}

FPlayerInputDebuggerEventSummary UPlayerInputDebuggerLibrary::SummarizeEventRecords(const TArray<FInputDebugEventRecord>& Records, const FPlayerInputDebuggerEnhancedInputSnapshot& EnhancedInput, const int32 PlayerFrameSlack)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	return BuildEventSummary(MakeRoutingIndex(Records, EnhancedInput, PlayerFrameSlack));
}

FPlayerInputDebuggerEventSummary UPlayerInputDebuggerLibrary::SummarizeEventLog(const int32 PlayerFrameSlack)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	return BuildEventSummary(MakeEventLogRoutingIndex(PlayerFrameSlack));
}

FString UPlayerInputDebuggerLibrary::EventSummaryToJson(const FPlayerInputDebuggerEventSummary& Summary)
{
	using namespace UE::PlayerInputDebugger::Scripting::Private;

	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("RecordCount"), Summary.RecordCount);
	Root->SetNumberField(TEXT("FirstFrameNumber"), static_cast<double>(Summary.FirstFrameNumber));
	Root->SetNumberField(TEXT("LastFrameNumber"), static_cast<double>(Summary.LastFrameNumber));

	const TSharedRef<FJsonObject> SourceCounts = MakeShared<FJsonObject>();
	for (const TPair<EInputDebugEventSource, int32>& Count : Summary.SourceCounts)
	{
		SourceCounts->SetNumberField(EnumName(Count.Key), Count.Value);
	}
	Root->SetObjectField(TEXT("SourceCounts"), SourceCounts);

	const TSharedRef<FJsonObject> Actions = MakeShared<FJsonObject>();
	for (const FPlayerInputDebuggerActionSummary& Action : Summary.Actions)
	{
		const TSharedRef<FJsonObject> ActionObject = MakeShared<FJsonObject>();
		ActionObject->SetNumberField(TEXT("Count"), Action.Count);
		ActionObject->SetNumberField(TEXT("FirstFrameNumber"), static_cast<double>(Action.FirstFrameNumber));
		ActionObject->SetNumberField(TEXT("LastFrameNumber"), static_cast<double>(Action.LastFrameNumber));
		Actions->SetObjectField(Action.ActionName, ActionObject);
	}
	Root->SetObjectField(TEXT("Actions"), Actions);

	Root->SetObjectField(TEXT("HandlerWidgetCounts"), MakeCountsJson(Summary.HandlerWidgetCounts));
	Root->SetObjectField(TEXT("PreprocessorCounts"), MakeCountsJson(Summary.PreprocessorCounts));
	Root->SetObjectField(TEXT("InputComponentCounts"), MakeCountsJson(Summary.InputComponentCounts));

	const TSharedRef<FJsonObject> Keys = MakeShared<FJsonObject>();
	for (const FPlayerInputDebuggerKeySummary& KeySummary : Summary.Keys)
	{
		const TSharedRef<FJsonObject> VerdictCounts = MakeShared<FJsonObject>();
		for (const TPair<EPlayerInputDebuggerRoutingVerdict, int32>& Count : KeySummary.VerdictCounts)
		{
			VerdictCounts->SetNumberField(EnumName(Count.Key), Count.Value);
		}
		Keys->SetObjectField(KeySummary.Key.ToString(), VerdictCounts);
	}
	Root->SetObjectField(TEXT("Keys"), Keys);

	TArray<TSharedPtr<FJsonValue>> NeverReachedValues;
	for (const FKey& Key : Summary.KeysNeverReachedGame)
	{
		NeverReachedValues.Add(MakeShared<FJsonValueString>(Key.ToString()));
	}
	Root->SetArrayField(TEXT("KeysNeverReachedGame"), NeverReachedValues);
	return SerializeJson(Root);
}

// Diagnostics

FString UPlayerInputDebuggerLibrary::GetLastError()
{
	return UE::PlayerInputDebugger::Scripting::Private::GetLastErrorStorage();
}

FString UPlayerInputDebuggerLibrary::GetDebugReportJson(const int32 IncludeRecentEvents)
{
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
