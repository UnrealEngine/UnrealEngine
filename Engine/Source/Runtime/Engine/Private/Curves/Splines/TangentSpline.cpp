// Copyright Epic Games, Inc. All Rights Reserved.

#include "Curves/Splines/TangentSpline.h"

#include "UObject/FortniteMainBranchObjectVersion.h"
#include "Misc/ScopeRWLock.h"
#include "Components/SplineComponent.h"

using UE::Geometry::FInterval1f;

DEFINE_LOG_CATEGORY_STATIC(LogTangentSpline, Log, All);

namespace UE::Spline
{

int32 GParameterizationPolicy = 0;
FAutoConsoleVariableRef CVarParameterizationPolicy(
	TEXT("TangentSpline.ParameterizationPolicy"),
	GParameterizationPolicy,
	TEXT("0) Uniform - 1) Chord Length - 2) Centripetal")
);

bool GUseLegacyPositionEvaluation = false;
FAutoConsoleVariableRef CVarUseLegacyPositionEvaluation(
	TEXT("TangentSpline.UseLegacyPositionEvaluation"),
	GUseLegacyPositionEvaluation,
	TEXT("If true, evaluating the position channel always routes through an interp curve.")
);

bool GUseLegacyRotationEvaluation = false;
FAutoConsoleVariableRef CVarUseLegacyRotationEvaluation(
	TEXT("TangentSpline.UseLegacyRotationEvaluation"),
	GUseLegacyRotationEvaluation,
	TEXT("If true, evaluating the rotation channel always routes through an interp curve.")
);

bool GUseLegacyScaleEvaluation = false;
FAutoConsoleVariableRef CVarUseLegacyScaleEvaluation(
	TEXT("TangentSpline.UseLegacyScaleEvaluation"),
	GUseLegacyScaleEvaluation,
	TEXT("If true, evaluating the scale channel always routes through an interp curve.")
);

bool GImmediatelyUpdateLegacyCurves = false;
FAutoConsoleVariableRef CVarImmediatelyUpdateLegacyCurves(
	TEXT("TangentSpline.ImmediatelyUpdateLegacyCurves"),
	GImmediatelyUpdateLegacyCurves,
	TEXT("If true, mutating operations immediately rebuild legacy curves. If false, legacy curves are updated only when requested.")
);

bool GValidateRotScale = false;
FAutoConsoleVariableRef CVarValidateRotScale(
	TEXT("TangentSpline.ValidateRotScale"),
	GValidateRotScale,
	TEXT("True if we should validate rotation and scale attributes when structurally modifying the spline.")
);

bool GSkipDoubleUpdate = true;
FAutoConsoleVariableRef CVarSkipDoubleUpdate(
	TEXT("TangentSpline.SkipDoubleUpdate"),
	GSkipDoubleUpdate,
	TEXT("When true, skip updating the spline twice if UpdateSpline with parameters is called.")
);

}

inline UE::Geometry::Spline::EParameterizationPolicy GetParameterizationPolicy()
{
	switch (UE::Spline::GParameterizationPolicy)
	{
	default:	// fallthrough
	case 0: return UE::Geometry::Spline::EParameterizationPolicy::Uniform;
	case 1: return UE::Geometry::Spline::EParameterizationPolicy::ChordLength;
	case 2: return UE::Geometry::Spline::EParameterizationPolicy::Centripetal;
	}
}

/**
 * Converts from EInterpCurveMode to ETangentMode
 */
inline UE::Geometry::Spline::ETangentMode ConvertInterpCurveModeToTangentMode(EInterpCurveMode Mode)
{
	switch (Mode)
	{
	case CIM_Linear:
		return UE::Geometry::Spline::ETangentMode::LegacyLinear; // Default to legacy for compatibility
	case CIM_CurveAuto:
		return UE::Geometry::Spline::ETangentMode::LegacyAuto; // Default to legacy for compatibility
	case CIM_Constant:
		return UE::Geometry::Spline::ETangentMode::Constant;
	case CIM_CurveUser:
		return UE::Geometry::Spline::ETangentMode::User;
	case CIM_CurveBreak:
		return UE::Geometry::Spline::ETangentMode::Broken;
	case CIM_CurveAutoClamped:
		return UE::Geometry::Spline::ETangentMode::LegacyAutoClamped; // Default to legacy for compatibility
	case CIM_Unknown:
	default:
		return UE::Geometry::Spline::ETangentMode::Unknown;
	}
}

/**
 * Converts from ETangentMode to EInterpCurveMode
 */
inline EInterpCurveMode ConvertTangentModeToInterpCurveMode(UE::Geometry::Spline::ETangentMode Mode)
{
	switch (Mode)
	{
	case UE::Geometry::Spline::ETangentMode::LegacyLinear:
	case UE::Geometry::Spline::ETangentMode::Linear:
		return CIM_Linear;
	case UE::Geometry::Spline::ETangentMode::Auto:
	case UE::Geometry::Spline::ETangentMode::LegacyAuto:
		return CIM_CurveAuto;
	case UE::Geometry::Spline::ETangentMode::Constant:
		return CIM_Constant;
	case UE::Geometry::Spline::ETangentMode::User:
		return CIM_CurveUser;
	case UE::Geometry::Spline::ETangentMode::Broken:
		return CIM_CurveBreak;
	case UE::Geometry::Spline::ETangentMode::AutoClamped:
	case UE::Geometry::Spline::ETangentMode::LegacyAutoClamped:
		return CIM_CurveAutoClamped;
	case UE::Geometry::Spline::ETangentMode::Unknown:
	default:
		return CIM_Unknown;
	}
}

FTangentSpline::FTangentSpline()
{
	// This is a hack. We just need to make sure that this spline type registers itself with the spline registry.
	// This should be removed in the future once we can register this spline type automatically without instantiation.
	UE::Geometry::Spline::TTangentBezierSpline<float> AutoRegister;

	CreateAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
	CreateAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);

	ValidateRotScale();
}

FTangentSpline::FTangentSpline(const FTangentSpline& Other)
{
	*this = Other;

	ValidateRotScale();
}

