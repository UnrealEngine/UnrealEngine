// Copyright Epic Games, Inc. All Rights Reserved.

#include "Curves/Spline.h"

#include "Components/SplineComponent.h"	// for FSplineCurves, ideally removed
#include "UObject/FortniteMainBranchObjectVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Spline)

namespace UE::Spline
{

int32 GImplementation = 0;
#if WITH_EDITOR
static FSimpleMulticastDelegate& GetOnSplineImplementationChanged()
{
	static FSimpleMulticastDelegate OnSplineImplementationChanged;
	return OnSplineImplementationChanged;
};
static void SplineImplementationSink(IConsoleVariable*)
{
	static int32 GPreviousImplementation = -1;
	if (GPreviousImplementation != GImplementation)
	{
		GImplementation = FMath::Clamp(GImplementation, 0, 2);
		GetOnSplineImplementationChanged().Broadcast();
		GPreviousImplementation = GImplementation;
	}
}
FAutoConsoleVariableRef CVarSplineImplementation(
	TEXT("Spline.Implementation"),
	GImplementation,
	TEXT("0) Not Implemented - 1) Legacy Implementation - 2) New Implementation"),
	FConsoleVariableDelegate::CreateStatic(&SplineImplementationSink)
);
#endif
	
}

FSpline::FSpline()
: CurrentImplementation(UE::Spline::GImplementation)
, Version(0xffffffff)
{
#if WITH_EDITOR
	PreviousImplementation = UE::Spline::GImplementation;
#endif
	
	switch (CurrentImplementation)
	{
	default:	// Intentionally doing nothing
		break;
	case 1:
		LegacyData = MakeShared<FLegacySpline>();
		break;
	case 2:
		// todo: implement for new spline
		break;
	}

#if WITH_EDITOR
	OnSplineImplementationChangedHandle = UE::Spline::GetOnSplineImplementationChanged().AddRaw(this, &FSpline::OnSplineImplementationChanged);
#endif
}

FSpline::FSpline(const FSpline& Other)
	: FSpline()
{
	*this = Other;
}

FSpline& FSpline::operator=(const FSpline& Other)
{
	CurrentImplementation = Other.CurrentImplementation;

	switch (CurrentImplementation)
	{
	default:
		break;
	case 1:
		if (Other.LegacyData)
			{ LegacyData = MakeShared<FLegacySpline>(*Other.LegacyData); }
		else
			{ LegacyData = MakeShared<FLegacySpline>(); }
		break;
	case 2:
		// if (Other.NewData)
		// 	{ NewData = MakeShared<FHermiteSpline>(*Other.NewData); }
		// else
		// 	{ NewData = MakeShared<FHermiteSpline>(); }
		break;
	}
	
	return *this;
}

FSpline::~FSpline()
{
#if WITH_EDITOR
	if (OnSplineImplementationChangedHandle.IsValid())
	{
		UE::Spline::GetOnSplineImplementationChanged().Remove(OnSplineImplementationChangedHandle);
		OnSplineImplementationChangedHandle.Reset();
	}
#endif
}

FSpline FSpline::FromSplineCurves(const FSplineCurves& InSpline)
{
	FSpline NewSpline;
	
#if WITH_EDITOR
	NewSpline.PreviousImplementation = UE::Spline::GImplementation;
#endif
	NewSpline.CurrentImplementation = UE::Spline::GImplementation;

	switch (NewSpline.CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		break;
	case 1:
		NewSpline.LegacyData = MakeShared<FLegacySpline>(FLegacySpline::FromSplineCurves(InSpline));
		break;
	case 2:
		// todo: implement for new spline
		break;
	}
	
	return NewSpline;
}

void FSpline::AddPoint(const FSplinePoint& InPoint)
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		break;
	case 1:
		LegacyData->AddPoint(InPoint);
		break;
	case 2:
		// todo: implement for new spline
		break;
	}
}

void FSpline::AddPointAtIndex(const FSplinePoint& InPoint, int32 Index)
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		break;
	case 1:
		LegacyData->AddPointAtIndex(InPoint, Index);
		break;
	case 2:
		// todo: implement for new spline
		break;
	}
}

