// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace TraceAnalysisCore
{

/**
 * The single axis on which the two frontends diverge for records that live in typed session
 * structures. Shared by the CPU and counter providers.
 */
enum class ERetentionPolicy : uint8
{
	RetainInSession, // server: append typed records into the session maps; nothing emitted
	StreamAndEmit,   // CLI: filter + stream during analysis; CLI-policy hooks active
};

} // namespace TraceAnalysisCore