FTangentSpline::FTangentSpline(const FLegacyTangentSpline& Other)
{
	CreateAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
	CreateAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);

	TArray<FTangentBezierControlPoint> Points;
	for (int32 Idx = 0; Idx < Other.PositionCurve.Points.Num(); Idx++)
	{
		FTangentBezierControlPoint& Point = Points.AddDefaulted_GetRef();

		Point.Position = Other.PositionCurve.Points[Idx].OutVal;
		Point.TangentIn = Other.PositionCurve.Points[Idx].ArriveTangent;
		Point.TangentOut = Other.PositionCurve.Points[Idx].LeaveTangent;
		Point.TangentMode = ConvertInterpCurveModeToTangentMode(Other.PositionCurve.Points[Idx].InterpMode);
	}

	// initialize spline
	GetSpline().SetControlPoints(Points);
	ResetRotation();
	ResetScale();

	// setup rotation/scale attributes
	for (int32 Idx = 0; Idx < Other.PositionCurve.Points.Num(); Idx++)
	{
		if (Other.RotationCurve.Points.IsValidIndex(Idx))
		{
			SetAttributeValue<FQuat>(RotationAttrName, Other.RotationCurve.Points[Idx].OutVal, Idx);
		}

		if (Other.ScaleCurve.Points.IsValidIndex(Idx))
		{
			SetAttributeValue<FVector>(ScaleAttrName, Other.ScaleCurve.Points[Idx].OutVal, Idx);
		}
	}

	ValidateRotScale();

	FUpdateSplineParams UpdateParams;
	UpdateParams.bClosedLoop = Other.PositionCurve.bIsLooped;

	// If the source curves encode an override loop offset parameter, convert it to an absolute loop position
	// The source curve is assumed to encode an override loop offset parameter if it
	// 1) is closed,
	// 2) has at least 1 point,
	// 3) specifies a positive offset that is not exactly equal to 1.
	if (Other.PositionCurve.bIsLooped && Other.PositionCurve.Points.Num() > 0 && Other.PositionCurve.LoopKeyOffset > 0.0f && Other.PositionCurve.LoopKeyOffset != 1.f)
	{
		UpdateParams.bLoopPositionOverride = true;
		UpdateParams.LoopPosition = Other.PositionCurve.Points.Last().InVal + Other.PositionCurve.LoopKeyOffset;
	}

	UpdateSpline(UpdateParams);
}

FTangentSpline::FTangentSpline(const FSplineCurves& Other)
{
	CreateAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
	CreateAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);

	TArray<FTangentBezierControlPoint> Points;
	for (int32 Idx = 0; Idx < Other.Position.Points.Num(); Idx++)
	{
		const FInterpCurvePoint<FVector>& Position = Other.Position.Points[Idx];

		FTangentBezierControlPoint& Point = Points.AddDefaulted_GetRef();

		Point.Position = Position.OutVal;
		Point.TangentIn = Position.ArriveTangent;
		Point.TangentOut = Position.LeaveTangent;
		Point.TangentMode = ConvertInterpCurveModeToTangentMode(Position.InterpMode);
	}

	// initialize spline
	GetSpline().SetControlPoints(Points);
	ResetRotation();
	ResetScale();

	// setup rotation/scale attributes
	for (int32 Idx = 0; Idx < Other.Position.Points.Num(); Idx++)
	{
		FQuat Rotation = FQuat::Identity;
		if (Other.Rotation.Points.IsValidIndex(Idx))
		{
			Rotation = Other.Rotation.Points[Idx].OutVal;
		}
		else
		{
			UE_LOG(LogTangentSpline, Warning, TEXT("Number of rotation values (%d) different than the number of position values (%d)!"), Other.Rotation.Points.Num(), Other.Position.Points.Num());
		}

		FVector Scale = FVector::OneVector;
		if (Other.Scale.Points.IsValidIndex(Idx))
		{
			Scale = Other.Scale.Points[Idx].OutVal;
		}
		else
		{
			UE_LOG(LogTangentSpline, Warning, TEXT("Number of scale values (%d) different than the number of position values (%d)!"), Other.Scale.Points.Num(), Other.Position.Points.Num());
		}

		SetAttributeValue<FQuat>(RotationAttrName, Rotation, Idx);
		SetAttributeValue<FVector>(ScaleAttrName, Scale, Idx);
	}

	ValidateRotScale();

	FUpdateSplineParams UpdateParams;
	UpdateParams.bClosedLoop = Other.Position.bIsLooped;

	// If the source curves encode an override loop offset parameter, convert it to an absolute loop position
	// The source curve is assumed to encode an override loop offset parameter if it
	// 1) is closed,
	// 2) has at least 1 point,
	// 3) specifies a positive offset that is not exactly equal to 1.
	if (Other.Position.bIsLooped && Other.Position.Points.Num() > 0 && Other.Position.LoopKeyOffset > 0.0f && Other.Position.LoopKeyOffset != 1.f)
	{
		UpdateParams.bLoopPositionOverride = true;
		UpdateParams.LoopPosition = Other.Position.Points.Last().InVal + Other.Position.LoopKeyOffset;
	}
	
	UpdateSpline(UpdateParams);
}

/** Copy assignment */
FTangentSpline& FTangentSpline::operator=(const FTangentSpline& Other)
{
	if (this != &Other)
	{
		TMultiSpline::operator=(Other);
		PositionCurve = Other.PositionCurve;
		RotationCurve = Other.RotationCurve;
		ScaleCurve = Other.ScaleCurve;
		ReparamStepsPerSegment = Other.ReparamStepsPerSegment;
	}

	return *this;
}

bool FTangentSpline::operator!=(const FTangentSpline& Other) const
{
	return !(*this == Other);
}