FSplinePoint FSpline::GetPoint(const int32 Index) const
{
	switch (CurrentImplementation)
	{
	default:
		return FSplinePoint();
	case 1:
		return LegacyData->GetPoint(Index);
	case 2:
		// todo: implement for new spline
		return FSplinePoint();
	}
}

void FSpline::RemovePoint(const int32 Index)
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		break;
	case 1:
		LegacyData->RemovePoint(Index);
		break;
	case 2:
		// todo: implement for new spline
		break;
	}
}

void FSpline::SetLocation(int32 PointIndex, const FVector& InLocation)
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		break;
	case 1:
		LegacyData->SetLocation(PointIndex, InLocation);
		break;
	case 2:
		// todo: implement for new spline
		break;
	}
}

FVector FSpline::GetLocation(const int32 Index) const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return FVector();
	case 1:
		return LegacyData->GetLocation(Index);
	case 2:
		// todo: implement for new spline
		return FVector();
	}
}

void FSpline::SetInTangent(const int32 Index, const FVector& InTangent)
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		break;
	case 1:
		LegacyData->SetInTangent(Index, InTangent);
		break;
	case 2:
		// todo: implement for new spline
		break;
	}
}

FVector FSpline::GetInTangent(const int32 Index) const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return FVector();
	case 1:
		return LegacyData->GetInTangent(Index);
	case 2:
		// todo: implement for new spline
		return FVector();
	}
}

void FSpline::SetOutTangent(const int32 Index, const FVector& OutTangent)
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		break;
	case 1:
		LegacyData->SetOutTangent(Index, OutTangent);
		break;
	case 2:
		// todo: implement for new spline
		break;
	}
}

FVector FSpline::GetOutTangent(const int32 Index) const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return FVector();
	case 1:
		return LegacyData->GetOutTangent(Index);
	case 2:
		// todo: implement for new spline
		return FVector();
	}
}

void FSpline::SetRotation(int32 PointIndex, const FQuat& InRotation)
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		break;
	case 1:
		LegacyData->SetRotation(PointIndex, InRotation);
		break;
	case 2:
		// todo: implement for new spline
		break;
	}
}

FQuat FSpline::GetRotation(const int32 Index) const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return FQuat();
	case 1:
		return LegacyData->GetRotation(Index);
	case 2:
		// todo: implement for new spline
		return FQuat();
	}
}

void FSpline::SetScale(int32 PointIndex, const FVector& InScale)
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		break;
	case 1:
		LegacyData->SetScale(PointIndex, InScale);
		break;
	case 2:
		// todo: implement for new spline
		break;
	}
}

FVector FSpline::GetScale(const int32 Index) const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return FVector(1.0);
	case 1:
		return LegacyData->GetScale(Index);
	case 2:
		// todo: implement for new spline
		return FVector(1.0);
	}
}

void FSpline::SetSplinePointType(int32 PointIndex, EInterpCurveMode Type)
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		break;
	case 1:
		LegacyData->SetSplinePointType(PointIndex, Type);
		break;
	case 2:
		// todo: implement for new spline
		break;
	}
}

EInterpCurveMode FSpline::GetSplinePointType(int32 PointIndex) const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return CIM_Unknown;
	case 1:
		return LegacyData->GetSplinePointType(PointIndex);
	case 2:
		// todo: implement for new spline
		return CIM_Unknown;
	}
}

float FSpline::GetSplinePointParameter(int32 PointIndex) const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return 0.f;
	case 1:
		return LegacyData->GetSplinePointParameter(PointIndex);
	case 2:
		// todo: implement for new spline
		return 0.f;
	}
}

FVector FSpline::Evaluate(float Param) const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return FVector();
	case 1:
		return LegacyData->Evaluate(Param);
	case 2:
		// todo: implement for new spline
		return FVector();
	}
}

FVector FSpline::EvaluateDerivative(float Param) const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return FVector();
	case 1:
		return LegacyData->EvaluateDerivative(Param);
	case 2:
		// todo: implement for new spline
		return FVector();
	}
}

FQuat FSpline::EvaluateRotation(float Param) const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return FQuat();
	case 1:
		return LegacyData->EvaluateRotation(Param);
	case 2:
		// todo: implement for new spline
		return FQuat();
	}
}

FVector FSpline::EvaluateScale(float Param) const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return FVector();
	case 1:
		return LegacyData->EvaluateScale(Param);
	case 2:
		// todo: implement for new spline
		return FVector();
	}	
}

