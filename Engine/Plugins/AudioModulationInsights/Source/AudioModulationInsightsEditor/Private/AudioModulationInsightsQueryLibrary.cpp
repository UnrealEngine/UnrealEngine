// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "AudioModulationInsightsQueryLibrary.h"

#include "AudioInsightsQuerySubsystem.h"
#include "AudioModulationInsightsQueries.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AudioModulationInsightsQueryLibrary)

namespace AudioModulationInsightsQueryLibraryPrivate
{
	// Raises for a null subsystem when called from script; a direct C++ call only returns false.
	bool RequireSubsystem(const TCHAR* InFunctionName, const UAudioInsightsQuerySubsystem* InSubsystem)
	{
		if (InSubsystem == nullptr)
		{
			UAudioInsightsQuerySubsystem::RaiseQueryError(InFunctionName, TEXT("Subsystem must be the Audio Insights query subsystem, not null."));

			return false;
		}

		return true;
	}
} // namespace AudioModulationInsightsQueryLibraryPrivate

TArray<FAudioModulationInsightsModulator> UAudioModulationInsightsQueryLibrary::FindModulators(UAudioInsightsQuerySubsystem* Subsystem, const FAudioModulationInsightsModulatorFilter& Filter)
{
	using namespace AudioModulationInsightsQueryLibraryPrivate;

	const TCHAR* const FunctionName = GET_FUNCTION_NAME_STRING_CHECKED(UAudioModulationInsightsQueryLibrary, FindModulators);

	if (!RequireSubsystem(FunctionName, Subsystem) || !Subsystem->RequireAudioInsightsAvailable(FunctionName) || !Subsystem->RequireKnownDevice(FunctionName, Filter.DeviceId) || !Subsystem->RequireAnalysisActive(FunctionName))
	{
		return {};
	}

	return AudioModulationInsights::Queries::FindModulators(Filter);
}

TArray<FAudioInsightsHistorySeries> UAudioModulationInsightsQueryLibrary::GetModulatorHistory(UAudioInsightsQuerySubsystem* Subsystem, const FAudioModulationInsightsModulatorFilter& Filter, const TArray<EAudioModulationInsightsModulatorParameter>& Parameters, double StartTime, double EndTime)
{
	using namespace AudioModulationInsightsQueryLibraryPrivate;

	const TCHAR* const FunctionName = GET_FUNCTION_NAME_STRING_CHECKED(UAudioModulationInsightsQueryLibrary, GetModulatorHistory);

	if (!RequireSubsystem(FunctionName, Subsystem) || !Subsystem->RequireAudioInsightsAvailable(FunctionName) || !Subsystem->RequireTimeRange(FunctionName, StartTime, EndTime) || !Subsystem->RequireDeviceIdInRange(FunctionName, Filter.DeviceId) || !Subsystem->RequireAnalysisActive(FunctionName))
	{
		return {};
	}

	return AudioModulationInsights::Queries::GetModulatorHistory(Filter, Parameters, StartTime, EndTime);
}

TArray<FAudioModulationInsightsDestination> UAudioModulationInsightsQueryLibrary::FindModulationDestinations(UAudioInsightsQuerySubsystem* Subsystem, const FAudioModulationInsightsDestinationFilter& Filter)
{
	using namespace AudioModulationInsightsQueryLibraryPrivate;

	const TCHAR* const FunctionName = GET_FUNCTION_NAME_STRING_CHECKED(UAudioModulationInsightsQueryLibrary, FindModulationDestinations);

	if (!RequireSubsystem(FunctionName, Subsystem) || !Subsystem->RequireAudioInsightsAvailable(FunctionName) || !Subsystem->RequireKnownDevice(FunctionName, Filter.DeviceId) || !Subsystem->RequireAnalysisActive(FunctionName))
	{
		return {};
	}

	return AudioModulationInsights::Queries::FindModulationDestinations(Filter);
}

TArray<FAudioInsightsHistorySeries> UAudioModulationInsightsQueryLibrary::GetModulationDestinationHistory(UAudioInsightsQuerySubsystem* Subsystem, const FAudioModulationInsightsDestinationFilter& Filter, const TArray<EAudioModulationInsightsDestinationParameter>& Parameters, double StartTime, double EndTime)
{
	using namespace AudioModulationInsightsQueryLibraryPrivate;

	const TCHAR* const FunctionName = GET_FUNCTION_NAME_STRING_CHECKED(UAudioModulationInsightsQueryLibrary, GetModulationDestinationHistory);

	if (!RequireSubsystem(FunctionName, Subsystem) || !Subsystem->RequireAudioInsightsAvailable(FunctionName) || !Subsystem->RequireTimeRange(FunctionName, StartTime, EndTime) || !Subsystem->RequireDeviceIdInRange(FunctionName, Filter.DeviceId) || !Subsystem->RequireAnalysisActive(FunctionName))
	{
		return {};
	}

	return AudioModulationInsights::Queries::GetModulationDestinationHistory(Filter, Parameters, StartTime, EndTime);
}