bool FTangentSpline::IsNearlyEqual(const FTangentSpline& Other, const float RelativeTolerance, const float AbsoluteTolerance) const
{
	const int32 NumPoints = GetNumberOfPoints();
	if (Other.GetNumberOfPoints() != NumPoints)
	{
		return false;
	}

	for (int32 PointIdx = 0; PointIdx < NumPoints; ++PointIdx)
	{
		const FVector Location = GetLocation(PointIdx);
		const FVector OtherLocation = Other.GetLocation(PointIdx);
		const float LocationMagDelta = (Location - OtherLocation).Length();
		const float LocationMagTolerance = FMath::Max(AbsoluteTolerance, RelativeTolerance * FMath::Max(Location.Length(), OtherLocation.Length()));
		if (LocationMagDelta > LocationMagTolerance)
		{
			return false;
		}

		const FVector InTangent = GetInTangent(PointIdx);
		const FVector OtherInTangent = Other.GetInTangent(PointIdx);
		const float InTangentDelta = (InTangent - OtherInTangent).Length();
		const float InTangentTolerance = FMath::Max(AbsoluteTolerance, RelativeTolerance * FMath::Max(InTangent.Length(), OtherInTangent.Length()));
		if (InTangentDelta > InTangentTolerance)
		{
			return false;
		}

		const FVector OutTangent = GetOutTangent(PointIdx);
		const FVector OtherOutTangent = Other.GetOutTangent(PointIdx);
		const float OutTangentDelta = (OutTangent - OtherOutTangent).Length();
		const float OutTangentTolerance = FMath::Max(AbsoluteTolerance, RelativeTolerance * FMath::Max(OutTangent.Length(), OtherOutTangent.Length()));
		if (OutTangentDelta > OutTangentTolerance)
		{
			return false;
		}

		const FQuat Rotation = GetRotation(PointIdx);
		const FQuat OtherRotation = Other.GetRotation(PointIdx);
		const FQuat OtherRotationNeg = FQuat(-OtherRotation.X, -OtherRotation.Y, -OtherRotation.Z, -OtherRotation.W);

		auto QuatComponentsNearlyEqual = [AbsoluteTolerance, RelativeTolerance](const FQuat& A, const FQuat& B)
			{
				const float DX = FMath::Abs(A.X - B.X);
				const float TX = FMath::Max(AbsoluteTolerance, RelativeTolerance * FMath::Max(FMath::Abs(A.X), FMath::Abs(B.X)));
				if (DX > TX) return false;

				const float DY = FMath::Abs(A.Y - B.Y);
				const float TY = FMath::Max(AbsoluteTolerance, RelativeTolerance * FMath::Max(FMath::Abs(A.Y), FMath::Abs(B.Y)));
				if (DY > TY) return false;

				const float DZ = FMath::Abs(A.Z - B.Z);
				const float TZ = FMath::Max(AbsoluteTolerance, RelativeTolerance * FMath::Max(FMath::Abs(A.Z), FMath::Abs(B.Z)));
				if (DZ > TZ) return false;

				const float DW = FMath::Abs(A.W - B.W);
				const float TW = FMath::Max(AbsoluteTolerance, RelativeTolerance * FMath::Max(FMath::Abs(A.W), FMath::Abs(B.W)));
				return DW <= TW;
			};

		if (!QuatComponentsNearlyEqual(Rotation, OtherRotation) && !QuatComponentsNearlyEqual(Rotation, OtherRotationNeg))
		{
			return false;
		}

		const FVector Scale = GetScale(PointIdx);
		const FVector OtherScale = Other.GetScale(PointIdx);
		const float ScaleMagDelta = (Scale - OtherScale).Length();
		const float ScaleMagTolerance = FMath::Max(AbsoluteTolerance, RelativeTolerance * FMath::Max(Scale.Length(), OtherScale.Length()));
		if (ScaleMagDelta > ScaleMagTolerance)
		{
			return false;
		}

		const float Parameter = GetParameterAtIndex(PointIdx);
		const float OtherParameter = Other.GetParameterAtIndex(PointIdx);
		const float ParameterDelta = FMath::Abs(Parameter - OtherParameter);
		const float ParameterTolerance = FMath::Max(AbsoluteTolerance, RelativeTolerance * FMath::Max(FMath::Abs(Parameter), FMath::Abs(OtherParameter)));
		if (ParameterDelta > ParameterTolerance)
		{
			return false;
		}
	}

	const TArray<FName> OtherFloatChannelNames = Other.GetAttributeChannelNamesByValueType<float>();
	for (const FName& FloatChannelName : GetAttributeChannelNamesByValueType<float>())
	{
		if (!OtherFloatChannelNames.Contains(FloatChannelName))
		{
			return false;
		}

		const int32 NumFloatChannelPoints = NumAttributeValues<float>(FloatChannelName);
		if (Other.NumAttributeValues<float>(FloatChannelName) != NumFloatChannelPoints)
		{
			return false;
		}

		for (int32 FloatChannelIdx = 0; FloatChannelIdx < NumFloatChannelPoints; ++FloatChannelIdx)
		{
			const float FloatChannelValue = GetAttributeValue<float>(FloatChannelName, FloatChannelIdx);
			const float OtherFloatChannelValue = Other.GetAttributeValue<float>(FloatChannelName, FloatChannelIdx);
			const float FloatChannelDelta = FMath::Abs(FloatChannelValue - OtherFloatChannelValue);
			const float FloatChannelTolerance = FMath::Max(AbsoluteTolerance, RelativeTolerance * FMath::Max(FMath::Abs(FloatChannelValue), FMath::Abs(OtherFloatChannelValue)));
			if (FloatChannelDelta > FloatChannelTolerance)
			{
				return false;
			}

			const float FloatChannelParameter = GetAttributeParameter<float>(FloatChannelName, FloatChannelIdx);
			const float OtherFloatChannelParameter = Other.GetAttributeParameter<float>(FloatChannelName, FloatChannelIdx);
			const float ParameterDelta = FMath::Abs(FloatChannelParameter - OtherFloatChannelParameter);
			const float ParameterTolerance = FMath::Max(AbsoluteTolerance, RelativeTolerance * FMath::Max(FMath::Abs(FloatChannelParameter), FMath::Abs(OtherFloatChannelParameter)));
			if (ParameterDelta > ParameterTolerance)
			{
				return false;
			}
		}
	}

	return true;
}

bool FTangentSpline::Serialize(FArchive& Ar)
{
	TMultiSpline::Serialize(Ar);
	Ar << ReparamStepsPerSegment;

	if (Ar.IsLoading())
	{
		Reparameterize();

		// Do not serialize legacy curves, only generate if loading.
		RebuildLegacyCurves();
	}

	return true;
}

FInterval1f FTangentSpline::GetSegmentSpace() const
{
	return GetNumberOfSegments() == 0 ? FInterval1f::Empty() : FInterval1f(0.f, static_cast<float>(GetNumberOfSegments()));
}

float FTangentSpline::GetSegmentLength(const int32 Index, const float Param, const FVector& Scale3D) const
{
	const int32 NumPoints = GetNumberOfPoints();
	const int32 LastPoint = NumPoints - 1;

	check(Index >= 0 && ((IsClosedLoop() && Index < NumPoints) || (!IsClosedLoop() && Index < LastPoint)));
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

	const auto& P0 = GetSpline().GetValue(Index);
	const auto& T0 = GetSpline().GetTangentOut(Index);
	const auto& P1 = GetSpline().GetValue(Index == LastPoint ? 0 : Index + 1);
	const auto& T1 = GetSpline().GetTangentIn(Index == LastPoint ? 0 : Index + 1);

	// Special cases for linear
	if (GetSpline().GetTangentModes()[Index] == UE::Geometry::Spline::ETangentMode::Linear ||
		GetSpline().GetTangentModes()[Index] == UE::Geometry::Spline::ETangentMode::LegacyLinear)
	{
		return ((P1 - P0) * Scale3D).Size() * Param;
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

float FTangentSpline::GetSplineLength()
{
	// Evaluate the ParamToLength channel at the very end of the spline
	const float MaxParameter = static_cast<float>(GetNumberOfSegments());
	return GetDistanceAtParameter(MaxParameter);
}

void FTangentSpline::SetClosedLoop(bool bInClosedLoop)
{
	SetClosedLoop(bInClosedLoop, true);
}

void FTangentSpline::SetClosedLoop(bool bInClosedLoop, bool bUpdateSpline)
{
	if (bInClosedLoop == GetSpline().IsClosedLoop())
	{
		return;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(FTangentSpline::SetClosedLoop);

	MarkLegacyCurvesDirty();

	GetSpline().SetClosedLoop(bInClosedLoop);

	if (UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName))
	{
		ScaleChild->SetClosedLoop(bInClosedLoop);
	}

	if (UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName))
	{
		RotChild->SetClosedLoop(bInClosedLoop);
	}

	if (bUpdateSpline)
	{
		UpdateSpline();
	}
}

void FTangentSpline::Reset()
{
	Clear();
	GetSpline().SetTangentModes(TArray<UE::Geometry::Spline::ETangentMode>());
	PositionCurve.Reset();
	RotationCurve.Reset();
	ScaleCurve.Reset();
}

void FTangentSpline::ResetRotation()
{
	ClearAttributeChannel(RotationAttrName);

	for (int32 Idx = 0; Idx < GetNumberOfPoints(); Idx++)
	{
		AddAttributeValue<FQuat>(RotationAttrName, FQuat::Identity, static_cast<float>(Idx));
	}

	SetAttributeChannelRange(RotationAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);
	if (UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotSpline = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName))
	{
		RotSpline->SetKnotVector(GetSpline().GetKnotVector());
	}
}