float FSpline::FindNearest(const FVector& InLocation) const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return 0.f;
	case 1:
		return LegacyData->FindNearest(InLocation);
	case 2:
		// todo: implement for new spline
		return 0.f;
	}
}

float FSpline::FindNearestOnSegment(const FVector& InLocation, int32 SegmentIndex) const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return 0.f;
	case 1:
		return LegacyData->FindNearestOnSegment(InLocation, SegmentIndex);
	case 2:
		// todo: implement for new spline
		return 0.f;
	}
}

bool FSpline::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	
	// Data format:

	// Byte 1 - The data format, determine by CurrentImplementation at the time of last save
	// Remaining N Bytes - Spline data (or empty, if byte 0 is 0). The format is determined by byte 1.
	
	if (Ar.IsLoading())
	{
		// using intermediate because I am scared of serializing a 2 bit field.
		int8 PreviousImpl;
		Ar << PreviousImpl;
#if WITH_EDITOR
		PreviousImplementation = PreviousImpl;
#endif

		auto WasEnabled = [PreviousImpl]()
			{ return PreviousImpl != 0; };

		auto WasLegacy = [PreviousImpl]()
        	{ return PreviousImpl == 1; };
		
		if (WasEnabled())
		{
			if (WasLegacy())
			{
				if (IsLegacy())
				{
					// read in the data directly to the legacy variant
					LegacyData = MakeShared<FLegacySpline>();
					Ar << *LegacyData;
				}
				else if (IsNew())
				{
					// read in the data to an intermediate legacy format structure
					FLegacySpline IntermediateData;
					Ar << IntermediateData;
					// convert to new format
				}
				else if (!IsEnabled())
				{
					// read in the data but do nothing
					FLegacySpline IntermediateData;
					Ar << IntermediateData;
				}
			}
			else
			{
				if (IsLegacy())
				{
					// read in the data to a new format structure
					// convert to legacy format variant
				}
				else if (IsNew())
				{
					// read in the data directly to the new variant
				}
				else if (!IsEnabled())
				{
					// read in the data but do nothing
				}
				
				// will implement in followup change.
			}
		}
	}
	else
	{
		uint8 CurrentImpl = CurrentImplementation;
		Ar << CurrentImpl;
		
		if (IsLegacy())
		{
			Ar << *LegacyData;
		}
		else if (IsNew())
		{
			// todo: serialize new variant
		}
	}

	return true;
}

const FInterpCurveVector& FSpline::GetSplinePointsPosition() const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return DummySpline.GetSplinePointsPosition();
	case 1:
		return LegacyData->GetSplinePointsPosition();
	case 2:
		// todo: implement for new spline
		return DummySpline.GetSplinePointsPosition();
	}
}

const FInterpCurveQuat& FSpline::GetSplinePointsRotation() const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return DummySpline.GetSplinePointsRotation();
	case 1:
		return LegacyData->GetSplinePointsRotation();
	case 2:
		// todo: implement for new spline
		return DummySpline.GetSplinePointsRotation();
	}
}

const FInterpCurveVector& FSpline::GetSplinePointsScale() const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return DummySpline.GetSplinePointsScale();
	case 1:
		return LegacyData->GetSplinePointsScale();
	case 2:
		// todo: implement for new spline
		return DummySpline.GetSplinePointsScale();
	}
}

const FInterpCurveFloat& FSpline::GetSplineReparamTable() const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return DummySpline.GetSplineReparamTable();
	case 1:
		return LegacyData->GetSplineReparamTable();
	case 2:
		// todo: implement for new spline
		return DummySpline.GetSplineReparamTable();
	}
}

float FSpline::GetSegmentLength(const int32 Index, const float Param, bool bClosedLoop, const FVector& Scale3D) const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return 0.f;
	case 1:
		return LegacyData->GetSegmentLength(Index, Param, bClosedLoop, Scale3D);
	case 2:
		// todo: implement for new spline
		return 0.f;
	}
}

float FSpline::GetSplineLength() const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return 0.f;
	case 1:
		return LegacyData->GetSplineLength();
	case 2:
		// todo: implement for new spline
		return 0.f;
	}
}

