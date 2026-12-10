// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassCommonTypes.h"
#include "Containers/ArrayView.h"

#if WITH_MASSGAMEPLAY_DEBUG

#include "Math/Color.h"

class UWorld;
struct FMassExecutionContext;
struct FMassRepresentationFragment;
struct FMassRepresentationLODFragment;
struct FTransformFragment;

namespace UE::Mass::Representation::Debug
{
	extern MASSREPRESENTATION_API int32 DebugRepresentation;
	extern MASSREPRESENTATION_API float DebugRepresentationMaxSignificance;

	extern MASSREPRESENTATION_API int32 DebugRepresentationLOD;
	extern MASSREPRESENTATION_API float DebugRepresentationLODMaxSignificance;

	void DebugDisplayRepresentation(FMassExecutionContext& Context, TConstArrayView<FMassRepresentationLODFragment> RepresentationLODList, TConstArrayView<FMassRepresentationFragment> RepresentationList, TConstArrayView<FTransformFragment> LocationList, UWorld* World);

	void VisLogRepresentation(FMassExecutionContext& Context, TConstArrayView<FMassRepresentationLODFragment> RepresentationLODList, TConstArrayView<FMassRepresentationFragment> RepresentationList, TConstArrayView<FTransformFragment> LocationList, UObject* LogOwner);

	//-----------------------------------------------------------------------------
	// DEPRECATED
	//-----------------------------------------------------------------------------
	UE_DEPRECATED(6.0, "No longer read by the Mass debug display, so writing to it has no effect. "
		"Read UE::Mass::Representation::RepresentationTypeColors instead (const, no runtime override).")
	extern MASSREPRESENTATION_API FColor RepresentationColors[];
}

#endif // WITH_MASSGAMEPLAY_DEBUG