void FTangentSpline::ResetScale()
{
	ClearAttributeChannel(ScaleAttrName);

	for (int32 Idx = 0; Idx < GetNumberOfPoints(); Idx++)
	{
		AddAttributeValue<FVector>(ScaleAttrName, FVector::OneVector, static_cast<float>(Idx));
	}

	SetAttributeChannelRange(ScaleAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);
	if (UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleSpline = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName))
	{
		ScaleSpline->SetKnotVector(GetSpline().GetKnotVector());
	}
}

void FTangentSpline::AddPoint(const FSplinePoint& Point)
{
	ValidateRotScale();
	ON_SCOPE_EXIT
	{
		SetAttributeChannelRange(ScaleAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);
		SetAttributeChannelRange(RotationAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);
		ValidateRotScale();
	};

	FTangentBezierControlPoint ControlPoint = ConvertToTangentBezierControlPoint(Point);
	const int32 NumPoints = GetNumberOfPoints();

	// Convert InputKey to parameter value
	int32 Index = FMath::FloorToInt(Point.InputKey);
	float Fraction = Point.InputKey - Index;

	if (NumPoints == 0 || Index >= NumPoints)
	{
		GetSpline().AppendPoint(ControlPoint);

		if (UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName))
		{
			ScaleChild->AppendPoint(UE::Geometry::Spline::TTangentBezierSpline<FVector>::FTangentBezierControlPoint(Point.Scale));
			ScaleChild->SetKnotVector(GetSpline().GetKnotVector());
		}

		if (UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName))
		{
			RotChild->AppendPoint(UE::Geometry::Spline::TTangentBezierSpline<FQuat>::FTangentBezierControlPoint(Point.Rotation.Quaternion()));
			RotChild->SetKnotVector(GetSpline().GetKnotVector());
		}

		MarkLegacyCurvesDirty();
		return;
	}
	else if (Index == 0)
	{
		GetSpline().PrependPoint(ControlPoint);

		if (UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName))
		{
			ScaleChild->PrependPoint(UE::Geometry::Spline::TTangentBezierSpline<FVector>::FTangentBezierControlPoint(Point.Scale));
			ScaleChild->SetKnotVector(GetSpline().GetKnotVector());
		}

		if (UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName))
		{
			RotChild->PrependPoint(UE::Geometry::Spline::TTangentBezierSpline<FQuat>::FTangentBezierControlPoint(Point.Rotation.Quaternion()));
			RotChild->SetKnotVector(GetSpline().GetKnotVector());
		}

		MarkLegacyCurvesDirty();
		return;
	}

	// Insert at calculated parameter
	int32 InsertedIndex = GetSpline().InsertPointAtSegmentParam(Index, Fraction, ControlPoint);
	float NewPointInternalParam = GetSpline().GetParameter(InsertedIndex);

	float ScaleParam = MapParameterToChildSpace(ScaleAttrName, NewPointInternalParam);
	if (UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName))
	{
		ScaleChild->InsertPointAtGlobalParam(ScaleParam, UE::Geometry::Spline::TTangentBezierSpline<FVector>::FTangentBezierControlPoint(Point.Scale));
		ScaleChild->SetKnotVector(GetSpline().GetKnotVector());
	}

	float RotParam = MapParameterToChildSpace(RotationAttrName, NewPointInternalParam);
	if (UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName))
	{
		RotChild->InsertPointAtGlobalParam(RotParam, UE::Geometry::Spline::TTangentBezierSpline<FQuat>::FTangentBezierControlPoint(Point.Rotation.Quaternion()));
		RotChild->SetKnotVector(GetSpline().GetKnotVector());
	}

	MarkLegacyCurvesDirty();
}

void FTangentSpline::InsertPoint(const FSplinePoint& Point, int32 Index)
{
	ValidateRotScale();
	ON_SCOPE_EXIT
	{
		SetAttributeChannelRange(ScaleAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);
		SetAttributeChannelRange(RotationAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);
		ValidateRotScale();
	};

	FTangentBezierControlPoint ControlPoint = ConvertToTangentBezierControlPoint(Point);
	const int32 NumPoints = GetNumberOfPoints();

	// Special case for empty spline
	if (NumPoints == 0 || Index >= NumPoints)
	{
		GetSpline().AppendPoint(ControlPoint);

		if (UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName))
		{
			ScaleChild->AppendPoint(UE::Geometry::Spline::TTangentBezierSpline<FVector>::FTangentBezierControlPoint(Point.Scale));
			ScaleChild->SetKnotVector(GetSpline().GetKnotVector());
		}

		if (UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName))
		{
			RotChild->AppendPoint(UE::Geometry::Spline::TTangentBezierSpline<FQuat>::FTangentBezierControlPoint(Point.Rotation.Quaternion()));
			RotChild->SetKnotVector(GetSpline().GetKnotVector());
		}

		MarkLegacyCurvesDirty();
		return;
	}
	else if (Index == 0)
	{
		GetSpline().PrependPoint(ControlPoint);

		if (UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName))
		{
			ScaleChild->PrependPoint(UE::Geometry::Spline::TTangentBezierSpline<FVector>::FTangentBezierControlPoint(Point.Scale));
			ScaleChild->SetKnotVector(GetSpline().GetKnotVector());
		}

		if (UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName))
		{
			RotChild->PrependPoint(UE::Geometry::Spline::TTangentBezierSpline<FQuat>::FTangentBezierControlPoint(Point.Rotation.Quaternion()));
			RotChild->SetKnotVector(GetSpline().GetKnotVector());
		}

		MarkLegacyCurvesDirty();
		return;
	}

	Index = FMath::Clamp(Index, 0, GetNumberOfPoints());

	int32 InsertedIndex = GetSpline().InsertPointAtPosition(Index, ControlPoint);
	float NewPointInternalParam = GetSpline().GetParameter(InsertedIndex);

	float ScaleParam = MapParameterToChildSpace(ScaleAttrName, NewPointInternalParam);
	if (UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName))
	{
		ScaleChild->InsertPointAtGlobalParam(ScaleParam, UE::Geometry::Spline::TTangentBezierSpline<FVector>::FTangentBezierControlPoint(Point.Scale));
		ScaleChild->SetKnotVector(GetSpline().GetKnotVector());
	}

	float RotParam = MapParameterToChildSpace(RotationAttrName, NewPointInternalParam);
	if (UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName))
	{
		RotChild->InsertPointAtGlobalParam(RotParam, UE::Geometry::Spline::TTangentBezierSpline<FQuat>::FTangentBezierControlPoint(Point.Rotation.Quaternion()));
		RotChild->SetKnotVector(GetSpline().GetKnotVector());
	}

	MarkLegacyCurvesDirty();
}