int32 FSpline::GetNumControlPoints() const
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		return 0.f;
	case 1:
		return LegacyData->GetNumControlPoints();
	case 2:
		// todo: implement for new spline
		return 0.f;
	}
}

void FSpline::Reset()
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		break;
	case 1:
		return LegacyData->Reset();
	case 2:
		// todo: implement for new spline
		break;
	}
}
	
void FSpline::ResetRotation()
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		break;
	case 1:
		return LegacyData->ResetRotation();
	case 2:
		// todo: implement for new spline
		break;
	}
}
	
void FSpline::ResetScale()
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		break;
	case 1:
		return LegacyData->ResetRotation();
	case 2:
		// todo: implement for new spline
		break;
	}
}
	
void FSpline::ResetToDefault()
{
	switch (CurrentImplementation)
	{
	default:
		// Intentionally doing nothing
		break;
	case 1:
		return LegacyData->ResetToDefault();
	case 2:
		// todo: implement for new spline
		break;
	}
}

void FSpline::UpdateSpline(const FUpdateSplineParams& InParams)
{
	switch (CurrentImplementation)
    {
    default:
    	// Intentionally doing nothing
    	break;
    case 1:
    	return LegacyData->UpdateSpline(InParams);
    case 2:
    	// todo: implement for new spline
    	break;
    }
}

#if WITH_EDITOR
void FSpline::OnSplineImplementationChanged()
{
	using namespace UE::Spline;

	// This implements a state machine I drew out.
	// I am pretty confident it covers all cases because it handles all edges of a
	// directed digraph (of 3 nodes, the 3 possible states, with self-edges) where edges represent state transitions.

	// Do you see the nice triangle?
	
	if (GImplementation == CurrentImplementation)			// 0->0, 1->1, 2->2
	{
	}
	else if (GImplementation == 0)							// 1->0, 2->0
	{
		LegacyData.Reset();
		// NewData.Reset();
	}
	else if (CurrentImplementation == 0)					// 0->1, 0->2
	{
		// Here we just need to alloc but not copy
		// GImplementation guaranteed to be 1 or 2
		if (GImplementation == 1)
		{
			LegacyData = MakeShared<FLegacySpline>();
		}
		else if (GImplementation == 2)
		{
			// NewData = MakeShared<FHermiteSpline>();
		}
	}
	else if (CurrentImplementation == 1)					// 1->2
	{
		TSharedPtr<FLegacySpline> CurrentData = LegacyData;
		LegacyData.Reset();
		// NewData = MakeShared<FHermiteSpline>(*CurrentData);
	}
	else if (CurrentImplementation == 2)					// 2->1
	{
		// Cannot implement properly yet
		// TSharedPtr<FLegacySpline> CurrentData = NewData;
		// NewData.Reset();
		// LegacyData = MakeShared<FLegacySpline>(*CurrentData);
		
		// This is temporary to make sure LegacyData is always valid when we
		// expect it to be, but this should be removed when above code is active.
		LegacyData = MakeShared<FLegacySpline>();
	}

	CurrentImplementation = GImplementation;
}
#endif




FSpline::FLegacySpline::FLegacySpline()
{
	ResetToDefault();
}

FSpline::FLegacySpline FSpline::FLegacySpline::FromSplineCurves(const FSplineCurves& InSpline)
{
	FLegacySpline NewSpline;
	NewSpline.PositionCurve = InSpline.Position;
	NewSpline.RotationCurve = InSpline.Rotation;
	NewSpline.ScaleCurve = InSpline.Scale;
	NewSpline.ReparamTable = InSpline.ReparamTable;
	return NewSpline;
}

