// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MHTechTrackingObservationUtils.h"

#include "MHTechCurveController.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"

namespace UE::MetaHuman::LandmarkTracking
{
	namespace
	{
		// Remap only this private observation archive. Global redirects would affect MHA when both plugins are enabled.
		class FContourReader : public FObjectAndNameAsStringProxyArchive
		{
		public:
			explicit FContourReader(FArchive& Inner) : FObjectAndNameAsStringProxyArchive(Inner, false)
			{
			}

			virtual FArchive& operator<<(FName& Name) override
			{
				FNameAsStringProxyArchive::operator<<(Name);
				if (Name == TEXT("ControlVertex") || Name == TEXT("CustomMeshControlVertex"))
				{
					Name = TEXT("MHTechControlVertex");
				}
				else if (Name == TEXT("ReducedContour") || Name == TEXT("CustomMeshReducedContour"))
				{
					Name = TEXT("MHTechReducedContour");
				}
				else if (Name == TEXT("/Script/MetaHumanCore") || Name == TEXT("/Script/MetaHumanTechEditInteractiveTools"))
				{
					Name = TEXT("/Script/MetaHumanTechLandmarkTracking");
				}
				return *this;
			}
		};
	}

	bool LoadController(const FMHTechTrackingObservation& Observation, FMHTechCurveController& Controller)
	{
		if (Observation.ControllerData.IsEmpty())
		{
			return false;
		}
		FMemoryReader Reader(Observation.ControllerData);
		FContourReader Ar(Reader);
		Controller.GetContourData()->Serialize(Ar);
		return !Ar.IsError() && Ar.Tell() == Observation.ControllerData.Num();
	}

	void UpdateVisibleCurves(FMHTechTrackingObservation& Observation, FMHTechCurveController& Controller)
	{
		// Match GetTrackingContours and the curve editor, including manually edited splines.
		// Raw controller data also contains hidden/default contours and endpoint entries.
		Observation.Curves.Reset();
		for (const TPair<FString, TArray<FVector2D>>& Pair : Controller.GetDensePointsForVisibleCurves())
		{
			Observation.Curves.Add(Pair.Key, { Pair.Value });
		}
	}

	void SaveController(FMHTechTrackingObservation& Observation, FMHTechCurveController& Controller)
	{
		UMHTechContourState* Data = Controller.GetContourData();
		UpdateVisibleCurves(Observation, Controller);
		Observation.ControlVertices.Reset();
		for (const TPair<FString, FMHTechReducedContour>& Pair : Data->ReducedContourData)
		{
			TArray<FVector2D>& Points = Observation.ControlVertices.Add(Pair.Key).Points;
			for (const FMHTechControlVertex& Vertex : Pair.Value.ControlVertices)
			{
				Points.Add(Vertex.PointPosition);
			}
		}
		Observation.ControllerData.Reset();
		FMemoryWriter Writer(Observation.ControllerData);
		constexpr bool bLoadIfFindFails = false;
		FObjectAndNameAsStringProxyArchive Ar(Writer, bLoadIfFindFails);
		Data->Serialize(Ar);
	}

}