FSplinePoint FTangentSpline::GetPoint(int32 Index) const
{
	FSplinePoint Point;

	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return Point;
	}

	Point.InputKey = GetParameterAtIndex(Index);
	Point.Position = GetSpline().GetValue(Index);
	Point.ArriveTangent = GetSpline().GetTangentIn(Index);
	Point.LeaveTangent = GetSpline().GetTangentOut(Index);
	Point.Rotation = GetAttributeValue<FQuat>(RotationAttrName, Index).Rotator();
	Point.Scale = GetAttributeValue<FVector>(ScaleAttrName, Index);
	EInterpCurveMode InterpCurveMode = ConvertTangentModeToInterpCurveMode(GetSpline().GetTangentModes()[Index]);
	Point.Type = ConvertInterpCurveModeToSplinePointType(InterpCurveMode);

	return Point;
}

/** Removes a point from the spline */
void FTangentSpline::RemovePoint(int32 Index)
{
	ValidateRotScale();
	ON_SCOPE_EXIT
	{
		SetAttributeChannelRange(ScaleAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);
		SetAttributeChannelRange(RotationAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);

		ValidateRotScale();
	};

	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return;
	}

	GetSpline().RemovePoint(Index);

	if (UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName))
	{
		ScaleChild->RemovePoint(Index);
		ScaleChild->SetKnotVector(GetSpline().GetKnotVector());
	}

	if (UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName))
	{
		RotChild->RemovePoint(Index);
		RotChild->SetKnotVector(GetSpline().GetKnotVector());
	}

	MarkLegacyCurvesDirty();
}

int32 FTangentSpline::GetNumberOfPoints() const
{
	return GetSpline().GetNumPoints();
}

void FTangentSpline::SetLocation(int32 Index, const FVector& InLocation)
{
	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return;
	}

	GetSpline().ModifyPoint(Index, { InLocation, GetSpline().GetTangentIn(Index), GetSpline().GetTangentOut(Index), GetSpline().GetTangentMode(Index) });

	MarkReparamTableDirty();
	MarkLegacyCurvesDirty();
}

FVector FTangentSpline::GetLocation(const int32 Index) const
{
	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return FVector();
	}

	return GetSpline().GetValue(Index);
}

void FTangentSpline::SetInTangent(const int32 Index, const FVector& InTangent)
{
	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return;
	}

	GetSpline().SetPointTangentMode(Index, UE::Geometry::Spline::ETangentMode::User);
	GetSpline().SetTangentIn(Index, InTangent);

	MarkReparamTableDirty();
	MarkLegacyCurvesDirty();
}

FVector FTangentSpline::GetInTangent(const int32 Index) const
{
	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return FVector();
	}

	return GetSpline().GetTangentIn(Index);
}

void FTangentSpline::SetOutTangent(const int32 Index, const FVector& OutTangent)
{
	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return;
	}

	GetSpline().SetPointTangentMode(Index, UE::Geometry::Spline::ETangentMode::User);
	GetSpline().SetTangentOut(Index, OutTangent);

	MarkReparamTableDirty();
	MarkLegacyCurvesDirty();
}

FVector FTangentSpline::GetOutTangent(const int32 Index) const
{
	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return FVector();
	}

	return GetSpline().GetTangentOut(Index);
}

void FTangentSpline::SetRotation(int32 Index, const FQuat& InRotation)
{
	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return;
	}

	ValidateRotScale();

	SetAttributeValue<FQuat>(RotationAttrName, InRotation, Index);

	MarkLegacyCurvesDirty();
}

FQuat FTangentSpline::GetRotation(const int32 Index) const
{
	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return FQuat::Identity;
	}

	return GetAttributeValue<FQuat>(RotationAttrName, Index);
}

void FTangentSpline::SetScale(int32 Index, const FVector& InScale)
{
	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return;
	}

	ValidateRotScale();

	SetAttributeValue<FVector>(ScaleAttrName, InScale, Index);

	MarkLegacyCurvesDirty();
}

FVector FTangentSpline::GetScale(const int32 Index) const
{
	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return FVector::OneVector;
	}

	return GetAttributeValue<FVector>(ScaleAttrName, Index);
}

void FTangentSpline::SetSplinePointType(int32 Index, EInterpCurveMode Type)
{
	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return;
	}

	GetSpline().SetPointTangentMode(Index, ConvertInterpCurveModeToTangentMode(Type));

	MarkReparamTableDirty();
	MarkLegacyCurvesDirty();
}

EInterpCurveMode FTangentSpline::GetSplinePointType(int32 Index) const
{
	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return CIM_Unknown;
	}
	UE::Geometry::Spline::ETangentMode TangentMode = GetSpline().GetTangentMode(Index);
	return ConvertTangentModeToInterpCurveMode(TangentMode);
}

float FTangentSpline::GetParameterAtIndex(int32 Index) const
{
	// Index == GetNumberOfPoints is permitted when the spline is closed to fetch the
	// parameterization of the transient closing point which is coincident with the 0th point.
	if (Index < 0 || (!IsClosedLoop() && Index >= GetNumberOfPoints()) || (IsClosedLoop() && Index > GetNumberOfPoints()))
	{
		return 0.f;
	}

	return FromInternalSplineSpace(GetSpline().GetParameter(Index));
}