void FSpline::FLegacySpline::AddPoint(const FSplinePoint& InPoint)
{
	auto UpperBound = [this](float Value)
	{
		int32 Count = PositionCurve.Points.Num();
		int32 First = 0;

		while (Count > 0)
		{
			const int32 Middle = Count / 2;
			if (Value >= PositionCurve.Points[First + Middle].InVal)
			{
				First += Middle + 1;
				Count -= Middle + 1;
			}
			else
			{
				Count = Middle;
			}
		}

		return First;
	};
	
	int32 Index = UpperBound(InPoint.InputKey);
	
	PositionCurve.Points.Insert(FInterpCurvePoint<FVector>(
		InPoint.InputKey,
		InPoint.Position,
		InPoint.ArriveTangent,
		InPoint.LeaveTangent,
		ConvertSplinePointTypeToInterpCurveMode(InPoint.Type)
	), Index);

	RotationCurve.Points.Insert(FInterpCurvePoint<FQuat>(
		InPoint.InputKey,
		InPoint.Rotation.Quaternion(),
		FQuat::Identity,
		FQuat::Identity,
		CIM_CurveAuto
	), Index);

	ScaleCurve.Points.Insert(FInterpCurvePoint<FVector>(
		InPoint.InputKey,
		InPoint.Scale,
		FVector::ZeroVector,
		FVector::ZeroVector,
		CIM_CurveAuto
	), Index);
}

void FSpline::FLegacySpline::AddPointAtIndex(const FSplinePoint& InPoint, int32 Index)
{
	const float InKey = (Index == 0) ? 0.0f : GetSplinePointParameter(Index - 1) + 1.0f;
	
	PositionCurve.Points.Insert(FInterpCurvePoint<FVector>(
		InKey,
		InPoint.Position,
		InPoint.ArriveTangent,
		InPoint.LeaveTangent,
		ConvertSplinePointTypeToInterpCurveMode(InPoint.Type)
	), Index);

	RotationCurve.Points.Insert(FInterpCurvePoint<FQuat>(
		InKey,
		InPoint.Rotation.Quaternion(),
		FQuat::Identity,
		FQuat::Identity,
		CIM_CurveAuto
	), Index);

	ScaleCurve.Points.Insert(FInterpCurvePoint<FVector>(
		InKey,
		InPoint.Scale,
		FVector::ZeroVector,
		FVector::ZeroVector,
		CIM_CurveAuto
	), Index);

	// Increment all point input values after the inserted element
	for (int32 Idx = Index + 1; Idx < PositionCurve.Points.Num(); Idx++)
	{
		PositionCurve.Points[Idx].InVal += 1.f;
		RotationCurve.Points[Idx].InVal += 1.f;
		ScaleCurve.Points[Idx].InVal += 1.f;
	}
}

FSplinePoint FSpline::FLegacySpline::GetPoint(const int32 Index) const
{
	FSplinePoint Point;

	if (!PositionCurve.Points.IsValidIndex(Index))
	{
		return Point;
	}
	
	Point.InputKey = PositionCurve.Points[Index].InVal;
	Point.Position = PositionCurve.Points[Index].OutVal;
	Point.ArriveTangent = PositionCurve.Points[Index].ArriveTangent;
	Point.LeaveTangent = PositionCurve.Points[Index].LeaveTangent;
	Point.Rotation = RotationCurve.Points[Index].OutVal.Rotator();
	Point.Scale = ScaleCurve.Points[Index].OutVal;
	Point.Type = ConvertInterpCurveModeToSplinePointType(PositionCurve.Points[Index].InterpMode);
	
	return Point;
}

void FSpline::FLegacySpline::RemovePoint(int32 Index)
{
	if (!PositionCurve.Points.IsValidIndex(Index))
	{
		return;
	}
	
	PositionCurve.Points.RemoveAt(Index);
	RotationCurve.Points.RemoveAt(Index);
	ScaleCurve.Points.RemoveAt(Index);

	while (Index < GetNumControlPoints())
	{
		PositionCurve.Points[Index].InVal -= 1.0f;
		RotationCurve.Points[Index].InVal -= 1.0f;
		ScaleCurve.Points[Index].InVal -= 1.0f;
		Index++;
	}
}

void FSpline::FLegacySpline::SetLocation(int32 PointIndex, const FVector& InLocation)
{
	if (!PositionCurve.Points.IsValidIndex(PointIndex))
	{
		return;
	}
	
	PositionCurve.Points[PointIndex].OutVal = InLocation;
}

FVector FSpline::FLegacySpline::GetLocation(const int32 PointIndex) const
{
	return PositionCurve.Points.IsValidIndex(PointIndex) ? PositionCurve.Points[PointIndex].OutVal : FVector();
}

void FSpline::FLegacySpline::SetInTangent(const int32 Index, const FVector& InTangent)
{
	if (!PositionCurve.Points.IsValidIndex(Index))
	{
		return;
	}
	
	PositionCurve.Points[Index].ArriveTangent = InTangent;
	PositionCurve.Points[Index].InterpMode = CIM_CurveUser;
}

