// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassRepresentationDebug.h"

#if WITH_MASSGAMEPLAY_DEBUG

#include "DrawDebugHelpers.h"
#include "MassCommonFragments.h"
#include "Mass/ExecutionContext.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationTypes.h"
#include "Math/Color.h"
#include "VisualLogger/VisualLogger.h"

namespace UE::Mass::Representation::Debug
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	// Defined only so existing references still compile and link. The engine does not read it.
	// It stays a separate writable copy because the old symbol was writable and cannot alias the const RepresentationTypeColors.
	FColor RepresentationColors[] =
	{
		FColor::Red,
		FColor::Yellow,
		FColor::Cyan,
		FColor::Emerald,
		FColor::White,
	};
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	static const FColor& GetRepresentationTypeColor(const EMassRepresentationType RepresentationType)
	{
		check((uint8)RepresentationType <= (uint8)EMassRepresentationType::None);
		return UE::Mass::Representation::RepresentationTypeColors[(uint8)RepresentationType];
	}

	int32 DebugRepresentation = 0;
	FAutoConsoleVariableRef CVarDebugRepresentation(TEXT("mass.debug.Representation"), DebugRepresentation, TEXT("Debug current representation 0 = Off, 1 = Debug Draw, 2 = VisLog, 3 = Both"), ECVF_Cheat);

	float DebugRepresentationMaxSignificance = float(EMassLOD::Max);
	FAutoConsoleVariableRef CVarDebugRepresentationMaxSignificance(TEXT("mass.debug.Representation.MaxSignificance"), DebugRepresentationMaxSignificance, TEXT("Max LODSignificance for entities to draw / vislog with mass.debug.Representation enabled"), ECVF_Cheat);

	int32 DebugRepresentationLOD = 0;
	FAutoConsoleVariableRef CVarDebugRepresentationLOD(TEXT("mass.debug.RepresentationLOD"), DebugRepresentationLOD, TEXT("Debug representation LOD 0 = Off, 1 = Debug Draw, 2 = VisLog, 3 = Both"), ECVF_Cheat);

	float DebugRepresentationLODMaxSignificance = float(EMassLOD::Max);
	FAutoConsoleVariableRef CVarDebugRepresentationLODMaxSignificance(TEXT("mass.debug.RepresentationLOD.MaxSignificance"), DebugRepresentationLODMaxSignificance, TEXT("Max LODSignificance for entities to draw / vislog with mass.debug.RepresentationLOD enabled"), ECVF_Cheat);

	void DebugDisplayRepresentation(FMassExecutionContext& Context, TConstArrayView<FMassRepresentationLODFragment> RepresentationLODList, TConstArrayView<FMassRepresentationFragment> RepresentationList, TConstArrayView<FTransformFragment> LocationList, UWorld* World)
	{
#if UE_ENABLE_DEBUG_DRAWING
		for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			const FMassRepresentationLODFragment& RepresentationLOD = RepresentationLODList[EntityIt];
			if (RepresentationLOD.LODSignificance <= UE::Mass::Representation::Debug::DebugRepresentationMaxSignificance)
			{
				const FMassRepresentationFragment& Representation = RepresentationList[EntityIt];
				const FTransformFragment& EntityLocation = LocationList[EntityIt];
				DrawDebugSolidBox(World
					, EntityLocation.GetTransform().GetLocation() + FVector(0.0f, 0.0f, 150.0f)
					, FVector(25.0f)
					, GetRepresentationTypeColor(Representation.CurrentRepresentation));
			}
		}
#endif // UE_ENABLE_DEBUG_DRAWING
	}

	void VisLogRepresentation(FMassExecutionContext& Context, TConstArrayView<FMassRepresentationLODFragment> RepresentationLODList, TConstArrayView<FMassRepresentationFragment> RepresentationList, TConstArrayView<FTransformFragment> LocationList, UObject* LogOwner)
	{
#if ENABLE_VISUAL_LOG
		for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
		{
			const FMassRepresentationLODFragment& RepresentationLOD = RepresentationLODList[EntityIt];
			if (RepresentationLOD.LODSignificance <= UE::Mass::Representation::Debug::DebugRepresentationMaxSignificance)
			{
				const FTransformFragment& EntityLocation = LocationList[EntityIt];
				const FMassRepresentationFragment& Representation = RepresentationList[EntityIt];
				const int32 CurrentRepresentationIdx = (int32)Representation.CurrentRepresentation;
				const int32 PrevRepresentationIdx = (int32)Representation.PrevRepresentation;
				const FColor& RepresentationColor = GetRepresentationTypeColor(Representation.CurrentRepresentation);
				// Add 20cm +Z offset to draw above mass.debug.RepresentationLOD so they can be viewed together
				UE_CVLOG_LOCATION(Representation.CurrentRepresentation == Representation.PrevRepresentation
					, LogOwner, LogMassRepresentation, Verbose
					, EntityLocation.GetTransform().GetLocation() + FVector(0.0f, 0.0f, 20.0f), 20, RepresentationColor
					, TEXT("%s %d"), *Context.GetEntity(EntityIt).DebugGetDescription(), CurrentRepresentationIdx);
				UE_CVLOG_LOCATION(Representation.CurrentRepresentation != Representation.PrevRepresentation
					, LogOwner, LogMassRepresentation, Verbose
					, EntityLocation.GetTransform().GetLocation() + FVector(0.0f, 0.0f, 20.0f), 20, RepresentationColor
					, TEXT("%s %d -> %d"), *Context.GetEntity(EntityIt).DebugGetDescription(), PrevRepresentationIdx, CurrentRepresentationIdx);
			}
		}
#endif // ENABLE_VISUAL_LOG
	}
}

#endif // WITH_MASSGAMEPLAY_DEBUG