float FTangentSpline::GetParameterAtDistance(float Distance) const
{
	UpdateReparamTable();

	UE::TReadScopeLock Lock(ReparamTableRWLock);

	return ReparamTable.Eval(Distance);
}

float FTangentSpline::GetDistanceAtParameter(float Parameter) const
{
	if (!GetSegmentSpace().Contains(Parameter))
	{
		return 0.f;
	}

	UpdateReparamTable();

	UE::TReadScopeLock Lock(ReparamTableRWLock);

	const float ParameterMax = static_cast<float>(GetNumberOfSegments());
	const float Key = (Parameter / ParameterMax) * (ReparamTable.Points.Num() - 1);
	const int32 LowerKey = FMath::FloorToInt32(Key);
	ensureAlways(LowerKey >= 0 && LowerKey < ReparamTable.Points.Num());
	const int32 UpperKey = FMath::CeilToInt32(Key);
	ensureAlways(UpperKey >= 0 && UpperKey < ReparamTable.Points.Num());
	const float Alpha = FMath::Frac(Key);
	return FMath::Lerp(ReparamTable.Points[LowerKey].InVal, ReparamTable.Points[UpperKey].InVal, Alpha);
}

FQuat FTangentSpline::GetOrientation(int32 Index) const
{
	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return FQuat::Identity;
	}

	return GetOrientation(GetParameterAtIndex(Index));
}

FQuat FTangentSpline::GetOrientation(float Param) const
{
	if (!GetParameterSpace().Contains(Param))
	{
		return FQuat::Identity;
	}

	FQuat Rotation = EvaluateRotation(Param);
	Rotation.Normalize();

	FVector Direction = EvaluateDerivative(Param);
	Direction = Direction.GetSafeNormal();

	const FVector UpVector = Rotation.RotateVector(FVector::UpVector);

	return FRotationMatrix::MakeFromXZ(Direction, UpVector).ToQuat();
}

void FTangentSpline::SetOrientation(int32 Index, const FQuat& InOrientation)
{
	if (Index < 0 || Index >= GetNumberOfPoints())
	{
		return;
	}

	// Work backwards to compute the rotation that is currently being applied.
	const FQuat RelativeRotation = InOrientation * GetOrientation(Index).Inverse();

	// Store rotation which transforms the world up vector to the local up vector.
	SetRotation(Index, FQuat::FindBetween(FVector::UpVector, InOrientation.GetUpVector()));

	// Align tangents with rotation, preserving magnitude.
	const FVector OldInTangent = GetInTangent(Index);
	const FVector OldInTangentDirection = OldInTangent.GetSafeNormal();
	const float InTangentMag = OldInTangent.Length();
	const FVector NewInTangentDirection = RelativeRotation.RotateVector(OldInTangentDirection);

	const FVector OldOutTangent = GetOutTangent(Index);
	const FVector OldOutTangentDirection = OldOutTangent.GetSafeNormal();
	const float OutTangentMag = OldOutTangent.Length();
	const FVector NewOutTangentDirection = RelativeRotation.RotateVector(OldOutTangentDirection);

	SetInTangent(Index, InTangentMag * NewInTangentDirection);
	SetOutTangent(Index, OutTangentMag * NewOutTangentDirection);
}

float FTangentSpline::FindNearest(const FVector& InLocation, float& OutSquaredDistance) const
{
	return FromInternalSplineSpace(GetSpline().FindNearest(InLocation, OutSquaredDistance));
}

float FTangentSpline::FindNearestOnSegment(const FVector& InLocation, int32 SegmentIndex, float& OutSquaredDistance) const
{
	return FromInternalSplineSpace(GetSpline().FindNearestOnSegment(InLocation, SegmentIndex, OutSquaredDistance));
}

FVector FTangentSpline::EvaluatePosition(float Parameter) const
{
	if (UE::Spline::GUseLegacyPositionEvaluation)
	{
		RebuildLegacyCurves();
		return PositionCurve.Eval(Parameter);
	}
	else
	{
		return Evaluate(ToInternalSplineSpace(Parameter));
	}
}

FVector FTangentSpline::EvaluateDerivative(float Parameter) const
{
	Parameter = ToInternalSplineSpace(Parameter);
	return GetSpline().GetTangent(Parameter);
}

FQuat FTangentSpline::EvaluateRotation(float Parameter) const
{
	if (UE::Spline::GUseLegacyRotationEvaluation)
	{
		RebuildLegacyCurves();
		return RotationCurve.Eval(Parameter);
	}
	else
	{
		return FTangentSpline::EvaluateAttribute<FQuat>(RotationAttrName, Parameter);
	}
}

FVector FTangentSpline::EvaluateScale(float Parameter) const
{
	if (UE::Spline::GUseLegacyScaleEvaluation)
	{
		RebuildLegacyCurves();
		return ScaleCurve.Eval(Parameter);
	}
	else
	{
		return FTangentSpline::EvaluateAttribute<FVector>(ScaleAttrName, Parameter);
	}
}

void FTangentSpline::UpdateSpline()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTangentSpline::UpdateSpline);

	// Update our parameterization, forward it to the rotation and scale channels, and then recompute tangents.
	Reparameterize();

	MarkReparamTableDirty();

	// Updates legacy curves based on points, never evaluates internal spline.
	RebuildLegacyCurves();
}

void FTangentSpline::UpdateSpline(const FUpdateSplineParams& Params)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTangentSpline::UpdateSpline);

	// todo: handled unhandled params

	if (UE::Spline::GSkipDoubleUpdate)
	{
		// Avoid updating the spline twice.
		constexpr bool bUpdateSpline = false;
		SetClosedLoop(Params.bClosedLoop, bUpdateSpline);
	}
	else
	{
		SetClosedLoop(Params.bClosedLoop);
	}

	GetSpline().SetStationaryEndpoints(Params.bStationaryEndpoints);
	ReparamStepsPerSegment = Params.ReparamStepsPerSegment;
	
	// Todo: enable this when hooking up spline input keys
	constexpr bool bPropagateLoopPosition = false;
	if constexpr (bPropagateLoopPosition)
	{
		if (Params.bClosedLoop)
		{
			const int32 NumPoints = GetNumberOfPoints();
			if (NumPoints > 0)
			{
				const float LastParam = GetParameterAtIndex(NumPoints - 1); // FSpline-style parameter
				const float LoopKey = Params.bLoopPositionOverride
					? Params.LoopPosition         // user-specified absolute closing key
					: LastParam + 1.0f;           // legacy default behaviour

				if (LoopKey > LastParam)
				{
					GetSpline().SetParameter(GetNumberOfPoints(), LoopKey);

					if (UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName))
					{
						ScaleChild->SetParameter(GetNumberOfPoints(), LoopKey);
					}

					if (UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName))
					{
						RotChild->SetParameter(GetNumberOfPoints(), LoopKey);
					}
				}
			}
		}
	}

	UpdateSpline();
}