FVector FSpline::FLegacySpline::GetInTangent(const int32 Index) const
{
	return PositionCurve.Points.IsValidIndex(Index) ? PositionCurve.Points[Index].ArriveTangent : FVector();
}

void FSpline::FLegacySpline::SetOutTangent(const int32 Index, const FVector& OutTangent)
{
	if (!PositionCurve.Points.IsValidIndex(Index))
	{
		return;
	}
	
	PositionCurve.Points[Index].LeaveTangent = OutTangent;
	PositionCurve.Points[Index].InterpMode = CIM_CurveUser;
}

FVector FSpline::FLegacySpline::GetOutTangent(const int32 Index) const
{
	return PositionCurve.Points.IsValidIndex(Index) ? PositionCurve.Points[Index].LeaveTangent : FVector();
}

void FSpline::FLegacySpline::SetRotation(int32 PointIndex, const FQuat& InRotation)
{
	if (!RotationCurve.Points.IsValidIndex(PointIndex))
	{
		return;
	}
	
	RotationCurve.Points[PointIndex].OutVal = InRotation;
}

FQuat FSpline::FLegacySpline::GetRotation(const int32 PointIndex) const
{
	return RotationCurve.Points.IsValidIndex(PointIndex) ? RotationCurve.Points[PointIndex].OutVal : FQuat();
}

void FSpline::FLegacySpline::SetScale(int32 PointIndex, const FVector& InScale)
{
	if (!ScaleCurve.Points.IsValidIndex(PointIndex))
	{
		return;
	}
	
	ScaleCurve.Points[PointIndex].OutVal = InScale;
}

FVector FSpline::FLegacySpline::GetScale(const int32 PointIndex) const
{
	return ScaleCurve.Points.IsValidIndex(PointIndex) ? ScaleCurve.Points[PointIndex].OutVal : FVector();
}

void FSpline::FLegacySpline::SetSplinePointType(int32 PointIndex, EInterpCurveMode Type)
{
	if (!PositionCurve.Points.IsValidIndex(PointIndex))
	{
		return;
	}
	
	PositionCurve.Points[PointIndex].InterpMode = Type;
}

EInterpCurveMode FSpline::FLegacySpline::GetSplinePointType(const int32 PointIndex) const
{
	return PositionCurve.Points.IsValidIndex(PointIndex) ? PositionCurve.Points[PointIndex].InterpMode.GetValue() : CIM_Unknown;
}

float FSpline::FLegacySpline::GetSplinePointParameter(int32 PointIndex) const
{
	return PositionCurve.Points.IsValidIndex(PointIndex) ? PositionCurve.Points[PointIndex].InVal : 0.f;
}

FVector FSpline::FLegacySpline::Evaluate(float Param) const
{
	return PositionCurve.Eval(Param);
}

FVector FSpline::FLegacySpline::EvaluateDerivative(float Param) const
{
	return PositionCurve.EvalDerivative(Param);
}

FQuat FSpline::FLegacySpline::EvaluateRotation(float Param) const
{
	return RotationCurve.Eval(Param);
}

FVector FSpline::FLegacySpline::EvaluateScale(float Param) const
{
	return ScaleCurve.Eval(Param);
}

float FSpline::FLegacySpline::FindNearest(const FVector& InLocation) const
{
	float Dummy;
	return PositionCurve.FindNearest(InLocation, Dummy);
}

float FSpline::FLegacySpline::FindNearestOnSegment(const FVector& InLocation, int32 SegmentIndex) const
{
	if (!PositionCurve.Points.IsValidIndex(SegmentIndex))
	{
		return 0.f;
	}
	
	float Dummy;
	return PositionCurve.FindNearestOnSegment(InLocation, SegmentIndex, Dummy);
}

bool FSpline::FLegacySpline::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	Ar << PositionCurve;
	Ar << RotationCurve;
	Ar << ScaleCurve;
	Ar << ReparamTable;

	return true;
}

