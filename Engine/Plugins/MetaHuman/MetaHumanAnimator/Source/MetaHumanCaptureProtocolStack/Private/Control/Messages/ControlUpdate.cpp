// Copyright Epic Games, Inc. All Rights Reserved.

#include "Control/Messages/ControlUpdate.h"
#include "Control/Messages/Constants.h"

#include "Control/Messages/ControlJsonUtilities.h"

PRAGMA_DISABLE_DEPRECATION_WARNINGS
TProtocolResult<TSharedRef<FControlUpdate>> FControlUpdateCreator::Create(const FString& InAddressPath)
{
    if (InAddressPath == UE::CPS::AddressPaths::GSessionStopped)
    {
        return TProtocolResult<TSharedRef<FControlUpdate>>(MakeShared<FSessionStopped>());
    }
	else if (InAddressPath == UE::CPS::AddressPaths::GTakeAdded)
	{
		return TProtocolResult<TSharedRef<FControlUpdate>>(MakeShared<FTakeAddedUpdate>());
	}
	else if (InAddressPath == UE::CPS::AddressPaths::GTakeRemoved)
	{
		return TProtocolResult<TSharedRef<FControlUpdate>>(MakeShared<FTakeRemovedUpdate>());
	}
	else if (InAddressPath == UE::CPS::AddressPaths::GTakeUpdated)
	{
		return TProtocolResult<TSharedRef<FControlUpdate>>(MakeShared<FTakeUpdatedUpdate>());
	}
    else if (InAddressPath == UE::CPS::AddressPaths::GRecordingStatus)
    {
        return TProtocolResult<TSharedRef<FControlUpdate>>(MakeShared<FRecordingStatusUpdate>());
    }
    else if(InAddressPath == UE::CPS::AddressPaths::GDiskCapacity)
    {
        return TProtocolResult<TSharedRef<FControlUpdate>>(MakeShared<FDiskCapacityUpdate>());
    }
    else if (InAddressPath == UE::CPS::AddressPaths::GBattery)
    {
        return TProtocolResult<TSharedRef<FControlUpdate>>(MakeShared<FBatteryPercentageUpdate>());
    }
    else if (InAddressPath == UE::CPS::AddressPaths::GThermalState)
    {
        return TProtocolResult<TSharedRef<FControlUpdate>>(MakeShared<FThermalStateUpdate>());
    }
    else
    {
        return FCaptureProtocolError(TEXT("Unknown update arrived"));
    }
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

FControlUpdate::FControlUpdate(FString InAddressPath)
    : AddressPath(MoveTemp(InAddressPath))
{
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const FString& FControlUpdate::GetAddressPath() const
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
    return AddressPath;
}

TProtocolResult<void> FControlUpdate::Parse(TSharedPtr<FJsonObject> InBody)
{
    if (InBody.IsValid() && !InBody->Values.IsEmpty())
    {
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
        return FCaptureProtocolError("Update must NOT have a body");
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
    }

    return ResultOk;
}

FSessionStopped::FSessionStopped()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlUpdate(UE::CPS::AddressPaths::GSessionStopped)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

FRecordingStatusUpdate::FRecordingStatusUpdate()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlUpdate(UE::CPS::AddressPaths::GRecordingStatus)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

TProtocolResult<void> FRecordingStatusUpdate::Parse(TSharedPtr<FJsonObject> InBody)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
    CHECK_PARSE(FJsonUtility::ParseBool(InBody, UE::CPS::Properties::GIsRecording, bIsRecording));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

    return ResultOk;
}

bool FRecordingStatusUpdate::IsRecording() const
{
    return bIsRecording;
}

TProtocolResult<void> FBaseTakeUpdate::Parse(TSharedPtr<FJsonObject> InBody)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	CHECK_PARSE(FJsonUtility::ParseString(InBody, UE::CPS::Properties::GName, TakeName));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	return ResultOk;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
const FString& FBaseTakeUpdate::GetTakeName() const
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
	return TakeName;
}

FTakeAddedUpdate::FTakeAddedUpdate()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	: FBaseTakeUpdate(UE::CPS::AddressPaths::GTakeAdded)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

FTakeRemovedUpdate::FTakeRemovedUpdate()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	: FBaseTakeUpdate(UE::CPS::AddressPaths::GTakeRemoved)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

FTakeUpdatedUpdate::FTakeUpdatedUpdate()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	: FBaseTakeUpdate(UE::CPS::AddressPaths::GTakeUpdated)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

FDiskCapacityUpdate::FDiskCapacityUpdate()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlUpdate(UE::CPS::AddressPaths::GDiskCapacity)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

TProtocolResult<void> FDiskCapacityUpdate::Parse(TSharedPtr<FJsonObject> InBody)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
    CHECK_PARSE(FJsonUtility::ParseNumber(InBody, UE::CPS::Properties::GTotal, Total));
    CHECK_PARSE(FJsonUtility::ParseNumber(InBody, UE::CPS::Properties::GRemaining, Remaining));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

    return ResultOk;
}

uint64 FDiskCapacityUpdate::GetTotal() const
{
    return Total;
}

uint64 FDiskCapacityUpdate::GetRemaining() const
{
    return Remaining;
}

FBatteryPercentageUpdate::FBatteryPercentageUpdate()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlUpdate(UE::CPS::AddressPaths::GBattery)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

TProtocolResult<void> FBatteryPercentageUpdate::Parse(TSharedPtr<FJsonObject> InBody)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
    CHECK_PARSE(FJsonUtility::ParseNumber(InBody, UE::CPS::Properties::GLevel, Level));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

    return ResultOk;
}

float FBatteryPercentageUpdate::GetLevel() const
{
    return Level;
}

FThermalStateUpdate::FThermalStateUpdate()
PRAGMA_DISABLE_DEPRECATION_WARNINGS
    : FControlUpdate(UE::CPS::AddressPaths::GThermalState)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

TProtocolResult<void> FThermalStateUpdate::Parse(TSharedPtr<FJsonObject> InBody)
{
    FString StateStr;
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
    CHECK_PARSE(FJsonUtility::ParseString(InBody, UE::CPS::Properties::GState, StateStr));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

    State = ConvertState(StateStr);
    if (State == EState::Invalid)
    {
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
        return FCaptureProtocolError("Invalid thermal state provided: " + StateStr);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
    }

    return ResultOk;
}

FThermalStateUpdate::EState FThermalStateUpdate::GetState() const
{
    return State;
}

FThermalStateUpdate::EState FThermalStateUpdate::ConvertState(const FString& InStateString)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
    if (InStateString == UE::CPS::Properties::GNominal)
    {
        return EState::Nominal;
    }
    else if (InStateString == UE::CPS::Properties::GFair)
    {
        return EState::Fair;
    }
    else if (InStateString == UE::CPS::Properties::GSerious)
    {
        return EState::Serious;
    }
    else if (InStateString == UE::CPS::Properties::GCritical)
    {
        return EState::Critical;
    }
    else
    {
        return EState::Invalid;
    }
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}
