// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckInputManifest.h"
#include "Misc/PackageName.h"

const TCHAR* UE::PlayCheck::GetInputEventKindName(const EPlayCheckInputEventKind Kind)
{
	switch (Kind)
	{
	case EPlayCheckInputEventKind::Press:
		return TEXT("press");
	case EPlayCheckInputEventKind::Change:
		return TEXT("change");
	case EPlayCheckInputEventKind::Release:
		return TEXT("release");
	}
	checkNoEntry();
	return TEXT("");
}

const TCHAR* UE::PlayCheck::GetInputValueTypeName(const EPlayCheckInputValueType ValueType)
{
	switch (ValueType)
	{
	case EPlayCheckInputValueType::Boolean:
		return TEXT("Boolean");
	case EPlayCheckInputValueType::Axis1D:
		return TEXT("Axis1D");
	case EPlayCheckInputValueType::Axis2D:
		return TEXT("Axis2D");
	case EPlayCheckInputValueType::Axis3D:
		return TEXT("Axis3D");
	}
	checkNoEntry();
	return TEXT("");
}

TArray<TSharedPtr<FJsonValue>> UE::PlayCheck::MakeInputValueJson(const EPlayCheckInputValueType ValueType, const FVector& Value)
{
	const int32 ComponentCount = ValueType == EPlayCheckInputValueType::Axis3D ? 3 : ValueType == EPlayCheckInputValueType::Axis2D ? 2 : 1;
	TArray<TSharedPtr<FJsonValue>> Components;
	for (int32 ComponentIndex = 0; ComponentIndex < ComponentCount; ++ComponentIndex)
	{
		Components.Add(MakeShared<FJsonValueNumber>(Value[ComponentIndex]));
	}
	return Components;
}

void UE::PlayCheck::WriteInputRowNull(FJsonObject& Row)
{
	Row.SetField(TEXT("input_held"), MakeShared<FJsonValueNull>());
	Row.SetField(TEXT("input_events"), MakeShared<FJsonValueNull>());
	Row.SetField(TEXT("input_unregistered"), MakeShared<FJsonValueNull>());
}

void UE::PlayCheck::WriteInputRowFields(FJsonObject& Row, const FPlayCheckPlayerInputRecord& Record, const FPlayCheckInputFrameState& Frame)
{
	TArray<TSharedPtr<FJsonValue>> Held;
	TArray<TSharedPtr<FJsonValue>> Events;
	TArray<TSharedPtr<FJsonValue>> Unregistered;
	for (const FPlayCheckInputChannelFrame& Channel : Frame.Channels)
	{
		check(Record.Inputs.IsValidIndex(Channel.InputIndex));
		const FPlayCheckRecordedInputDesc& Input = Record.Inputs[Channel.InputIndex];
		if (IsKeyReach(Input))
		{
			continue;
		}
		if (Channel.bHeld)
		{
			const TSharedRef<FJsonObject> HeldObject = MakeShared<FJsonObject>();
			HeldObject->SetStringField(TEXT("input"), Input.Name);
			HeldObject->SetArrayField(TEXT("value"), MakeInputValueJson(Input.ValueType, Channel.HeldValue));
			Held.Add(MakeShared<FJsonValueObject>(HeldObject));
		}
		for (const FPlayCheckInputShownEvent& Event : Channel.FreshEvents)
		{
			const TSharedRef<FJsonObject> EventObject = MakeShared<FJsonObject>();
			EventObject->SetStringField(TEXT("input"), Input.Name);
			EventObject->SetStringField(TEXT("kind"), GetInputEventKindName(Event.Kind));
			EventObject->SetNumberField(TEXT("engine_frame"), static_cast<double>(Event.Frame));
			EventObject->SetBoolField(TEXT("between"), Event.bBetween);
			Events.Add(MakeShared<FJsonValueObject>(EventObject));
		}
		if (Channel.bUnregistered)
		{
			Unregistered.Add(MakeShared<FJsonValueString>(Input.Name));
		}
	}
	Row.SetArrayField(TEXT("input_held"), Held);
	Row.SetArrayField(TEXT("input_events"), Events);
	Row.SetArrayField(TEXT("input_unregistered"), Unregistered);
}