float FSpline::FLegacySpline::GetSegmentLength(const int32 Index, const float Param, bool bClosedLoop, const FVector& Scale3D) const
{
	const int32 NumPoints = PositionCurve.Points.Num();
	const int32 LastPoint = NumPoints - 1;

	check(Index >= 0 && ((bClosedLoop && Index < NumPoints) || (!bClosedLoop && Index < LastPoint)));
	check(Param >= 0.0f && Param <= 1.0f);

	// Evaluate the length of a Hermite spline segment.
	// This calculates the integral of |dP/dt| dt, where P(t) is the spline equation with components (x(t), y(t), z(t)).
	// This isn't solvable analytically, so we use a numerical method (Legendre-Gauss quadrature) which performs very well
	// with functions of this type, even with very few samples.  In this case, just 5 samples is sufficient to yield a
	// reasonable result.

	struct FLegendreGaussCoefficient
	{
		float Abscissa;
		float Weight;
	};

	static const FLegendreGaussCoefficient LegendreGaussCoefficients[] =
	{
		{ 0.0f, 0.5688889f },
		{ -0.5384693f, 0.47862867f },
		{ 0.5384693f, 0.47862867f },
		{ -0.90617985f, 0.23692688f },
		{ 0.90617985f, 0.23692688f }
	};

	const auto& StartPoint = PositionCurve.Points[Index];
	const auto& EndPoint = PositionCurve.Points[Index == LastPoint ? 0 : Index + 1];

	const auto& P0 = StartPoint.OutVal;
	const auto& T0 = StartPoint.LeaveTangent;
	const auto& P1 = EndPoint.OutVal;
	const auto& T1 = EndPoint.ArriveTangent;

	// Special cases for linear or constant segments
	if (StartPoint.InterpMode == CIM_Linear)
	{
		return ((P1 - P0) * Scale3D).Size() * Param;
	}
	else if (StartPoint.InterpMode == CIM_Constant)
	{
		// Special case: constant interpolation acts like distance = 0 for all p in [0, 1[ but for p == 1, the distance returned is the linear distance between start and end
		return Param == 1.f ? ((P1 - P0) * Scale3D).Size() : 0.0f;
	}

	// Cache the coefficients to be fed into the function to calculate the spline derivative at each sample point as they are constant.
	const FVector Coeff1 = ((P0 - P1) * 2.0f + T0 + T1) * 3.0f;
	const FVector Coeff2 = (P1 - P0) * 6.0f - T0 * 4.0f - T1 * 2.0f;
	const FVector Coeff3 = T0;

	const float HalfParam = Param * 0.5f;

	float Length = 0.0f;
	for (const auto& LegendreGaussCoefficient : LegendreGaussCoefficients)
	{
		// Calculate derivative at each Legendre-Gauss sample, and perform a weighted sum
		const float Alpha = HalfParam * (1.0f + LegendreGaussCoefficient.Abscissa);
		const FVector Derivative = ((Coeff1 * Alpha + Coeff2) * Alpha + Coeff3) * Scale3D;
		Length += Derivative.Size() * LegendreGaussCoefficient.Weight;
	}
	Length *= HalfParam;

	return Length;
}

float FSpline::FLegacySpline::GetSplineLength() const
{
	const int32 NumPoints = ReparamTable.Points.Num();

	// This is given by the input of the last entry in the remap table
	if (NumPoints > 0)
	{
		return ReparamTable.Points.Last().InVal;
	}

	return 0.0f;
}

int32 FSpline::FLegacySpline::GetNumControlPoints() const
{
	return PositionCurve.Points.Num();
}

void FSpline::FLegacySpline::Reset()
{
	PositionCurve.Points.Reset();
	RotationCurve.Points.Reset();
	ScaleCurve.Points.Reset();
}

void FSpline::FLegacySpline::ResetRotation()
{
	RotationCurve.Points.Reset(PositionCurve.Points.Num());

	for (int32 Count = RotationCurve.Points.Num(); Count < PositionCurve.Points.Num(); Count++)
	{
		RotationCurve.Points.Emplace(static_cast<float>(Count), FQuat::Identity, FQuat::Identity, FQuat::Identity, CIM_CurveAuto);
	}
}

void FSpline::FLegacySpline::ResetScale()
{
	ScaleCurve.Points.Reset(PositionCurve.Points.Num());

	for (int32 Count = ScaleCurve.Points.Num(); Count < PositionCurve.Points.Num(); Count++)
	{
		ScaleCurve.Points.Emplace(static_cast<float>(Count), FVector(1.0f), FVector::ZeroVector, FVector::ZeroVector, CIM_CurveAuto);
	}
}

