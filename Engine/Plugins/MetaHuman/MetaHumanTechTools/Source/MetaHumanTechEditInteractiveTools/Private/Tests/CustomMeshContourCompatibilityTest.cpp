// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "MHTechTrackingObservationUtils.h"

#include "MHTechCurveController.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	// Emit the pre-port schema names, without requiring the old module in the verification project.
	class FLegacyContourWriter : public FObjectAndNameAsStringProxyArchive
	{
	public:
		FLegacyContourWriter(FArchive& Inner, bool bInOriginalSchema) : FObjectAndNameAsStringProxyArchive(Inner, false), bOriginalSchema(bInOriginalSchema)
		{
		}

		virtual FArchive& operator<<(FName& Name) override
		{
			FName Legacy = Name;
			if (Name == TEXT("MHTechControlVertex"))
			{
				Legacy = bOriginalSchema ? TEXT("ControlVertex") : TEXT("CustomMeshControlVertex");
			}
			else if (Name == TEXT("MHTechReducedContour"))
			{
				Legacy = bOriginalSchema ? TEXT("ReducedContour") : TEXT("CustomMeshReducedContour");
			}
			else if (Name == TEXT("/Script/MetaHumanTechLandmarkTracking"))
			{
				Legacy = bOriginalSchema ? TEXT("/Script/MetaHumanCore") : TEXT("/Script/MetaHumanTechEditInteractiveTools");
			}
			return FNameAsStringProxyArchive::operator<<(Legacy);
		}

	private:
		bool bOriginalSchema;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCustomMeshContourCompatibilityTest, "MetaHuman.CustomMeshTool.ContourCompatibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCustomMeshContourCompatibilityTest::RunTest(const FString&)
{
	TStrongObjectPtr<UMHTechContourState> Source(NewObject<UMHTechContourState>());
	FTrackingContour& Curve = Source->FrameTrackingContourData.TrackingContours.Add(TEXT("lip"));
	Curve.StartPointName = TEXT("left");
	Curve.EndPointName = TEXT("right");
	Curve.State.bVisible = true;
	Curve.State.bActive = true;
	Curve.DensePoints = { FVector2D(1, 2), FVector2D(7, 8) };
	Source->FrameTrackingContourData.TrackingContours.Add(TEXT("left")).DensePoints = { FVector2D(1, 2) };
	Source->FrameTrackingContourData.TrackingContours.Add(TEXT("right")).DensePoints = { FVector2D(7, 8) };
	FMHTechControlVertex& Control = Source->ReducedContourData.Add(TEXT("lip")).ControlVertices.AddDefaulted_GetRef();
	Control.PointPosition = FVector2D(3.125, 4.875);
	Control.PointId = 123;
	Control.CurveNames = { TEXT("lip") };
	const FMHTechControlVertex ExpectedControl = Control;
	Source->ReducedContourData.Add(TEXT("hidden")).ControlVertices.Add(ExpectedControl);
	Source->ManuallyModifiedCurves.Add(TEXT("lip"));
	Source->ContourDataConfigVersion = TEXT("1.2.0");
	// Exercise the original MHA schema, the tool-local schema, and the extracted module schema.
	for (int32 Schema = 0; Schema < 3; ++Schema)
	{
		AddInfo(FString::Printf(TEXT("Observation schema %d"), Schema));
		FMHTechTrackingObservation Legacy;
		FMemoryWriter Writer(Legacy.ControllerData);
		FLegacyContourWriter Ar(Writer, Schema == 0);
		if (Schema < 2)
		{
			Source->Serialize(Ar);
		}
		else
		{
			FMHTechCurveController SourceController(Source.Get());
			UE::MetaHuman::LandmarkTracking::SaveController(Legacy, SourceController);
		}
		TStrongObjectPtr<UMHTechContourState> Restored(NewObject<UMHTechContourState>());
		FMHTechCurveController Controller(Restored.Get());
		if (!TestTrue(TEXT("Legacy property tags load without the old module"), UE::MetaHuman::LandmarkTracking::LoadController(Legacy, Controller)))
		{
			return false;
		}
		const FMHTechReducedContour* Reduced = Restored->ReducedContourData.Find(TEXT("lip"));
		TestNotNull(TEXT("Legacy reduced contour is retained"), Reduced);
		if (Reduced == nullptr)
		{
			return false;
		}
		if (!TestEqual(TEXT("Legacy reduced controls are retained"), Reduced->ControlVertices.Num(), 1))
		{
			return false;
		}
		TestEqual(TEXT("Exact edited control position"), Reduced->ControlVertices[0].PointPosition, ExpectedControl.PointPosition);
		TestEqual(TEXT("Stable point identifier"), Reduced->ControlVertices[0].PointId, ExpectedControl.PointId);
		TestTrue(TEXT("Shared endpoint membership"), Reduced->ControlVertices[0].CurveNames == ExpectedControl.CurveNames);
		TestTrue(TEXT("Hidden controls survive"), Restored->ReducedContourData.Contains(TEXT("hidden")));
		TestTrue(TEXT("Manual edit state survives"), Restored->ManuallyModifiedCurves.Contains(TEXT("lip")));
		const FTrackingContour* LoadedCurve = Restored->FrameTrackingContourData.TrackingContours.Find(TEXT("lip"));
		TestNotNull(TEXT("Curve survives"), LoadedCurve);
		if (LoadedCurve == nullptr)
		{
			return false;
		}
		TestTrue(TEXT("Curve endpoints and visibility survive"),
			LoadedCurve->StartPointName == TEXT("left") && LoadedCurve->EndPointName == TEXT("right") && LoadedCurve->State.bVisible);
		TestEqual(TEXT("Configuration version survives"), Restored->ContourDataConfigVersion, Source->ContourDataConfigVersion);
	}
	return true;
}
#endif