TSharedRef<FJsonObject> UE::PlayCheck::MakeInputManifestJson(const FPlayCheckPlayerInputRecord& Record, const int64 FirstEngineFrame,
	const int64 LastEngineFrame)
{
	const int64 WindowFirst = FirstEngineFrame >= 0 ? FirstEngineFrame : TNumericLimits<int64>::Lowest();
	const int64 WindowLast = LastEngineFrame >= 0 ? LastEngineFrame : TNumericLimits<int64>::Max();
	const TArray<FPlayCheckInputEvent> CollapsedEvents = CollapseInputEvents(Record);

	TSet<int32> ListedInputs;
	TArray<TSharedPtr<FJsonValue>> Events;
	TArray<const FPlayCheckInputEvent*> LastEventBeforeWindow;
	LastEventBeforeWindow.Init(nullptr, Record.Inputs.Num());
	for (const FPlayCheckInputEvent& Event : CollapsedEvents)
	{
		check(Record.Inputs.IsValidIndex(Event.InputIndex));
		const FPlayCheckRecordedInputDesc& Input = Record.Inputs[Event.InputIndex];
		if (IsKeyReach(Input))
		{
			continue;
		}
		if (Event.Frame <= WindowFirst)
		{
			LastEventBeforeWindow[Event.InputIndex] = &Event;
		}
		if (Event.Frame < WindowFirst || Event.Frame > WindowLast)
		{
			continue;
		}
		ListedInputs.Add(Event.InputIndex);
		const TSharedRef<FJsonObject> EventObject = MakeShared<FJsonObject>();
		EventObject->SetNumberField(TEXT("engine_frame"), static_cast<double>(Event.Frame));
		EventObject->SetStringField(TEXT("input"), Input.Name);
		EventObject->SetStringField(TEXT("kind"), GetInputEventKindName(Event.Kind));
		EventObject->SetArrayField(TEXT("value"), MakeInputValueJson(Input.ValueType, Event.Value));
		Events.Add(MakeShared<FJsonValueObject>(EventObject));
	}
	for (int32 InputIndex = 0; InputIndex < LastEventBeforeWindow.Num(); ++InputIndex)
	{
		if (LastEventBeforeWindow[InputIndex] != nullptr && LastEventBeforeWindow[InputIndex]->Kind != EPlayCheckInputEventKind::Release)
		{
			ListedInputs.Add(InputIndex);
		}
	}

	TArray<int32> InputOrder = ListedInputs.Array();
	InputOrder.Sort([&Record](const int32 First, const int32 Second) { return IsBeforeInDisplayOrder(Record, First, Second); });
	TArray<TSharedPtr<FJsonValue>> Inputs;
	for (const int32 InputIndex : InputOrder)
	{
		const FPlayCheckRecordedInputDesc& Input = Record.Inputs[InputIndex];
		const TSharedRef<FJsonObject> InputObject = MakeShared<FJsonObject>();
		InputObject->SetStringField(TEXT("input"), Input.Name);
		InputObject->SetStringField(TEXT("asked"), Input.AskedName);
		InputObject->SetStringField(TEXT("path"), Input.Path);
		InputObject->SetStringField(TEXT("source"), Input.Source);
		InputObject->SetStringField(TEXT("value_type"), GetInputValueTypeName(Input.ValueType));
		InputObject->SetNumberField(TEXT("declaration_index"), Input.DeclarationIndex);
		// Each by name and path, as an input is: two actions of one name in different folders are different actions.
		TArray<TSharedPtr<FJsonValue>> Reaches;
		for (const FString& ReachedPath : Input.ReachedActionPaths)
		{
			const TSharedRef<FJsonObject> ReachedObject = MakeShared<FJsonObject>();
			ReachedObject->SetStringField(TEXT("input"), FPackageName::ObjectPathToObjectName(ReachedPath));
			ReachedObject->SetStringField(TEXT("path"), ReachedPath);
			Reaches.Add(MakeShared<FJsonValueObject>(ReachedObject));
		}
		InputObject->SetArrayField(TEXT("reaches"), Reaches);
		Inputs.Add(MakeShared<FJsonValueObject>(InputObject));
	}

	TArray<TSharedPtr<FJsonValue>> UnregisteredRanges;
	for (const FPlayCheckInputRange& Range : Record.Unregistered)
	{
		check(Record.Inputs.IsValidIndex(Range.InputIndex));
		if (IsKeyReach(Record.Inputs[Range.InputIndex]) || Range.LastFrame < WindowFirst || Range.FirstFrame > WindowLast)
		{
			continue;
		}
		const TSharedRef<FJsonObject> RangeObject = MakeShared<FJsonObject>();
		RangeObject->SetStringField(TEXT("input"), Record.Inputs[Range.InputIndex].Name);
		RangeObject->SetNumberField(TEXT("first_engine_frame"), static_cast<double>(Range.FirstFrame));
		RangeObject->SetNumberField(TEXT("last_engine_frame"), static_cast<double>(Range.LastFrame));
		UnregisteredRanges.Add(MakeShared<FJsonValueObject>(RangeObject));
	}

	TArray<TSharedPtr<FJsonValue>> Drives;
	for (const FPlayCheckRecordedDrive& Drive : Record.Drives)
	{
		if (Drive.EndFrame < WindowFirst || Drive.StartFrame > WindowLast)
		{
			continue;
		}
		const TSharedRef<FJsonObject> DriveObject = MakeShared<FJsonObject>();
		DriveObject->SetNumberField(TEXT("drive_id"), Drive.DriveId);
		DriveObject->SetNumberField(TEXT("start_frame"), static_cast<double>(Drive.StartFrame));
		DriveObject->SetNumberField(TEXT("end_frame"), static_cast<double>(Drive.EndFrame));
		DriveObject->SetStringField(TEXT("outcome"), Drive.Outcome);
		DriveObject->SetStringField(TEXT("error"), Drive.Error);
		// Every tick the drive has carried, as its result counts them, though it runs past this capture's frames; a drive still running
		// counts those up to now.
		int64 BlockedFrames = 0;
		TArray<TSharedPtr<FJsonValue>> BlockedRanges;
		for (const FPlayCheckBlockedRange& Range : Drive.PlayerBlocked)
		{
			BlockedFrames += Range.LastFrame - Range.FirstFrame + 1;
			const TSharedRef<FJsonObject> RangeObject = MakeShared<FJsonObject>();
			RangeObject->SetNumberField(TEXT("first_engine_frame"), static_cast<double>(Range.FirstFrame));
			RangeObject->SetNumberField(TEXT("last_engine_frame"), static_cast<double>(Range.LastFrame));
			TArray<TSharedPtr<FJsonValue>> Reasons;
			for (const FString& Reason : Range.Reasons)
			{
				Reasons.Add(MakeShared<FJsonValueString>(Reason));
			}
			RangeObject->SetArrayField(TEXT("reasons"), Reasons);
			BlockedRanges.Add(MakeShared<FJsonValueObject>(RangeObject));
		}
		DriveObject->SetNumberField(TEXT("player_blocked_frames"), static_cast<double>(BlockedFrames));
		DriveObject->SetArrayField(TEXT("player_blocked_ranges"), BlockedRanges);
		Drives.Add(MakeShared<FJsonValueObject>(DriveObject));
	}

	const TSharedRef<FJsonObject> InputJson = MakeShared<FJsonObject>();
	InputJson->SetNumberField(TEXT("player"), Record.PlayerNumber);
	InputJson->SetNumberField(TEXT("first_engine_frame"), static_cast<double>(FirstEngineFrame));
	InputJson->SetNumberField(TEXT("last_engine_frame"), static_cast<double>(LastEngineFrame));
	InputJson->SetArrayField(TEXT("inputs"), Inputs);
	InputJson->SetArrayField(TEXT("events"), Events);
	InputJson->SetArrayField(TEXT("unregistered_ranges"), UnregisteredRanges);
	InputJson->SetArrayField(TEXT("drives"), Drives);
	return InputJson;
}