void FSpline::FLegacySpline::ResetToDefault()
{
	PositionCurve.Points.Reset(10);
	RotationCurve.Points.Reset(10);
	ScaleCurve.Points.Reset(10);

	PositionCurve.Points.Emplace(0.0f, FVector(0, 0, 0), FVector::ZeroVector, FVector::ZeroVector, CIM_CurveAuto);
	RotationCurve.Points.Emplace(0.0f, FQuat::Identity, FQuat::Identity, FQuat::Identity, CIM_CurveAuto);
	ScaleCurve.Points.Emplace(0.0f, FVector(1.0f), FVector::ZeroVector, FVector::ZeroVector, CIM_CurveAuto);

	PositionCurve.Points.Emplace(1.0f, FVector(100, 0, 0), FVector::ZeroVector, FVector::ZeroVector, CIM_CurveAuto);
	RotationCurve.Points.Emplace(1.0f, FQuat::Identity, FQuat::Identity, FQuat::Identity, CIM_CurveAuto);
	ScaleCurve.Points.Emplace(1.0f, FVector(1.0f), FVector::ZeroVector, FVector::ZeroVector, CIM_CurveAuto);
}

void FSpline::FLegacySpline::UpdateSpline(const FUpdateSplineParams& InParams)
{
	const int32 NumPoints = PositionCurve.Points.Num();
	check(RotationCurve.Points.Num() == NumPoints && ScaleCurve.Points.Num() == NumPoints);

#if DO_CHECK
	// Ensure input keys are strictly ascending
	for (int32 Index = 1; Index < NumPoints; Index++)
	{
		ensureAlways(PositionCurve.Points[Index - 1].InVal < PositionCurve.Points[Index].InVal);
	}
#endif

	// Ensure splines' looping status matches with that of the spline component
	if (InParams.bClosedLoop)
	{
		const float LastKey = PositionCurve.Points.Num() > 0 ? PositionCurve.Points.Last().InVal : 0.0f;
		const float LoopKey = InParams.bLoopPositionOverride ? InParams.LoopPosition : LastKey + 1.0f;
		PositionCurve.SetLoopKey(LoopKey);
		RotationCurve.SetLoopKey(LoopKey);
		ScaleCurve.SetLoopKey(LoopKey);
	}
	else
	{
		PositionCurve.ClearLoopKey();
		RotationCurve.ClearLoopKey();
		ScaleCurve.ClearLoopKey();
	}

	// Automatically set the tangents on any CurveAuto keys
	PositionCurve.AutoSetTangents(0.0f, InParams.bStationaryEndpoints);
	RotationCurve.AutoSetTangents(0.0f, InParams.bStationaryEndpoints);
	ScaleCurve.AutoSetTangents(0.0f, InParams.bStationaryEndpoints);

	// Now initialize the spline reparam table
	const int32 NumSegments = InParams.bClosedLoop ? NumPoints : FMath::Max(0, NumPoints - 1);

	// Start by clearing it
	ReparamTable.Points.Reset(NumSegments * InParams.ReparamStepsPerSegment + 1);
	float AccumulatedLength = 0.0f;
	for (int32 SegmentIndex = 0; SegmentIndex < NumSegments; ++SegmentIndex)
	{
		for (int32 Step = 0; Step < InParams.ReparamStepsPerSegment; ++Step)
		{
			const float Param = static_cast<float>(Step) / InParams.ReparamStepsPerSegment;
			const float SegmentLength = (Step == 0) ? 0.0f : GetSegmentLength(SegmentIndex, Param, InParams.bClosedLoop, InParams.Scale3D);

			ReparamTable.Points.Emplace(SegmentLength + AccumulatedLength, SegmentIndex + Param, 0.0f, 0.0f, CIM_Linear);
		}
		AccumulatedLength += GetSegmentLength(SegmentIndex, 1.0f, InParams.bClosedLoop, InParams.Scale3D);
	}
	ReparamTable.Points.Emplace(AccumulatedLength, static_cast<float>(NumSegments), 0.0f, 0.0f, CIM_Linear);
}