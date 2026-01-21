// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/AnsiString.h"

// TraceAnalysis
#include "Trace/Analysis.h"
#include "Trace/DataStream.h"
#include "Trace/OutDataStream.h"

#include <limits>

namespace TraceServices {

struct FTrimParameters
{
	/**
	 * The start time filter.
	 * The analysis will ignore non-important events with timestamp < StartTime.
	 */
	double StartTime = -std::numeric_limits<double>::infinity();

	/**
	 * The end time filter.
	 * The analysis will stop when a first non-important event with timestamp > EndTime is detected.
	 */
	double EndTime = +std::numeric_limits<double>::infinity();

	/**
	 * Comma separated list of trace events to include.
	 * The events are specified as "logger.event" wildcard patterns.
	 * Example: "$trace.*,cpu.*".
	 * If specified, only the trace events with name that matches one of the patterns in the Include string will be included.
	 * Empty string (default) is equivalent with "*.*" (include all).
	 */
	FAnsiString Include;

	/**
	 * Comma separated list of trace events to exclude.
	 * The events are specified as "logger.event" wildcard patterns.
	 * Example: "$trace.*,cpu.*".
	 * If specified, the trace events with name that matches one of the pattern in the Exclude string will be excluded.
	 */
	FAnsiString Exclude;
};

/**
 * Trims a trace stream using the provided parameters.
 * The function starts the trimming process and returns the FAnalysisProcessor. The caller is responsible for waiting the processor to complete.
 *
 * @param Parameters The trim process parameters
 * @param InputDataStream The input data stream
 * @param OutputDataStream The output data stream
 * @returns the analysis processor object
 */
TRACESERVICES_API UE::Trace::FAnalysisProcessor TrimAsync(FTrimParameters& Parameters, UE::Trace::IInDataStream& InputDataStream, UE::Trace::IOutDataStream& OutputDataStream);

/**
 * Trims a trace stream using the provided parameters.
 * The function waits for the trimming process to complete, before returning.
 *
 * @param Parameters The trim process parameters
 * @param InputDataStream The input data stream
 * @param OutputDataStream The output data stream
 * @returns 0 if the trim process is completed successfully, non-zero otherwise
 */
TRACESERVICES_API int32 Trim(FTrimParameters& Parameters, UE::Trace::IInDataStream& InputDataStream, UE::Trace::IOutDataStream& OutputDataStream);

} // namespace TraceServices