void FTangentSpline::Reparameterize()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTangentSpline::Reparameterize);

	// Caching segment space attribute parameters so we can restore them (necessary because we store the mapping in parent space which are about to be invalidated).
	TMap<FName, TPair<FInterval1f, TArray<float>>> CachedChannelParameterizations;
	for (const FName& ChannelName : GetAttributeChannelNamesByValueType<float>())
	{
		if (ChannelName == RotationAttrName || ChannelName == ScaleAttrName || NumAttributeValues<float>(ChannelName) == 0)
		{
			continue;
		}

		ensureAlwaysMsgf(GetAttributeChannelRangeSpace(ChannelName) == EMappingRangeSpace::Parent, TEXT("Attribute channel mapping range space is not Parent!"));

		FInterval1f ChannelRangeInParentSpace = GetAttributeChannelRange(ChannelName);
		FInterval1f ChannelRangeInSegmentSpace = FInterval1f(FromInternalSplineSpace(ChannelRangeInParentSpace.Min), FromInternalSplineSpace(ChannelRangeInParentSpace.Max));

		CachedChannelParameterizations.FindOrAdd(ChannelName) = TPair<FInterval1f, TArray<float>>(ChannelRangeInSegmentSpace, CacheChannelKnots<float>(ChannelName));

		for (float& InternalKnot : CachedChannelParameterizations[ChannelName].Value)
		{
			InternalKnot = FromInternalSplineSpace(InternalKnot);
		}
	}

	GetSpline().Reparameterize(GetParameterizationPolicy());
	GetSpline().UpdateTangents();

	for (const FName& ChannelName : GetAttributeChannelNamesByValueType<float>())
	{
		if (ChannelName == RotationAttrName || ChannelName == ScaleAttrName || NumAttributeValues<float>(ChannelName) == 0)
		{
			continue;
		}

		const FInterval1f& ChannelRangeInSegmentSpace = CachedChannelParameterizations[ChannelName].Key;
		const FInterval1f ChannelRangeInParentSpace = FInterval1f(ToInternalSplineSpace(ChannelRangeInSegmentSpace.Min), ToInternalSplineSpace(ChannelRangeInSegmentSpace.Max));

		SetAttributeChannelRange(ChannelName, ChannelRangeInParentSpace, EMappingRangeSpace::Parent);

		for (float& InternalKnot : CachedChannelParameterizations[ChannelName].Value)
		{
			InternalKnot = ToInternalSplineSpace(InternalKnot);
		}

		RestoreChannelKnots(ChannelName, CachedChannelParameterizations[ChannelName].Value);
		if (UE::Geometry::Spline::TTangentBezierSpline<float>* Channel = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<float>>(ChannelName))
		{
			Channel->UpdateTangents();
		}
	}

	if (UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleSpline = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName))
	{
		ScaleSpline->SetKnotVector(GetSpline().GetKnotVector());
		ScaleSpline->UpdateTangents();
	}

	if (UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotSpline = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName))
	{
		RotSpline->SetKnotVector(GetSpline().GetKnotVector());
		RotSpline->UpdateTangents();
	}
}

float FTangentSpline::FromInternalSplineSpace(float Parameter) const
{
	float OutLocalParam;
	const int32 SegmentIndex = GetSpline().FindSegmentIndex(Parameter, OutLocalParam);
	return static_cast<float>(SegmentIndex) + OutLocalParam;
}
float FTangentSpline::ToInternalSplineSpace(float Parameter) const
{
	const int32 NumSegments = GetNumberOfSegments();

	if (NumSegments == 0)
	{
		return 0.f;
	}

	float ClampedParam = FMath::Clamp(Parameter, 0.0f, static_cast<float>(NumSegments));
	const int32 SegmentIndex = FMath::Min(FMath::FloorToInt(ClampedParam), NumSegments - 1);
	const float LocalT = ClampedParam - static_cast<float>(SegmentIndex); // Parameter [0,1] within segment
	return GetSegmentParameterRange(SegmentIndex).Interpolate(LocalT);
}

void FTangentSpline::MarkReparamTableDirty()
{
	ReparamTableNextVersion.Increment();
}

void FTangentSpline::UpdateReparamTable() const
{
	const int32 NumSegments = GetNumberOfSegments();

	auto IsReparamTableDirty = [this]()
		{
			return ReparamTableNextVersion.GetValue() != ReparamTableVersion;
		};

	if (!IsReparamTableDirty() || ReparamStepsPerSegment == 0 || NumSegments == 0)
	{
		return;
	}

	UE::TWriteScopeLock Lock(ReparamTableRWLock);

	if (!IsReparamTableDirty())
	{
		return;
	}

	// We can't rely on the next version to not change during the update.
	const uint32 CachedNextVersion = ReparamTableNextVersion.GetValue();

	ReparamTable.Points.Reset(NumSegments * ReparamStepsPerSegment + 1);
	float AccumulatedLength = 0.0f;
	for (int32 SegmentIndex = 0; SegmentIndex < NumSegments; ++SegmentIndex)
	{
		ReparamTable.Points.Emplace(AccumulatedLength, SegmentIndex, 0.0f, 0.0f, CIM_Linear);
		for (int32 Step = 1; Step < ReparamStepsPerSegment; ++Step)
		{
			const float Param = static_cast<float>(Step) / ReparamStepsPerSegment;
			ReparamTable.Points.Emplace(GetSegmentLength(SegmentIndex, Param) + AccumulatedLength, SegmentIndex + Param, 0.0f, 0.0f, CIM_Linear);
		}

		AccumulatedLength += GetSegmentLength(SegmentIndex, 1.0f);
	}
	ReparamTable.Points.Emplace(AccumulatedLength, static_cast<float>(NumSegments), 0.0f, 0.0f, CIM_Linear);

	ReparamTableVersion = CachedNextVersion;
}

void FTangentSpline::MarkLegacyCurvesDirty()
{
	if (UE::Spline::GImmediatelyUpdateLegacyCurves)
	{
		RebuildLegacyCurves();
	}
	else
	{
		LegacyCurvesNextVersion.Increment();
	}
}

