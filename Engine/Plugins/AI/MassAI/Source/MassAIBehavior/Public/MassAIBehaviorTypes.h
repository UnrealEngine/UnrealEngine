// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logging/LogMacros.h"
#include "MassCommonTypes.h"
#include "VisualLogger/VisualLogger.h"

MASSAIBEHAVIOR_API DECLARE_LOG_CATEGORY_EXTERN(LogMassBehavior, Warning, All);

namespace UE::Mass::ProcessorGroupNames
{
	const FName UpdateAnnotationTags = FName(TEXT("UpdateAnnotationTags"));
}

/**
 * Helper macros that could be used inside FMassStateTreeEvaluators and FMassStateTreeTasks.
 * Requirements is a property or parameters with the following declaration: FStateTreeExecutionContext& Context
 * These macros should be used to standardize the output format and simplify code at call site.
 * They could also easily be changed from UE_(C)VLOG to UE_(C)VLOG_UELOGF (or any other implementation) in one go.
 *  e.g. the following:
 *		#if WITH_MASSGAMEPLAY_DEBUG
 *			const FMassStateTreeExecutionContext& MassContext = static_cast<FMassStateTreeExecutionContext&>(Context);
 *			UE_VLOG(MassContext.GetOwner(), LogMassBehavior, Log, TEXT("Entity [%s]: Starting action: %s"), *MassContext.GetEntity().DebugGetDescription(), *StaticEnum<ESomeActionEnum>()->GetValueAsString(SomeActionEnumValue));
 *		#endif // WITH_MASSGAMEPLAY_DEBUG
 *
 *	could be replaced by:
 *		MASSBEHAVIOR_CLOGF(bDisplayDebug, Log, "Starting action: %ls", *StaticEnum<ESomeActionEnum>()->GetValueAsString(SomeActionEnumValue));
 */
#if WITH_MASSGAMEPLAY_DEBUG
#define MASSBEHAVIOR_LOGF(Verbosity, Format, ...) UE_VLOG_UELOGF(static_cast<const FMassStateTreeExecutionContext&>(Context).GetOwner(), LogMassBehavior, Verbosity, \
	"Entity [%ls][%ls] " Format, *static_cast<const FMassStateTreeExecutionContext&>(Context).GetEntity().DebugGetDescription(), *StaticStruct()->GetName(), ##__VA_ARGS__)
#define MASSBEHAVIOR_CLOGF(Condition, Verbosity, Format, ...) UE_CVLOG_UELOGF((Condition), static_cast<const FMassStateTreeExecutionContext&>(Context).GetOwner(), LogMassBehavior, Verbosity, \
	"Entity [%ls][%ls] " Format, *static_cast<const FMassStateTreeExecutionContext&>(Context).GetEntity().DebugGetDescription(), *StaticStruct()->GetName(), ##__VA_ARGS__)
// The deprecated wide-format spellings expand through UE_PRIVATE_VLOG_UELOG rather than the deprecated
// UE_VLOG_UELOG/UE_CVLOG_UELOG, so that a call site is told about MASSBEHAVIOR_LOG and not about its implementation.
#define MASSBEHAVIOR_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "MASSBEHAVIOR_LOG has been deprecated, please use MASSBEHAVIOR_LOGF instead.") UE_PRIVATE_VLOG_UELOG(static_cast<const FMassStateTreeExecutionContext&>(Context).GetOwner(), LogMassBehavior, Verbosity, \
	TEXT("Entity [%s][%s] ") Format, *static_cast<const FMassStateTreeExecutionContext&>(Context).GetEntity().DebugGetDescription(), *StaticStruct()->GetName(), ##__VA_ARGS__)
#define MASSBEHAVIOR_CLOG(Condition, Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "MASSBEHAVIOR_CLOG has been deprecated, please use MASSBEHAVIOR_CLOGF instead.") if (Condition) { UE_PRIVATE_VLOG_UELOG(static_cast<const FMassStateTreeExecutionContext&>(Context).GetOwner(), LogMassBehavior, Verbosity, \
	TEXT("Entity [%s][%s] ") Format, *static_cast<const FMassStateTreeExecutionContext&>(Context).GetEntity().DebugGetDescription(), *StaticStruct()->GetName(), ##__VA_ARGS__); }
#else
#define MASSBEHAVIOR_LOGF(Verbosity, Format, ...)
#define MASSBEHAVIOR_CLOGF(Condition, Verbosity, Format, ...)
#define MASSBEHAVIOR_LOG(Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "MASSBEHAVIOR_LOG has been deprecated, please use MASSBEHAVIOR_LOGF instead.")
#define MASSBEHAVIOR_CLOG(Condition, Verbosity, Format, ...) UE_DEPRECATED_MACRO(6.0, "MASSBEHAVIOR_CLOG has been deprecated, please use MASSBEHAVIOR_CLOGF instead.")
#endif // WITH_MASSGAMEPLAY_DEBUG