void FTangentSpline::RebuildLegacyCurves() const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTangentSpline::RebuildLegacyCurves);

	// Curves are dirty if:
	// 1) Current version is not the same as next version (if next version == version, it has not been dirtied)
	// 2) UE::Spline::GImmediatelyUpdateLegacyCurves == true (legacy curves are updated any time they might be dirty)
	auto AreLegacyCurvesDirty = [this]()
		{
			return LegacyCurvesNextVersion.GetValue() != LegacyCurvesVersion || UE::Spline::GImmediatelyUpdateLegacyCurves;
		};

	if (!AreLegacyCurvesDirty())
	{
		return;
	}

	PositionCurve.Points.Reset(GetNumberOfPoints());
	RotationCurve.Points.Reset(GetNumberOfPoints());
	ScaleCurve.Points.Reset(GetNumberOfPoints());

	PositionCurve.bIsLooped = IsClosedLoop();
	PositionCurve.LoopKeyOffset = 1.f;
	RotationCurve.bIsLooped = IsClosedLoop();
	RotationCurve.LoopKeyOffset = 1.f;
	ScaleCurve.bIsLooped = IsClosedLoop();
	ScaleCurve.LoopKeyOffset = 1.f;

	using FRotationChannel = UE::Geometry::Spline::TTangentBezierSpline<FQuat>;
	using FScaleChannel = UE::Geometry::Spline::TTangentBezierSpline<FVector>;

	const FRotationChannel* RotationChannel = GetTypedAttributeChannel<FRotationChannel>(RotationAttrName);
	const FScaleChannel* ScaleChannel = GetTypedAttributeChannel<FScaleChannel>(ScaleAttrName);

	for (int32 i = 0; i < GetNumberOfPoints(); ++i)
	{
		const float AttributeParameter = static_cast<float>(i);

		// Additionally populate interp curves here so we don't double loop
		PositionCurve.Points.Emplace(AttributeParameter, GetSpline().GetValue(i), GetSpline().GetTangentIn(i), GetSpline().GetTangentOut(i), ConvertTangentModeToInterpCurveMode(GetSpline().GetTangentModes()[i]));
		RotationCurve.Points.Emplace(AttributeParameter, RotationChannel ? RotationChannel->GetValue(i) : FQuat::Identity);
		RotationCurve.Points.Last().InterpMode = CIM_CurveAuto;
		ScaleCurve.Points.Emplace(AttributeParameter, ScaleChannel ? ScaleChannel->GetValue(i) : FVector::OneVector);
		ScaleCurve.Points.Last().InterpMode = CIM_CurveAuto;
	}

	Algo::SortBy(RotationCurve.Points, &FInterpCurvePoint<FQuat>::InVal);
	Algo::SortBy(ScaleCurve.Points, &FInterpCurvePoint<FVector>::InVal);

	PositionCurve.AutoSetTangents(0.f, false);
	RotationCurve.AutoSetTangents(0.f, false);
	ScaleCurve.AutoSetTangents(0.f, false);

	LegacyCurvesVersion = LegacyCurvesNextVersion.GetValue();
}

FTangentSpline::FTangentBezierControlPoint FTangentSpline::ConvertToTangentBezierControlPoint(const FSplinePoint& Point) const
{
	FTangentBezierControlPoint NewPoint;
	NewPoint.Position = Point.Position;
	NewPoint.TangentIn = Point.ArriveTangent;
	NewPoint.TangentOut = Point.LeaveTangent;
	NewPoint.TangentMode = ConvertInterpCurveModeToTangentMode(
		ConvertSplinePointTypeToInterpCurveMode(Point.Type));
	return NewPoint;
}

void FTangentSpline::UpdatePointAttributes(const FSplinePoint& Point, int32 PointIndex)
{
	if (PointIndex < 0)
	{
		return;
	}

	SetRotation(PointIndex, Point.Rotation.Quaternion());
	SetScale(PointIndex, Point.Scale);

	MarkLegacyCurvesDirty();
}

float FTangentSpline::ConvertIndexToInternalParameter(int32 Index, float Fraction) const
{
	// Handle empty spline
	if (GetNumberOfPoints() <= 1)
		return 0.0f;

	// Clamp to valid range
	Index = FMath::Clamp(Index, 0, GetNumberOfPoints() - 1);

	// For exact index, just return parameter at that index
	if (FMath::IsNearlyZero(Fraction))
		return GetSpline().GetParameter(Index);

	// For fractional indices, interpolate
	int32 NextIndex = FMath::Min(Index + 1, GetNumberOfPoints() - 1);
	float StartParam = GetSpline().GetParameter(Index);
	float EndParam = GetSpline().GetParameter(NextIndex);

	return FMath::Lerp(StartParam, EndParam, Fraction);
}

int32 FTangentSpline::ConvertInternalParameterToNearestPointIndex(float Parameter) const
{
	// Handle empty spline
	if (GetNumberOfPoints() <= 1)
		return 0;

	// Find segment containing this parameter
	for (int32 i = 0; i < GetNumberOfPoints() - 1; i++)
	{
		float StartParam = GetSpline().GetParameter(i);
		float EndParam = GetSpline().GetParameter(i + 1);

		if (Parameter >= StartParam && Parameter <= EndParam)
		{
			// Return closer index
			float Fraction = (Parameter - StartParam) / FMath::Max(EndParam - StartParam, UE_SMALL_NUMBER);
			return (Fraction <= 0.5f) ? i : (i + 1);
		}
	}

	// Out of range
	return (Parameter < GetSpline().GetParameter(0)) ? 0 : (GetNumberOfPoints() - 1);
}

void FTangentSpline::ValidateRotScale() const
{
	if (!UE::Spline::GValidateRotScale)
	{
		return;
	}

	// Validate child existence
	UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotSpline = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
	UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleSpline = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);
	ensure(RotSpline && ScaleSpline);

	if (RotSpline && ScaleSpline)
	{
		// Validate number of points
		int32 NumControlPoints = GetNumberOfPoints();
		int32 NumRotPoints = RotSpline->GetNumPoints();
		int32 NumScalePoints = ScaleSpline->GetNumPoints();
		ensure(NumControlPoints == NumRotPoints && NumRotPoints == NumScalePoints);

		// Validate control point -> attr point mapping
		for (int32 i = 0; i < NumControlPoints; i++)
		{
			float InternalParam = GetSpline().GetParameter(i);

			float ExpectedRotParam = MapParameterToChildSpace(RotationAttrName, InternalParam);
			float ActualRotParam = RotSpline->GetParameter(i);
			ensure(FMath::IsNearlyEqual(ExpectedRotParam, ActualRotParam, UE_KINDA_SMALL_NUMBER));

			float ExpectedScaleParam = MapParameterToChildSpace(ScaleAttrName, InternalParam);
			float ActualScaleParam = ScaleSpline->GetParameter(i);
			ensure(FMath::IsNearlyEqual(ExpectedScaleParam, ActualScaleParam, UE_KINDA_SMALL_NUMBER));
		}
	}
}

bool FLegacyTangentSpline::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	Ar << PositionCurve;
	Ar << RotationCurve;
	Ar << ScaleCurve;
	Ar << ReparamTable;

	return true;
}