// Copyright Epic Games, Inc. All Rights Reserved.

#include "Curves/Spline.h"

#include "BoxTypes.h"
#include "Async/TransactionallySafeMutex.h"
#include "Components/SplineComponent.h"	// for FSplineCurves, ideally removed
#include "Misc/Base64.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Splines/TangentBezierSpline.h"
#include "Splines/MultiSpline.h"
#include "UObject/FortniteMainBranchObjectVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Spline)

using UE::Geometry::FInterval1f;

const FInterpCurveVector FSpline::PositionCurve;
const FInterpCurveQuat FSpline::RotationCurve;
const FInterpCurveVector FSpline::ScaleCurve;

namespace UE::Spline
{

int32 GImplementation = 0;
#if WITH_EDITOR
static FTSSimpleMulticastDelegate& GetOnSplineImplementationChanged()
{
	static FTSSimpleMulticastDelegate OnSplineImplementationChanged;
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
#endif
FAutoConsoleVariableRef CVarSplineImplementation(
	TEXT("Spline.Implementation"),
	GImplementation,
	TEXT("0) Not Implemented - 1) Legacy Implementation - 2) New Implementation")
#if WITH_EDITOR
	,FConsoleVariableDelegate::CreateStatic(&SplineImplementationSink)
#else
	,ECVF_ReadOnly		// In non-editor builds, this CVar should exist so that GImplementation is properly set but it should not be changed by the user.
#endif
);
	
bool GApproximateTangents = false;
FAutoConsoleVariableRef CVarApproximateTangents(
	TEXT("Spline.ApproximateTangents"),
	GApproximateTangents,
	TEXT("True if we should approximate tangents using the central difference formula.")
);

bool GFallbackFindNearest = false;
FAutoConsoleVariableRef CVarFallbackFindNearest(
	TEXT("Spline.FallbackFindNearest"),
	GFallbackFindNearest,
	TEXT("True if we should implement FindNearest and FindNearestOnSegment using an intermediate spline representation. Only applies if Spline.Implementation == 2.")
);

bool GImmediatelyUpdateLegacyCurves = false;
FAutoConsoleVariableRef CVarImmediatelyUpdateLegacyCurves(
	TEXT("Spline.ImmediatelyUpdateLegacyCurves"),
	GImmediatelyUpdateLegacyCurves,
	TEXT("If true, mutating operations immediately rebuild legacy curves. If false, legacy curves are updated only when requested.")
);

// WARNING! THIS BREAKS EXISTING TEXT REPRESENTATION WHEN CHANGED, IT WILL ABSOLUTELY TRASH YOUR STUFF IF YOU CHANGE WILLY-NILLY
bool GEncodeAsHex = true;
// FAutoConsoleVariableRef CVarEncodeAsHex(
// 	TEXT("Spline.EncodeAsHex"),
// 	GEncodeAsHex,
// 	TEXT("If true, splines are imported/exported using hexadecimal encoding. If false, the data is encoded in base 64.")
// );

bool GValidateRotScale = false;
FAutoConsoleVariableRef CVarValidateRotScale(
	TEXT("Spline.ValidateRotScale"),
	GValidateRotScale,
	TEXT("True if we should validate rotation and scale attributes when structurally modifying the spline.")
);
	
}


/**
 * Converts from EInterpCurveMode to ETangentMode
 */
inline UE::Geometry::Spline::ETangentMode ConvertInterpCurveModeToTangentMode(EInterpCurveMode Mode)
{
	switch (Mode)
	{
	case CIM_Linear:
		return UE::Geometry::Spline::ETangentMode::Linear;
	case CIM_CurveAuto:
		return UE::Geometry::Spline::ETangentMode::Auto;
	case CIM_Constant:
		return UE::Geometry::Spline::ETangentMode::Constant;
	case CIM_CurveUser:
		return UE::Geometry::Spline::ETangentMode::User;
	case CIM_CurveBreak:
		return UE::Geometry::Spline::ETangentMode::Broken;
	case CIM_CurveAutoClamped:
		return UE::Geometry::Spline::ETangentMode::AutoClamped;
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
	case UE::Geometry::Spline::ETangentMode::Linear:
		return CIM_Linear;
	case UE::Geometry::Spline::ETangentMode::Auto:
		return CIM_CurveAuto;
	case UE::Geometry::Spline::ETangentMode::Constant:
		return CIM_Constant;
	case UE::Geometry::Spline::ETangentMode::User:
		return CIM_CurveUser;
	case UE::Geometry::Spline::ETangentMode::Broken:
		return CIM_CurveBreak;
	case UE::Geometry::Spline::ETangentMode::AutoClamped:
		return CIM_CurveAutoClamped;
	case UE::Geometry::Spline::ETangentMode::Unknown:
	default:
		return CIM_Unknown;
	}
}

/**
 * FNewSpline Definition
 *
 * A spline that provides tangent-based control over curve shape while using 
 * piecewise Bezier curves internally for evaluation. Supports both manual
 * tangent control and automatic tangent computation.
 */

class FNewSpline: public UE::Geometry::Spline::TMultiSpline<UE::Geometry::Spline::FTangentBezierSpline3d>
{
	using FTangentBezierControlPoint = UE::Geometry::Spline::TTangentBezierControlPoint<FVector3d>;
	
public:
	
    FNewSpline();
    FNewSpline(const FNewSpline& Other);
	FNewSpline(const FLegacySpline& Other);
	FNewSpline(const FSplineCurves& Other);
	virtual ~FNewSpline() override = default;
    FNewSpline& operator=(const FNewSpline& Other);

	bool operator!=(const FNewSpline& Other) const;

    virtual bool Serialize(FArchive& Ar) override;
    friend FArchive& operator<<(FArchive& Ar, FNewSpline& Spline)
    {
        Spline.Serialize(Ar);
        return Ar;
    }

	float GetSegmentLength(const int32 Index, const float Param, const FVector& Scale3D = FVector(1.0f)) const;
	float GetSplineLength();
	
    virtual void SetClosedLoop(bool bInClosedLoop) override;

	void Reset();
	
	void ResetRotation();
	void ResetScale();
	
    void AddPoint(const FSplinePoint& Point);
	void InsertPoint(const FSplinePoint& Point, int32 Index);
	FSplinePoint GetPoint(int32 Index) const;
    void RemovePoint(int32 Index);

	void SetLocation(int32 Index, const FVector& InLocation);
	FVector GetLocation(const int32 Index) const;
	
	void SetInTangent(const int32 Index, const FVector& InTangent);
	FVector GetInTangent(const int32 Index) const;
	
	void SetOutTangent(const int32 Index, const FVector& OutTangent);
	FVector GetOutTangent(const int32 Index) const;

	void SetRotation(int32 Index, const FQuat& InRotation);
	FQuat GetRotation(const int32 Index) const;
	
	void SetScale(int32 Index, const FVector& InScale);
	FVector GetScale(const int32 Index) const;
	
	void SetSplinePointType(int32 Index, EInterpCurveMode Type);
	EInterpCurveMode GetSplinePointType(int32 Index) const;

	void SetParameterAtIndex(int32 Index, float Parameter);
	float GetParameterAtIndex(int32 Index) const;
	float GetParameterAtDistance(float Distance);
	float GetDistanceAtParameter(float Parameter);
	int32 GetIndexAtParameter(float Parameter) const;

    virtual float FindNearest(const FVector& InLocation, float& OutSquaredDistance) const override;
    float FindNearestOnSegment(const FVector& InLocation, int32 SegmentIndex, float& OutSquaredDistance) const;
	
	/** Parameter based evaluation API. */
	FVector EvaluatePosition(float Parameter) const;	// Not named Evaluate because we would be shadowing non-virtual base, this maps parameters
    FVector EvaluateDerivative(float Parameter) const;
	FQuat EvaluateRotation(float Parameter) const;
	FVector EvaluateScale(float Parameter) const;

	// Templated Channel Creation/Query functions
	template <typename AttrType> int32 NumAttributeValues(FName Name) const;

	// Templated Attribute Interaction by Index functions
	template <typename AttrType> AttrType GetAttributeValue(const FName& Name, int32 Index) const;
	template <typename AttrType> void SetAttributeValue(FName Name, const AttrType& Value, int32 Index);
	template <typename AttrType> void RemoveAttributeValue(FName Name, int32 Index);
	template <typename AttrType> int32 SetAttributeParameter(const FName& Name, int32 Index, float ParentSpaceParameter);
	template <typename AttrType> float GetAttributeParameter(const FName& Name, int32 Index) const;

	// Templated Attribute Interaction by Parameter functions
	template <typename AttrType> int32 AddAttributeValue(FName Name, const AttrType& Value, float Parameter);
	
	/** Updates the spline using the current configuration. */
	void UpdateSpline();

	/** Updates the spline configuration, then updates the spline. */
	void UpdateSpline(const FSpline::FUpdateSplineParams& Params);

	const FInterpCurveVector& GetSplinePointsPosition() const { return PositionCurve; }
	const FInterpCurveQuat& GetSplinePointsRotation() const { return RotationCurve; }
	const FInterpCurveVector& GetSplinePointsScale() const { return ScaleCurve; }

private:

	/** Inspired by FDynamicMesh3::FChangeStamp. */
	struct FChangeStamp
	{
		FChangeStamp()
		{}
		
		UE_NONCOPYABLE(FChangeStamp);

		/** Updates the change stamp in an thread-safe, transactionally-safe way. */
		void Increment()
		{
			Mutex.Lock();
			++Value;
			Mutex.Unlock();
		}

		/** Returns the current change value in a thread-safe, transactionally-safe way. */
		uint32 GetValue() const
		{
			Mutex.Lock();
			uint32 Result = Value;
			Mutex.Unlock();

			return Result;
		}

	private:
		
		/** Guards `Value`. */
		mutable UE::FTransactionallySafeMutex Mutex;

		/** The change stamp is incremented when modifications occur. It's guarded by `Mutex`. */
		uint32 Value = 1;
	};

	FInterpCurveFloat ReparamTable;
	FChangeStamp ReparamTableNextVersion;
	uint32 ReparamTableVersion = 0;
	FRWLock ReparamTableRWLock;
	
	static inline const FName RotationAttrName = FName("Rotation");
	static inline const FName ScaleAttrName = FName("Scale");

	/** Legacy Curves: */
    FInterpCurveVector PositionCurve;
	FInterpCurveQuat RotationCurve;
	FInterpCurveVector ScaleCurve;
	FChangeStamp LegacyCurvesNextVersion;
	uint32 LegacyCurvesVersion = 0;
	
	int32 ReparamStepsPerSegment = 10;

	// valid when the spline has 1 point. this lets us remember the desired parameter value to integrate it into the actual knot vector which doesn't exist til we have a full segment
	TOptional<float> FirstPointParameter;

	// Valid when the spline is looped and the update parameters specify an override loop parameter (i.e. the parameter of the virtual closing point).
	TOptional<float> LoopParameter;
	
private:

	// In order for FSpline to access the parameter mapping functions below.
	// The alternative is to redefine a bunch of MultiSpline functions to do the remapping internally, but this is a bit of a pain.
	friend struct FSpline;

	void MarkReparamTableDirty();
	
	/** Clears and repopulates reparameterization attribute channels. */
	void UpdateReparamTable();

	void MarkLegacyCurvesDirty();

	/** Clears and repopulates PositionCurve, RotationCurve, and ScaleCurve */
	void RebuildLegacyCurves();

	/** Converts FSplinePoint to FTangentBezierControlPoint */
    FTangentBezierControlPoint ConvertToTangentBezierControlPoint(const FSplinePoint& Point) const;

    /**
     * Updates the attributes of a point in the spline
     * @param Point 
     * @param PointIndex 
     */
    void UpdatePointAttributes(const FSplinePoint& Point, int32 PointIndex);
	
	/**
	 * Converts an index (possibly fractional) to a parameter value in internal spline space.
	 */
	float ConvertIndexToInternalParameter(int32 Index, float Fraction = 0.0f) const;

    /**
	 * Converts an internal spline space parameter value to the closest index
	 */
	int32 ConvertInternalParameterToNearestPointIndex(float Parameter) const;

	void ValidateRotScale() const;
};

template <typename AttrType>
int32 FNewSpline::AddAttributeValue(FName Name, const AttrType& Value, float Parameter)
{
	using AttrSplineType = UE::Geometry::Spline::TTangentBezierSpline<AttrType>;
	using ControlPointType = UE::Geometry::Spline::TTangentBezierControlPoint<AttrType>;
	
	if (AttrSplineType* Channel = GetTypedAttributeChannel<AttrSplineType>(Name))
	{
		ControlPointType ControlPoint = ControlPointType(Value);
		int32 NumPoints = Channel->GetNumPoints();

		float ParentSpaceParameter = Parameter;
		FInterval1f MappedChildSpace = GetMappedChildSpace(Name);
		
		// Special case for empty spline
		if (NumPoints == 0)
		{
			Channel->AppendPoint(ControlPoint);
			SetAttributeChannelRange(Name, FInterval1f(ParentSpaceParameter, ParentSpaceParameter), EMappingRangeSpace::Parent);
			return 0;
		}

		if (NumPoints == 1)
		{
			if (ParentSpaceParameter > MappedChildSpace.Min)
			{
				Channel->AppendPoint(ControlPoint);
				Channel->Reparameterize(UE::Geometry::Spline::EParameterizationPolicy::Uniform);
				SetAttributeChannelRange(Name, FInterval1f(MappedChildSpace.Min, ParentSpaceParameter), EMappingRangeSpace::Parent);
				return 1;
			}
			else
			{
				Channel->PrependPoint(ControlPoint);
				Channel->Reparameterize(UE::Geometry::Spline::EParameterizationPolicy::Uniform);
				SetAttributeChannelRange(Name, FInterval1f(ParentSpaceParameter, MappedChildSpace.Min), EMappingRangeSpace::Parent);
				return 0;
			}
		}

		// append case
		if (ParentSpaceParameter > MappedChildSpace.Max)
		{
			// It is important to compute ChildSpaceParameter before the AppendPoint call, otherwise it will not be correct.
			float ChildSpaceParameter = MapParameterToChildSpace(Name, ParentSpaceParameter);
			Channel->AppendPoint(ControlPoint);

			// By growing the child space and the mapped parent range proportionally, we keep the internal points stable in parent space.
			Channel->SetParameter(Channel->GetNumPoints() - 1, ChildSpaceParameter);
			SetAttributeChannelRange(Name, FInterval1f(MappedChildSpace.Min, ParentSpaceParameter), EMappingRangeSpace::Parent);
			
			return Channel->GetNumPoints() - 1;
		}

		// prepend case
		if (ParentSpaceParameter < MappedChildSpace.Min)
		{
			// It is important to compute ChildSpaceParameter before the AppendPoint call, otherwise it will not be correct.
			float ChildSpaceParameter = MapParameterToChildSpace(Name, ParentSpaceParameter);
			Channel->PrependPoint(ControlPoint);

			// By growing the child space and the mapped parent range proportionally, we keep the internal points stable in parent space.
			Channel->SetParameter(0, ChildSpaceParameter);
			SetAttributeChannelRange(Name, FInterval1f(ParentSpaceParameter, MappedChildSpace.Max), EMappingRangeSpace::Parent);
			
			return 0;
		}
		
		float ChildSpaceParameter = MapParameterToChildSpace(Name, ParentSpaceParameter);
		float LocalT;
		int32 SegmentIndex = Channel->FindSegmentIndex(ChildSpaceParameter, LocalT);
		
		int NewPointIndex = Channel->InsertPointAtSegmentParam(SegmentIndex, LocalT, ControlPoint);
		return NewPointIndex;
	}

	return INDEX_NONE;
}

template <typename AttrType>
void FNewSpline::SetAttributeValue(FName Name, const AttrType& Value, int32 Index)
{
	using AttrSplineType = UE::Geometry::Spline::TTangentBezierSpline<AttrType>;

	if (AttrSplineType* Channel = GetTypedAttributeChannel<AttrSplineType>(Name))
	{
		Channel->SetValue(Index, Value);
	}
}

template <typename AttrType>
void FNewSpline::RemoveAttributeValue(FName Name, int32 Index)
{
	using AttrSplineType = UE::Geometry::Spline::TTangentBezierSpline<AttrType>;

	if (AttrSplineType* Channel = GetTypedAttributeChannel<AttrSplineType>(Name))
	{
		if (Channel->GetNumPoints() > 1)
		{
			if (Index == 0)
			{
				FInterval1f NewMappingRange = GetMappedChildSpace(Name);
				NewMappingRange.Min = GetAttributeParameter<AttrType>(Name, Index + 1);
				SetAttributeChannelRange(Name, NewMappingRange, EMappingRangeSpace::Parent);
			}
			else if (Index == Channel->GetNumPoints() - 1)
			{
				FInterval1f NewMappingRange = GetMappedChildSpace(Name);
				NewMappingRange.Max = GetAttributeParameter<AttrType>(Name, Index - 1);
				SetAttributeChannelRange(Name, NewMappingRange, EMappingRangeSpace::Parent);
			}
		}
		
		Channel->RemovePoint(Index);
	}
}

template <typename AttrType>
AttrType FNewSpline::GetAttributeValue(const FName& Name, int32 Index) const
{
	using AttrSplineType = UE::Geometry::Spline::TTangentBezierSpline<AttrType>;
	
	if (AttrSplineType* Channel = GetTypedAttributeChannel<AttrSplineType>(Name))
	{
		return Channel->GetValue(Index);
	}

	return AttrType();
}

template <typename AttrType>
int32 FNewSpline::NumAttributeValues(FName Name) const
{
	using AttrSplineType = UE::Geometry::Spline::TTangentBezierSpline<AttrType>;
	
	if (AttrSplineType* Channel = GetTypedAttributeChannel<AttrSplineType>(Name))
	{
		return Channel->GetNumPoints();
	}

	return 0;
}

template <typename AttrType>
int32 FNewSpline::SetAttributeParameter(const FName& Name, int32 Index, float Parameter)
{
	using AttrSplineType = UE::Geometry::Spline::TTangentBezierSpline<AttrType>;
	
	if (AttrSplineType* Channel = GetTypedAttributeChannel<AttrSplineType>(Name))
	{
		float ParentSpaceParameter = Parameter;

		// Prevent collapse of the channel space and keep it starting at 0.
		auto SanitizeChannelSpace = [Channel]()
		{
			const FInterval1f ChannelSpace = Channel->GetParameterSpace();
			const float KnotOffset = -1.f * ChannelSpace.Min;
			const float KnotScaleFactor = 1.f / (ChannelSpace.Max - ChannelSpace.Min);
			TArray<UE::Geometry::Spline::FKnot> Knots = Channel->GetKnotVector();
			for (UE::Geometry::Spline::FKnot& Knot : Knots)
			{
				Knot.Value += KnotOffset;
				Knot.Value *= KnotScaleFactor;
			}
			Channel->SetKnotVector(Knots);
		};
		
		// Helper to prevent code duplication.
		// Uses current value of Index and ParentSpaceParameter at the time of calling to update the attribute parameter.
		auto SetParentSpaceParameter = [this, &ParentSpaceParameter, Name, Channel, &Index]() -> int32
		{
			const float CurrentChildSpaceParameter = MapParameterToChildSpace(Name, GetAttributeParameter<AttrType>(Name, Index));
			const float DesiredChildSpaceParameter = MapParameterToChildSpace(Name, ParentSpaceParameter);

			constexpr float MinStep = 2.f * UE_KINDA_SMALL_NUMBER;
			float NewChildSpaceParameter = DesiredChildSpaceParameter > CurrentChildSpaceParameter
				? FMath::Max(DesiredChildSpaceParameter, CurrentChildSpaceParameter + MinStep)
				: FMath::Min(DesiredChildSpaceParameter, CurrentChildSpaceParameter - MinStep);
			
			return Channel->SetParameter(Index, NewChildSpaceParameter);
		};

		/**
		 * Cases we handle below:
		 * 1) Moving the only existing attribute.
		 * 2) Moving an endpoint for a 2 point channel.
		 * 3) Moving the first endpoint for a 3+ point channel.
		 * 4) Moving the last endpoint for a 3+ point channel.
		 * 5) Moving an internal point.
		 */
		
		if (Channel->GetNumPoints() == 1)						// Case 1: Moving the only attribute
		{
			SetAttributeChannelRange(Name, FInterval1f(ParentSpaceParameter, ParentSpaceParameter), EMappingRangeSpace::Parent);
			return Index;
		}
		else if (Channel->GetNumPoints() == 2)					// Case 2: Moving an end point while no internal points exist.
		{
			FInterval1f MappedRange = GetMappedChildSpace(Name);
			float& RangeBound = Index == 0 ? MappedRange.Min : MappedRange.Max;
			RangeBound = ParentSpaceParameter;

			if (MappedRange.Min > MappedRange.Max)
			{
				// The mapping range will flip, swap end points and un-flip.
				Channel->SetParameter(1, Channel->GetParameter(0) - 1.f);	// It doesn't actually matter what we do here, as long as we get the ordering & mapping range correct.
				SetAttributeChannelRange(Name, FInterval1f(MappedRange.Max, MappedRange.Min), EMappingRangeSpace::Parent);
				Index = Index == 0 ? 1 : 0;
			}
			else
			{
				SetAttributeChannelRange(Name, MappedRange, EMappingRangeSpace::Parent);
			}

			return Index;
		}
		else if (Index == 0)									// Case 3: Moving the first point (which has exactly 1 neighbor)
		{
			TArray<float> InternalParameters;
			for (int InternalIdx = 1; InternalIdx < Channel->GetNumPoints() - 1; ++InternalIdx)
			{
				InternalParameters.Add(MapParameterFromChildSpace(Name, Channel->GetParameter(InternalIdx)));
			}

			float ParentSpaceUpperBound = GetMappedChildSpace(Name).Max;
			const float NeighborParentSpaceParameter = GetAttributeParameter<AttrType>(Name, Index + 1);
			const bool bAttributesWillReorder = ParentSpaceParameter > NeighborParentSpaceParameter;

			// If the end point is passing its neighbor, we need to actually reshuffle the points.
			if (bAttributesWillReorder)
			{
				Index = SetParentSpaceParameter();

				// Shift values left up to the last invalidated index.
				const int32 InvalidatedInternalParameterIdx = FMath::Clamp(Index - 1, 0, InternalParameters.Num() - 1);
				for (int InternalParameterIdx = 1; InternalParameterIdx <= InvalidatedInternalParameterIdx; ++InternalParameterIdx)
				{
					InternalParameters[InternalParameterIdx - 1] = InternalParameters[InternalParameterIdx];
				}
				
				// Do one of 2 things to the actual invalidated index:
				if (Index == Channel->GetNumPoints() - 1)
				{
					// Old upper end point is now an internal point and needs to be re-parameterized.
					InternalParameters[InvalidatedInternalParameterIdx] = ParentSpaceUpperBound;
				}
				else
				{
					// Old lower end point is now an internal point and needs to be re-parameterized.
					InternalParameters[InvalidatedInternalParameterIdx] = ParentSpaceParameter;
				}
			}
			
			// Updates the lower bound of the mapping range.
			ParentSpaceUpperBound = Index == Channel->GetNumPoints() - 1 ? ParentSpaceParameter : ParentSpaceUpperBound;
			const float ParentSpaceLowerBound = bAttributesWillReorder ? NeighborParentSpaceParameter : ParentSpaceParameter;
			SetAttributeChannelRange(Name, FInterval1f(ParentSpaceLowerBound, ParentSpaceUpperBound), EMappingRangeSpace::Parent);

			// Re-parameterize the internal points so that they do not move in parent space after the mapping range changed
			for (int InternalIdx = 1; InternalIdx < Channel->GetNumPoints() - 1; ++InternalIdx)
			{
				Channel->SetParameter(InternalIdx, MapParameterToChildSpace(Name, InternalParameters[InternalIdx - 1]));
			}
			
			if (bAttributesWillReorder)
			{
				SanitizeChannelSpace();
			}
			
			return Index;
		}
		else if (Index == Channel->GetNumPoints() - 1)			// Case 4: Moving the last point (which has exactly 1 neighbor)
		{
			// Save internal attribute point parameters for later re-parameterization after changing the child space mapping.
			TArray<float> InternalParameters;
			for (int InternalIdx = 1; InternalIdx < Channel->GetNumPoints() - 1; ++InternalIdx)
			{
				InternalParameters.Add(MapParameterFromChildSpace(Name, Channel->GetParameter(InternalIdx)));
			}

			float ParentSpaceLowerBound = GetMappedChildSpace(Name).Min;
			const float NeighborParentSpaceParameter = GetAttributeParameter<AttrType>(Name, Index - 1);
			const bool bAttributesWillReorder = ParentSpaceParameter < NeighborParentSpaceParameter;
			
			// If the end point is passing its neighbor, we need to actually reshuffle the points.
			if (bAttributesWillReorder)
			{
				Index = SetParentSpaceParameter();

				// Shift values right up to the last invalidated index.
				const int32 InvalidatedInternalParameterIdx = FMath::Clamp(Index - 1, 0, InternalParameters.Num() - 1);
				for (int InternalParameterIdx = InternalParameters.Num() - 2; InternalParameterIdx >= InvalidatedInternalParameterIdx; --InternalParameterIdx)
				{
					InternalParameters[InternalParameterIdx + 1] = InternalParameters[InternalParameterIdx];
				}
				
				// Do one of 2 things to the actual invalidated index:
				if (Index == 0)
				{
					// Old upper end point is now an internal point and needs to be re-parameterized.
					InternalParameters[InvalidatedInternalParameterIdx] = ParentSpaceLowerBound;
				}
				else
				{
					// Old lower end point is now an internal point and needs to be re-parameterized.
					InternalParameters[InvalidatedInternalParameterIdx] = ParentSpaceParameter;
				}
			}

			// Update the child space mapping
			ParentSpaceLowerBound = Index == 0 ? ParentSpaceParameter : ParentSpaceLowerBound;
			float ParentSpaceUpperBound = bAttributesWillReorder ? NeighborParentSpaceParameter : ParentSpaceParameter; // Prevent over-shrinking if we reshuffle.
			SetAttributeChannelRange(Name, FInterval1f(ParentSpaceLowerBound, ParentSpaceUpperBound), EMappingRangeSpace::Parent);
			
			// Re-parameterize the internal points so that they do not move in parent space after the mapping range changed
			for (int InternalIdx = 1; InternalIdx < Channel->GetNumPoints() - 1; ++InternalIdx)
			{
				Channel->SetParameter(InternalIdx, MapParameterToChildSpace(Name, InternalParameters[InternalIdx - 1]));
			}

			if (bAttributesWillReorder)
			{
				SanitizeChannelSpace();
			}
		
			return Index;
		}
		else													// Case 5: Moving an internal point (which has exactly 2 neighbors)
		{
			FInterval1f MappedRange = GetMappedChildSpace(Name);
			Index = SetParentSpaceParameter();
			
			if (Index == 0)
			{
				// The internal point is now the lower end point
				MappedRange.Min = ParentSpaceParameter;
			}
			else if (Index == Channel->GetNumPoints() - 1)
			{
				// The internal point is now the upper end point
				MappedRange.Max = ParentSpaceParameter;
			}
			
			SetAttributeChannelRange(Name, MappedRange, EMappingRangeSpace::Parent);
			
			return Index;
		}
	}
	
	return INDEX_NONE;
}

template <typename AttrType>
float FNewSpline::GetAttributeParameter(const FName& Name, int32 Index) const
{
	using AttrSplineType = UE::Geometry::Spline::TTangentBezierSpline<AttrType>;
	
	if (AttrSplineType* Channel = GetTypedAttributeChannel<AttrSplineType>(Name))
	{
		return MapParameterFromChildSpace(Name, Channel->GetParameter(Index));
	}
	return 0.0f;
}

/** FLegacySpline Definition */

class FLegacySpline
{
	FInterpCurveVector PositionCurve;
	FInterpCurveQuat RotationCurve;
	FInterpCurveVector ScaleCurve;
	FInterpCurveFloat ReparamTable;
	
public:

	ENGINE_API FLegacySpline() = default;
	ENGINE_API FLegacySpline(const FNewSpline& Other);
	ENGINE_API FLegacySpline(const FSplineCurves& Other);
	
	/* Control Point Index Interface */

	void AddPoint(const FSplinePoint& InPoint);
	void InsertPoint(const FSplinePoint& InPoint, int32 Index);
	FSplinePoint GetPoint(const int32 Index) const;
	void RemovePoint(int32 Index);
	
	void SetLocation(int32 Index, const FVector& InLocation);
	FVector GetLocation(const int32 Index) const;
	
	void SetInTangent(const int32 Index, const FVector& InTangent);
	FVector GetInTangent(const int32 Index) const;
	
	void SetOutTangent(const int32 Index, const FVector& OutTangent);
	FVector GetOutTangent(const int32 Index) const;

	void SetRotation(int32 Index, const FQuat& InRotation);
	FQuat GetRotation(const int32 Index) const;
	
	void SetScale(int32 Index, const FVector& InScale);
	FVector GetScale(const int32 Index) const;
	
	void SetSplinePointType(int32 Index, EInterpCurveMode Type);
	EInterpCurveMode GetSplinePointType(int32 Index) const;

	void SetParameterAtIndex(int32 Index, float Parameter);
	float GetParameterAtIndex(int32 Index) const;
	float GetParameterAtDistance(float Distance) const;
	float GetDistanceAtParameter(float Parameter) const;
	int32 GetIndexAtParameter(float Parameter) const;
	
	/* Parameter Interface */

	FVector Evaluate(float Param) const;
	FVector EvaluateDerivative(float Param) const;
	FQuat EvaluateRotation(float Param) const;
	FVector EvaluateScale(float Param) const;
	float FindNearest(const FVector& InLocation, float& OutSquaredDist) const;
	float FindNearestOnSegment(const FVector& InLocation, int32 SegmentIndex, float& OutSquaredDist) const;
	
	/* Misc Interface */
	
	bool operator==(const FLegacySpline& Other) const
	{
		return PositionCurve == Other.PositionCurve
			&& RotationCurve == Other.RotationCurve
			&& ScaleCurve == Other.ScaleCurve;
	}

	bool operator!=(const FLegacySpline& Other) const
	{
		return !(*this == Other);
	}
	
	friend ENGINE_API FArchive& operator<<(FArchive& Ar, FLegacySpline& Spline)
	{
		Spline.Serialize(Ar);
		return Ar;
	}
	bool Serialize(FArchive& Ar);
	
	FInterpCurveVector& GetSplinePointsPosition() { return PositionCurve; }
	const FInterpCurveVector& GetSplinePointsPosition() const { return PositionCurve; }
	FInterpCurveQuat& GetSplinePointsRotation() { return RotationCurve; }
	const FInterpCurveQuat& GetSplinePointsRotation() const { return RotationCurve; }
	FInterpCurveVector& GetSplinePointsScale() { return ScaleCurve; }
	const FInterpCurveVector& GetSplinePointsScale() const { return ScaleCurve; }

	/** Returns the length of the specified spline segment up to the parametric value given */
	float GetSegmentLength(const int32 Index, const float Param, const FVector& Scale3D = FVector(1.0f)) const;

	/** Returns total length along this spline */
	float GetSplineLength() const;
	
	/** Returns the total number of control points on this spline. */
	int32 GetNumControlPoints() const;
	
	/** Reset the spline to an empty spline. */
	void Reset();
	
	/** Reset the rotation attribute channel to default values. */
	void ResetRotation();
	
	/** Reset the scale attribute channel to default values. */
	void ResetScale();
	
	/** Update the spline's internal data according to the passed-in params. */
	void UpdateSpline(const FSpline::FUpdateSplineParams& InParams);
};



/** FSpline Implementation */

FSpline::FSpline()
: CurrentImplementation(UE::Spline::GImplementation)
, Version(0xffffffff)
{
	
#if WITH_EDITOR
	PreviousImplementation = 0;
#endif
	
	switch (CurrentImplementation)
	{
	default: break;		// Intentionally doing nothing
	case 1: LegacyData = MakeShared<FLegacySpline>(); break;
	case 2: NewData = MakeShared<FNewSpline>(); break;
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
		*LegacyData = Other.LegacyData ? *Other.LegacyData : FLegacySpline();
		break;
	case 2:
		*NewData = Other.NewData ? *Other.NewData : FNewSpline();
		break;
	}
	
	Version++;
	
	return *this;
}

FSpline& FSpline::operator=(const FSplineCurves& Other)
{
	switch (CurrentImplementation)
	{
	default:
		break;
	case 1:
		*LegacyData = FLegacySpline(Other);
		break;
	case 2:
		*NewData = FNewSpline(Other);
		break;
	}
	
	Version++;
	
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

void FSpline::AddPoint(const FSplinePoint& InPoint)
{
	switch (CurrentImplementation)
	{
	default: break;		// Intentionally doing nothing
	case 1: LegacyData->AddPoint(InPoint); break;
	case 2: NewData->AddPoint(InPoint); break;
	}
}

void FSpline::InsertPoint(const FSplinePoint& InPoint, int32 Index)
{
	switch (CurrentImplementation)
	{
	default: break;		// Intentionally doing nothing
	case 1: LegacyData->InsertPoint(InPoint, Index); break;
	case 2: NewData->InsertPoint(InPoint, Index); break;
	}
}

FSplinePoint FSpline::GetPoint(const int32 Index) const
{
	switch (CurrentImplementation)
	{
	default: return FSplinePoint();		// Intentionally doing nothing
	case 1: return LegacyData->GetPoint(Index);
	case 2: return NewData->GetPoint(Index);
	}
}

void FSpline::RemovePoint(const int32 Index)
{
	switch (CurrentImplementation)
	{
	default: break;		// Intentionally doing nothing
	case 1: LegacyData->RemovePoint(Index); break;
	case 2: NewData->RemovePoint(Index); break;
	}
}

void FSpline::SetLocation(int32 Index, const FVector& InLocation)
{
	switch (CurrentImplementation)
	{
	default: break;		// Intentionally doing nothing
	case 1: LegacyData->SetLocation(Index, InLocation); break;
	case 2: NewData->SetLocation(Index, InLocation); break;
	}
}

FVector FSpline::GetLocation(const int32 Index) const
{
	switch (CurrentImplementation)
	{
	default: return FVector();
	case 1: return LegacyData->GetLocation(Index);
	case 2: return NewData->GetLocation(Index);
	}
}

void FSpline::SetInTangent(const int32 Index, const FVector& InTangent)
{
	switch (CurrentImplementation)
	{
	default: break;
	case 1: LegacyData->SetInTangent(Index, InTangent); break;
	case 2: NewData->SetInTangent(Index, InTangent); break;
	}
}

FVector FSpline::GetInTangent(const int32 Index) const
{
	switch (CurrentImplementation)
	{
	default: return FVector();
	case 1: return LegacyData->GetInTangent(Index);
	case 2: return NewData->GetInTangent(Index);
	}
}

void FSpline::SetOutTangent(const int32 Index, const FVector& OutTangent)
{
	switch (CurrentImplementation)
	{
	default: break;
	case 1: LegacyData->SetOutTangent(Index, OutTangent); break;
	case 2: NewData->SetOutTangent(Index, OutTangent); break;
	}
}

FVector FSpline::GetOutTangent(const int32 Index) const
{
	switch (CurrentImplementation)
	{
	default: return FVector();
	case 1: return LegacyData->GetOutTangent(Index);
	case 2: return NewData->GetOutTangent(Index);
	}
}

void FSpline::SetRotation(int32 Index, const FQuat& InRotation)
{
	switch (CurrentImplementation)
	{
	default: break;
	case 1: LegacyData->SetRotation(Index, InRotation); break;
	case 2: NewData->SetRotation(Index, InRotation); break;
	}
}

FQuat FSpline::GetRotation(const int32 Index) const
{
	switch (CurrentImplementation)
	{
	default: return FQuat();
	case 1: return LegacyData->GetRotation(Index);
	case 2: return NewData->GetRotation(Index);
	}
}

void FSpline::SetScale(int32 Index, const FVector& InScale)
{
	switch (CurrentImplementation)
	{
	default: break;
	case 1: LegacyData->SetScale(Index, InScale); break;
	case 2: NewData->SetScale(Index, InScale); break;
	}
}

FVector FSpline::GetScale(const int32 Index) const
{
	switch (CurrentImplementation)
	{
	default: return FVector(1.0);
	case 1: return LegacyData->GetScale(Index);
	case 2: return NewData->GetScale(Index);
	}
}

void FSpline::SetSplinePointType(int32 Index, EInterpCurveMode Type)
{
	switch (CurrentImplementation)
	{
	default: break;
	case 1: LegacyData->SetSplinePointType(Index, Type); break;
	case 2: NewData->SetSplinePointType(Index, Type); break;
	}
}

EInterpCurveMode FSpline::GetSplinePointType(int32 Index) const
{
	switch (CurrentImplementation)
	{
	default: return CIM_Unknown;
	case 1: return LegacyData->GetSplinePointType(Index);
	case 2: return NewData->GetSplinePointType(Index);
	}
}

void FSpline::SetParameterAtIndex(int32 Index, float Parameter)
{
	switch (CurrentImplementation)
	{
	default: break;
	case 1: LegacyData->SetParameterAtIndex(Index, Parameter); break;
	case 2: NewData->SetParameterAtIndex(Index, Parameter); break;
	}
}

float FSpline::GetParameterAtIndex(int32 Index) const
{
	switch (CurrentImplementation)
	{
	default: return 0.f;
	case 1: return LegacyData->GetParameterAtIndex(Index);
	case 2: return NewData->GetParameterAtIndex(Index);
	}
}

float FSpline::GetParameterAtDistance(float Distance) const
{
	switch (CurrentImplementation)
	{
	default: return 0.f;
	case 1: return LegacyData->GetParameterAtDistance(Distance);
	case 2: return NewData->GetParameterAtDistance(Distance);
	}
}

float FSpline::GetDistanceAtParameter(float Parameter) const
{
	switch (CurrentImplementation)
	{
	default: return 0.f;
	case 1: return LegacyData->GetDistanceAtParameter(Parameter);
	case 2: return NewData->GetDistanceAtParameter(Parameter);
	}
}

int32 FSpline::GetIndexAtParameter(float Parameter) const
{
	switch (CurrentImplementation)
	{
	default: return INDEX_NONE;
	case 1: return LegacyData->GetIndexAtParameter(Parameter);
	case 2: return NewData->GetIndexAtParameter(Parameter);
	}
}

FQuat FSpline::GetOrientation(int32 Index) const
{
	return GetOrientation(GetParameterAtIndex(Index));
}

void FSpline::SetOrientation(int32 Index, const FQuat& InOrientation)
{
	if (Index < 0 || Index >= GetNumControlPoints())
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

FVector FSpline::Evaluate(float Param) const
{
	switch (CurrentImplementation)
	{
	default: return FVector();
	case 1: return LegacyData->Evaluate(Param);
	case 2: return NewData->EvaluatePosition(Param);
	}
}

FVector FSpline::EvaluateDerivative(float Param) const
{
	if (UE::Spline::GApproximateTangents)
	{
		// Approximate using central difference.
		
		// This computes the tangent direction using central difference and
		// assumes that tangent magnitude is linearly changing between control points.
		// While the assumption about magnitude is probably wrong, it works well.
		
		auto ClampValidParameterRange = [Min = 0.f, Max = GetNumControlPoints() - 1](float Param)
			{ return FMath::Clamp(Param, Min, Max); };

		constexpr float H = UE_KINDA_SMALL_NUMBER;
		const float ParamLow = ClampValidParameterRange(Param - H);
		const float ParamHigh = ClampValidParameterRange(Param + H);
		const FVector Tangent = ((Evaluate(ParamHigh) - Evaluate(ParamLow)) / (ParamHigh - ParamLow)).GetSafeNormal();

		const int32 Index1 = FMath::Clamp((int32)Param, 0, GetNumControlPoints() - 1);
		const int32 Index2 = FMath::Clamp((int32)(Param+1), 0, GetNumControlPoints() - 1);
		const float Mag1 = GetInTangent(Index1).Length();
		const float Mag2 = GetInTangent(Index2).Length();
		const float Mag = FMath::Lerp(Mag1, Mag2, FMath::Frac(Param));

		return Tangent * Mag;
	}
	else
	{
		switch (CurrentImplementation)
		{
		default: return FVector();
		case 1: return LegacyData->EvaluateDerivative(Param);
		case 2: return NewData->EvaluateDerivative(Param);
		}
	}
}

FQuat FSpline::EvaluateRotation(float Param) const
{
	switch (CurrentImplementation)
	{
	default: return FQuat();
	case 1: return LegacyData->EvaluateRotation(Param);
	case 2: return NewData->EvaluateRotation(Param);
	}
}

FVector FSpline::EvaluateScale(float Param) const
{
	switch (CurrentImplementation)
	{
	default: return FVector();
	case 1: return LegacyData->EvaluateScale(Param);
	case 2: return NewData->EvaluateScale(Param);
	}	
}

FQuat FSpline::GetOrientation(float Param) const
{
	FQuat Rotation = EvaluateRotation(Param);
	Rotation.Normalize();

	FVector Direction = EvaluateDerivative(Param);
	Direction = Direction.GetSafeNormal();

	const FVector UpVector = Rotation.RotateVector(FVector::UpVector);
	
	return FRotationMatrix::MakeFromXZ(Direction, UpVector).ToQuat();
}

bool FSpline::HasAttributeChannel(FName AttributeName) const
{
	if (NewData && SupportsAttributes())
	{
		return NewData->HasAttributeChannel(AttributeName);
	}

	return false;
}

bool FSpline::RemoveAttributeChannel(FName AttributeName) const
{
	if (NewData && SupportsAttributes())
	{
		return NewData->RemoveAttributeChannel(AttributeName);
	}

	return false;
}

TArray<FName> FSpline::GetFloatPropertyChannels() const
{
	TArray<FName> ChannelNames;
	if (NewData && SupportsAttributes())
	{
		ChannelNames = NewData->GetAttributeChannelNamesByValueType<float>();
	}
	return ChannelNames;
}

TArray<FName> FSpline::GetVectorPropertyChannels() const
{
	TArray<FName> ChannelNames;
	if (NewData && SupportsAttributes())
	{
		ChannelNames = NewData->GetAttributeChannelNamesByValueType<FVector>();

		// Don't report these internal attribute channels to the caller
		ChannelNames.Remove(NewData->ScaleAttrName);
	}
	return ChannelNames;
}

template <typename AttrType>
float FSpline::GetAttributeParameter(int32 Index, const FName& Name) const
{
	if (NewData && SupportsAttributes())
	{
		return NewData->GetAttributeParameter<AttrType>(Name, Index);
	}

	return 0.f;
}
template ENGINE_API float FSpline::GetAttributeParameter<float>(int32 Index, const FName& Name) const;
template ENGINE_API float FSpline::GetAttributeParameter<FVector>(int32 Index, const FName& Name) const;

template <typename AttrType>
int32 FSpline::SetAttributeParameter(int32 Index, float Parameter, const FName& Name)
{
	if (NewData && SupportsAttributes())
	{
		return NewData->SetAttributeParameter<AttrType>(Name, Index, Parameter);
	}
	
	return Index;
}
template ENGINE_API int32 FSpline::SetAttributeParameter<float>(int32 Index, float Parameter, const FName& Name);
template ENGINE_API int32 FSpline::SetAttributeParameter<FVector>(int32 Index, float Parameter, const FName& Name);

template <typename AttrType>
int32 FSpline::NumAttributeValues(FName AttributeName) const
{
	if (NewData && SupportsAttributes())
	{
		return NewData->NumAttributeValues<AttrType>(AttributeName);
	}

	return 0;
}
template ENGINE_API int32 FSpline::NumAttributeValues<float>(FName AttributeName) const;
template ENGINE_API int32 FSpline::NumAttributeValues<FVector>(FName AttributeName) const;

template<typename AttrType>
AttrType FSpline::GetAttributeValue(int32 Index, const FName& Name) const
{
	if (NewData && SupportsAttributes())
	{
		return NewData->GetAttributeValue<AttrType>(Name, Index);
	}
	
	return AttrType();
}
template ENGINE_API float FSpline::GetAttributeValue<float>(int32 Index, const FName& Name) const;
template ENGINE_API FVector FSpline::GetAttributeValue<FVector>(int32 Index, const FName& Name) const;

template<typename AttrType>
void FSpline::SetAttributeValue(int32 Index, const AttrType& Value, const FName& Name)
{
	if (NewData && SupportsAttributes())
	{
		NewData->SetAttributeValue<AttrType>(Name, Value, Index);
	}
}
template ENGINE_API void FSpline::SetAttributeValue<float>(int32 Index, const float& Value, const FName& Name);
template ENGINE_API void FSpline::SetAttributeValue<FVector>(int32 Index, const FVector& Value, const FName& Name);

template<typename AttrType>
bool FSpline::CreateAttributeChannel(FName AttributeName) const
{
	if (NewData && SupportsAttributes())
	{
		if (UE::Geometry::Spline::TTangentBezierSpline<AttrType>* NewAttrChannel = NewData->CreateAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<AttrType>>(AttributeName); NewAttrChannel != nullptr)
		{
			NewAttrChannel->SetPreInfinityMode(UE::Geometry::Spline::EOutOfBoundsHandlingMode::Constant);
			NewAttrChannel->SetPostInfinityMode(UE::Geometry::Spline::EOutOfBoundsHandlingMode::Constant);
		
			return true;
		}
	}
	
	return false;
}
template ENGINE_API bool FSpline::CreateAttributeChannel<float>(FName AttributeName) const;
template ENGINE_API bool FSpline::CreateAttributeChannel<FVector>(FName AttributeName) const;

template<typename AttrType>
int32 FSpline::AddAttributeValue(float Param, const AttrType& Value, FName AttributeName) const
{
	if (NewData && SupportsAttributes())
	{
		return NewData->AddAttributeValue(AttributeName, Value, Param);
	}
	
	return INDEX_NONE;
}
template ENGINE_API int32 FSpline::AddAttributeValue<float>(float Param, const float& Value, FName AttributeName) const;
template ENGINE_API int32 FSpline::AddAttributeValue<FVector>(float Param, const FVector& Value, FName AttributeName) const;

template <typename AttrType>
void FSpline::RemoveAttributeValue(int32 Index, FName AttributeName)
{
	if (NewData && SupportsAttributes())
	{
		NewData->RemoveAttributeValue<AttrType>(AttributeName, Index);
	}
}
template ENGINE_API void FSpline::RemoveAttributeValue<float>(int32 Index, FName AttributeName);
template ENGINE_API void FSpline::RemoveAttributeValue<FVector>(int32 Index, FName AttributeName);

template<typename AttrType>
AttrType FSpline::EvaluateAttribute(float Param, FName AttributeName) const
{
	if (NewData && SupportsAttributes())
	{
		return NewData->EvaluateAttribute<AttrType>(AttributeName, Param);
	}
	return AttrType(0);
}
template ENGINE_API float FSpline::EvaluateAttribute<float>(float Param, FName AttributeName) const;
template ENGINE_API FVector FSpline::EvaluateAttribute<FVector>(float Param, FName AttributeName) const;

float FSpline::FindNearest(const FVector& InLocation, float& OutSquaredDist) const
{
	switch (CurrentImplementation)
	{
	default: return 0.f;
	case 1: return LegacyData->FindNearest(InLocation, OutSquaredDist);
	case 2: return NewData->FindNearest(InLocation, OutSquaredDist);
	}
}

float FSpline::FindNearestOnSegment(const FVector& InLocation, int32 SegmentIndex, float& OutSquaredDist) const
{
	switch (CurrentImplementation)
	{
	default: return 0.f;
	case 1: return LegacyData->FindNearestOnSegment(InLocation, SegmentIndex, OutSquaredDist);
	case 2: return NewData->FindNearestOnSegment(InLocation, SegmentIndex, OutSquaredDist);
	}
}

bool FSpline::operator==(const FSpline& Other) const
{
	if (CurrentImplementation == Other.CurrentImplementation)
	{
		if (LegacyData && Other.LegacyData)
		{
			return *LegacyData == *Other.LegacyData;
		}

		if (NewData && Other.NewData)
		{
			return *NewData == *Other.NewData;
		}
	}

	return false;
}

bool FSpline::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	
	// Data format:

	// Byte 1 - The data format, determine by CurrentImplementation at the time of last save
	// Remaining N Bytes - Spline data (or empty, if byte 0 is 0). The format is determined by byte 1.
	
	if (Ar.IsLoading())
	{
		SerializeLoad(Ar);
	}
	else
	{
		SerializeSave(Ar);
	}

	return true;
}

void FSpline::SerializeLoad(FArchive& Ar)
{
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
				LegacyData = MakeShared<FLegacySpline>();
				Ar << *LegacyData;
			}
			else if (IsNew())
			{
				FLegacySpline IntermediateData;
				Ar << IntermediateData;
				NewData = MakeShared<FNewSpline>(IntermediateData);
			}
			else if (!IsEnabled())
			{
				// Intentionally doing nothing with data
				FLegacySpline IntermediateData;
				Ar << IntermediateData;
			}
		}
		else
		{
			if (IsLegacy())
			{
				FNewSpline IntermediateData;
				Ar << IntermediateData;
				LegacyData = MakeShared<FLegacySpline>(IntermediateData);
			}
			else if (IsNew())
			{
				NewData = MakeShared<FNewSpline>();
				Ar << *NewData;
			}
			else if (!IsEnabled())
			{
				// Intentionally doing nothing with data
				FNewSpline IntermediateData;
				Ar << IntermediateData;
			}
		}
	}
}

void FSpline::SerializeSave(FArchive& Ar) const
{
	uint8 CurrentImpl = CurrentImplementation;
	Ar << CurrentImpl;
		
	if (IsLegacy())
	{
		Ar << *LegacyData;
	}
	else if (IsNew())
	{
		Ar << *NewData;
	}
}

bool FSpline::ExportTextItem(FString& ValueStr, FSpline const& DefaultValue, class UObject* Parent, int32 PortFlags, class UObject* ExportRootScope) const
{
	// serialize our spline
    TArray<uint8> SplineWriteBuffer;
    FMemoryWriter MemWriter(SplineWriteBuffer);
    SerializeSave(MemWriter);

	if (UE::Spline::GEncodeAsHex)
	{
		FString HexStr = FString::FromHexBlob(SplineWriteBuffer.GetData(), SplineWriteBuffer.Num());
		ValueStr = FString::Printf(TEXT("SplineData SplineDataLen=%d SplineData=%s\r\n"), HexStr.Len(), *HexStr);
	}
	else
	{
		FString Base64String = FBase64::Encode(SplineWriteBuffer);

		// Base64 encoding uses the '/' character, but T3D interprets '//' as some kind of
		// terminator (?). If it occurs then the string passed to ImportTextItem() will
		// come back as full of nullptrs. So we will swap in '-' here, and swap back to '/' in ImportTextItem()
		Base64String.ReplaceCharInline('/', '-');

		ValueStr = FString::Printf(TEXT("SplineData SplineDataLen=%d SplineData=%s\r\n"), Base64String.Len(), *Base64String);
	}
	
	return true;
}

bool FSpline::ImportTextItem(const TCHAR*& SourceText, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
	if (FParse::Command(&SourceText, TEXT("SplineData")))	
	{
		static const TCHAR SplineDataLenToken[] = TEXT("SplineDataLen=");
		const TCHAR* FoundSplineDataLenStart = FCString::Strifind(SourceText, SplineDataLenToken);
		if (FoundSplineDataLenStart)
		{
			SourceText = FoundSplineDataLenStart + FCString::Strlen(SplineDataLenToken);
			int32 SplineDataLen = FCString::Atoi(SourceText);

			static const TCHAR SplineDataToken[] = TEXT("SplineData=");
			const TCHAR* FoundSplineDataStart = FCString::Strifind(SourceText, SplineDataToken);
			if (FoundSplineDataStart)
			{
				SourceText = FoundSplineDataStart + FCString::Strlen(SplineDataToken);
				FString SplineData = FString::ConstructFromPtrSize(SourceText, SplineDataLen);

				// fix-up the hack applied to the Base64-encoded string in ExportTextItem()
				SplineData.ReplaceCharInline('-', '/');

				TArray<uint8> SplineReadBuffer;
				bool bDecoded;
				
				if (UE::Spline::GEncodeAsHex)
				{
					SplineReadBuffer.SetNum(SplineDataLen);
					bDecoded = FString::ToHexBlob(SplineData, SplineReadBuffer.GetData(), SplineDataLen);
				}
				else
				{
					bDecoded = FBase64::Decode(SplineData, SplineReadBuffer);
				}

				if (bDecoded)
				{
					FMemoryReader MemReader(SplineReadBuffer);
					SerializeLoad(MemReader);
				}
			}
		}


	}
	
	return true;
}

const FInterpCurveVector& FSpline::GetSplinePointsPosition() const
{
	switch (CurrentImplementation)
	{
	default:
		return PositionCurve;
	case 1:
		return LegacyData->GetSplinePointsPosition();
	case 2:
		NewData->RebuildLegacyCurves();
		return NewData->GetSplinePointsPosition();
	}
}

const FInterpCurveQuat& FSpline::GetSplinePointsRotation() const
{
	switch (CurrentImplementation)
	{
	default:
		return RotationCurve;
	case 1:
		return LegacyData->GetSplinePointsRotation();
	case 2:
		NewData->RebuildLegacyCurves();
		return NewData->GetSplinePointsRotation();
	}
}

const FInterpCurveVector& FSpline::GetSplinePointsScale() const
{
	switch (CurrentImplementation)
	{
	default:
		return ScaleCurve;
	case 1:
		return LegacyData->GetSplinePointsScale();
	case 2:
		NewData->RebuildLegacyCurves();
		return NewData->GetSplinePointsScale();
	}
}

float FSpline::GetSegmentLength(const int32 Index, const float Param, const FVector& Scale3D) const
{
	switch (CurrentImplementation)
	{
	default: return 0.f;
	case 1: return LegacyData->GetSegmentLength(Index, Param, Scale3D);
	case 2: return NewData->GetSegmentLength(Index, Param, Scale3D);
	}
}

float FSpline::GetSplineLength() const
{
	switch (CurrentImplementation)
	{
	default: return 0.f;	// Intentionally doing nothing
	case 1: return LegacyData->GetSplineLength();
	case 2: return NewData->GetSplineLength();
	}
}

int32 FSpline::GetNumSegments() const
{
	switch (CurrentImplementation)
	{
	default: return 0;
	case 1: return LegacyData->GetSplinePointsPosition().bIsLooped ? LegacyData->GetNumControlPoints() : FMath::Max(0, LegacyData->GetNumControlPoints() - 1);
	case 2: return NewData->GetSpline().GetNumberOfSegments();
	}
}

int32 FSpline::GetNumControlPoints() const
{
	switch (CurrentImplementation)
	{
	default: return 0;
	case 1: return LegacyData->GetNumControlPoints();
	case 2: return NewData->GetSpline().GetNumPoints();
	}
}

void FSpline::Reset()
{
	switch (CurrentImplementation)
	{
	default: break;
	case 1: LegacyData->Reset(); break;
	case 2: NewData->Reset(); break;
	}
}
	
void FSpline::ResetRotation()
{
	switch (CurrentImplementation)
	{
	default: break;
	case 1: LegacyData->ResetRotation(); break;
	case 2: NewData->ResetRotation(); break;
	}
}
	
void FSpline::ResetScale()
{
	switch (CurrentImplementation)
	{
	default: break;
	case 1: LegacyData->ResetScale(); break;
	case 2: NewData->ResetScale(); break;
	}
}

void FSpline::SetClosedLoop(bool bClosed)
{
	CachedUpdateSplineParams.bClosedLoop = bClosed;
	UpdateSpline();
}

bool FSpline::IsClosedLoop() const
{
	return CachedUpdateSplineParams.bClosedLoop;
}

void FSpline::UpdateSpline(const FUpdateSplineParams& InParams)
{
	switch (CurrentImplementation)
    {
    default: break;
    case 1: LegacyData->UpdateSpline(InParams); break;
    case 2: NewData->UpdateSpline(InParams); break;
    }

	CachedUpdateSplineParams = InParams;
	++Version;
}

void FSpline::UpdateSpline()
{
	UpdateSpline(CachedUpdateSplineParams);
}

TSharedPtr<UE::Geometry::Spline::TSplineInterface<FVector>> FSpline::GetSplineInterface() const
{
	if (IsNew())
	{
		return StaticCastSharedPtr<UE::Geometry::Spline::TSplineInterface<FVector>>(NewData);
	}

	return nullptr;
}

bool FSpline::IsEnabledStatic()
{
	return UE::Spline::GImplementation != 0;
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
		NewData.Reset();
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
			NewData = MakeShared<FNewSpline>();
		}
	}
	else if (CurrentImplementation == 1)					// 1->2
	{
		NewData = MakeShared<FNewSpline>(*LegacyData);
		LegacyData.Reset();
	}
	else if (CurrentImplementation == 2)					// 2->1
	{
		LegacyData = MakeShared<FLegacySpline>(*NewData);
		NewData.Reset();
	}

	CurrentImplementation = GImplementation;
}
#endif



/** FNewSpline Implementation */

FNewSpline::FNewSpline()
{
	// This is a hack. We just need to make sure that this spline type registers itself with the spline registry.
	// This should be removed in the future once we can register this spline type automatically without instantiation.
	UE::Geometry::Spline::TTangentBezierSpline<float> AutoRegister;
	
	CreateAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
	CreateAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);
	
	ValidateRotScale();
}

FNewSpline::FNewSpline(const FNewSpline& Other)
{
    *this = Other;

	ValidateRotScale();
}

FNewSpline::FNewSpline(const FLegacySpline& Other)
{
	CreateAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
	CreateAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);
	
	TArray<FTangentBezierControlPoint> Points;
	TArray<UE::Geometry::Spline::FKnot> KnotVector;
	
    for (int32 Idx = 0; Idx < Other.GetNumControlPoints(); Idx++)
    {
	    FTangentBezierControlPoint& Point = Points.AddDefaulted_GetRef();

    	Point.Position = Other.GetLocation(Idx);
    	Point.TangentIn = Other.GetInTangent(Idx);
    	Point.TangentOut = Other.GetOutTangent(Idx);
    	Point.TangentMode = ConvertInterpCurveModeToTangentMode(Other.GetSplinePointType(Idx));
    	
    	const uint32 KnotMultiplicity = Idx == 0 || Idx == Other.GetNumControlPoints() - 1 ? 4 : 3;
        KnotVector.Emplace(Other.GetParameterAtIndex(Idx), KnotMultiplicity);
    }

	// initialize spline
	GetSpline().SetControlPoints(Points);
	GetSpline().SetKnotVector(KnotVector);
	
	ResetRotation();
	ResetScale();
	
	// setup rotation/scale attributes
	for (int32 Idx = 0; Idx < GetSpline().GetNumPoints(); Idx++)
	{    		
		SetAttributeValue<FQuat>(RotationAttrName, Other.GetRotation(Idx), Idx);
		SetAttributeValue<FVector>(ScaleAttrName, Other.GetScale(Idx), Idx);
	}
	
	ValidateRotScale();

	FSpline::FUpdateSplineParams UpdateParams;
	UpdateParams.bClosedLoop = Other.GetSplinePointsPosition().bIsLooped;
	UpdateParams.LoopPosition = Other.GetSplinePointsPosition().Points.Num() > 0
		? Other.GetSplinePointsPosition().Points.Last().InVal + Other.GetSplinePointsPosition().LoopKeyOffset
		: 0.f;
	
    UpdateSpline(UpdateParams);
}

FNewSpline::FNewSpline(const FSplineCurves& Other)
{
	CreateAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
	CreateAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);
	
	TArray<FTangentBezierControlPoint> Points;
	TArray<UE::Geometry::Spline::FKnot> KnotVector;
	
    for (int32 Idx = 0; Idx < Other.Position.Points.Num(); Idx++)
    {
	    const FInterpCurvePoint<FVector>& Position = Other.Position.Points[Idx];
    	
    	FTangentBezierControlPoint& Point = Points.AddDefaulted_GetRef();

    	Point.Position = Position.OutVal;
    	Point.TangentIn = Position.ArriveTangent;
    	Point.TangentOut = Position.LeaveTangent;
    	Point.TangentMode = ConvertInterpCurveModeToTangentMode(Position.InterpMode);

    	const uint32 KnotMultiplicity = Idx == 0 || Idx == Other.Position.Points.Num() - 1 ? 4 : 3;
    	KnotVector.Emplace(Position.InVal, KnotMultiplicity);
    }
	
	// initialize spline
	GetSpline().SetControlPoints(Points);
	GetSpline().SetKnotVector(KnotVector);
	
	ResetRotation();
	ResetScale();
	
    // setup rotation/scale attributes
    for (int32 Idx = 0; Idx < GetSpline().GetNumPoints(); Idx++)
    {
		if (Other.Rotation.Points.IsValidIndex(Idx))
		{
			const FQuat& Rotation = Other.Rotation.Points[Idx].OutVal;
			SetAttributeValue<FQuat>(RotationAttrName, Rotation, Idx);
		}

    	if (Other.Scale.Points.IsValidIndex(Idx))
    	{
    		const FVector& Scale = Other.Scale.Points[Idx].OutVal;
    		SetAttributeValue<FVector>(ScaleAttrName, Scale, Idx);
    	}
    }

	ValidateRotScale();
	
	FSpline::FUpdateSplineParams UpdateParams;
	UpdateParams.bClosedLoop = Other.Position.bIsLooped;
	UpdateParams.LoopPosition = Other.Position.Points.Num() > 0
		? Other.Position.Points.Last().InVal + Other.Position.LoopKeyOffset
		: 0.f;
	
    UpdateSpline(UpdateParams);
}

/** Copy assignment */
FNewSpline& FNewSpline::operator=(const FNewSpline& Other)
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

bool FNewSpline::operator!=(const FNewSpline& Other) const
{
    return !(*this == Other);
}

bool FNewSpline::Serialize(FArchive& Ar)
{
    TMultiSpline::Serialize(Ar);
    Ar << ReparamStepsPerSegment;

	// Do not serialize legacy curves, only generate if loading.
	if (Ar.IsLoading())
	{
		RebuildLegacyCurves();
	}
	
    return true;
}

float FNewSpline::GetSegmentLength(const int32 Index, const float Param, const FVector& Scale3D) const
{
	const int32 NumPoints = GetSpline().GetNumPoints();
	const int32 LastPoint = NumPoints - 1;
	const int32 LastSegment = GetNumberOfSegments() - 1;

	check(Index >= 0 && Index <= LastSegment);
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

	const float TangentScaleFactor = GetSegmentParameterRange(Index).Length();
	
	const auto& P0 = GetSpline().GetValue(Index);
	const auto& T0 = GetSpline().GetTangentOut(Index) * TangentScaleFactor;
	const auto& P1 = GetSpline().GetValue(Index == LastPoint ? 0 : Index + 1);
	const auto& T1 = GetSpline().GetTangentOut(Index == LastPoint ? 0 : Index + 1) * TangentScaleFactor;

	// Special cases for linear
	if (GetSpline().GetTangentModes()[Index] == UE::Geometry::Spline::ETangentMode::Linear)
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

float FNewSpline::GetSplineLength()
{	
	// Evaluate the ParamToLength channel at the very end of the spline
    return GetDistanceAtParameter(GetParameterSpace().Max);
}

void FNewSpline::SetClosedLoop(bool bInClosedLoop)
{
	if (!IsClosedLoop() && GetSpline().GetNumPoints() <= 1)
	{
		// Can't close splines with 1 point
		return;
	}

	bool bShouldActuallyClose = bInClosedLoop;

	// To mimic FSplineCurves properly, we need to ignore closing requests if the override loop parameter is not greater than our final point's parameter.
	if (bInClosedLoop && LoopParameter.IsSet())
	{
		if (LoopParameter.GetValue() <= GetSpline().GetParameter(GetSpline().GetNumPoints() - 1))
		{
			bShouldActuallyClose = false;
		}
	}
	
    GetSpline().SetClosedLoop(bShouldActuallyClose);

	if (bShouldActuallyClose)
	{
		// Do not subtract 1, GetNumPoints() ignores the closing point, so we add 1 back.
		const int32 ClosingPointIdx = GetSpline().GetNumPoints();
		const float LoopKeyParameter = LoopParameter.IsSet() ? LoopParameter.GetValue() : GetSpline().GetParameter(ClosingPointIdx - 1) + 1.f;
		GetSpline().SetParameter(ClosingPointIdx, LoopKeyParameter);
	}
	
	UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);
	ScaleChild->SetClosedLoop(bShouldActuallyClose);
	ScaleChild->SetKnotVector(GetSpline().GetKnotVector());
		
	UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
	RotChild->SetClosedLoop(bShouldActuallyClose);
	RotChild->SetKnotVector(GetSpline().GetKnotVector());

	MarkLegacyCurvesDirty();
	
    UpdateSpline();
}

void FNewSpline::Reset()
{
	Clear();
	GetSpline().SetTangentModes(TArray<UE::Geometry::Spline::ETangentMode>());
	PositionCurve.Reset();
	RotationCurve.Reset();
	ScaleCurve.Reset();
}

void FNewSpline::ResetRotation()
{
    ClearAttributeChannel(RotationAttrName);

    for (int32 Idx = 0; Idx < GetSpline().GetNumPoints(); Idx++)
    {    		
    	AddAttributeValue<FQuat>(RotationAttrName, FQuat::Identity, static_cast<float>(Idx));
    }

	SetAttributeChannelRange(RotationAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);
	UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotSpline = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
	RotSpline->SetKnotVector(GetSpline().GetKnotVector());
}

void FNewSpline::ResetScale()
{
    ClearAttributeChannel(ScaleAttrName);
	
    for (int32 Idx = 0; Idx < GetSpline().GetNumPoints(); Idx++)
    {    		
        AddAttributeValue<FVector>(ScaleAttrName, FVector::OneVector, static_cast<float>(Idx));
    }

	SetAttributeChannelRange(ScaleAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);
	UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleSpline = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);
	ScaleSpline->SetKnotVector(GetSpline().GetKnotVector());
}

void FNewSpline::AddPoint(const FSplinePoint& Point)
{
	auto UpperBound = [this](float Value)
	{
		int32 Count = GetSpline().GetNumPoints();
		int32 First = 0;

		while (Count > 0)
		{
			const int32 Middle = Count / 2;
			if (Value >= GetSpline().GetParameter(First + Middle))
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
	
	ValidateRotScale();
	ON_SCOPE_EXIT
	{
		SetAttributeChannelRange(ScaleAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);
		SetAttributeChannelRange(RotationAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);
		ValidateRotScale();
	};
	
	FTangentBezierControlPoint ControlPoint = ConvertToTangentBezierControlPoint(Point);
	const int32 NumPoints = GetSpline().GetNumPoints();
    
	// This index is the endpoint of the segment we are going to insert on, not the segment for insertion
	const int32 Index = UpperBound(Point.InputKey);
	
	if (NumPoints == 0 || Index >= NumPoints)
	{
		GetSpline().AppendPoint(ControlPoint);

		if (NumPoints == 0)
		{
			FirstPointParameter = Point.InputKey;
		}
		else if (NumPoints == 1)
		{
			GetSpline().SetParameter(0, FirstPointParameter.Get(0.f));
			FirstPointParameter.Reset();
		}

		GetSpline().SetParameter(NumPoints, Point.InputKey);
		
		UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);
		ScaleChild->AppendPoint(UE::Geometry::Spline::TTangentBezierSpline<FVector>::FTangentBezierControlPoint(FVector::OneVector));
		ScaleChild->SetKnotVector(GetSpline().GetKnotVector());
		
		UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
		RotChild->AppendPoint(UE::Geometry::Spline::TTangentBezierSpline<FQuat>::FTangentBezierControlPoint(FQuat::Identity));
		RotChild->SetKnotVector(GetSpline().GetKnotVector());
		
		MarkLegacyCurvesDirty();
		return;
	}
	else if (Index == 0)
    {
    	GetSpline().PrependPoint(ControlPoint);

		if (NumPoints == 1)
		{
			GetSpline().SetParameter(1, FirstPointParameter.Get(0.f));
			FirstPointParameter.Reset();
		}
		
		GetSpline().SetParameter(0, Point.InputKey);
		
    	UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);
    	ScaleChild->PrependPoint(UE::Geometry::Spline::TTangentBezierSpline<FVector>::FTangentBezierControlPoint(FVector::OneVector));
    	ScaleChild->SetKnotVector(GetSpline().GetKnotVector());
    
    	UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
    	RotChild->PrependPoint(UE::Geometry::Spline::TTangentBezierSpline<FQuat>::FTangentBezierControlPoint(FQuat::Identity));
    	RotChild->SetKnotVector(GetSpline().GetKnotVector());
    	
    	MarkLegacyCurvesDirty();
    	return;
    }
	
	// Should never be set, if it is set then we should have hit one of the above branches
	ensureAlways(!FirstPointParameter.IsSet());
	
	// here we can assume Index is a valid point and not the first point (i.e. in [1, NumPoints - 1]).
	// UpperBound yields the endpoint of the segment we should insert on, so we decrement to get the index of the segment to insert on
	const FVector SegmentStartOutTangent = GetOutTangent(Index - 1);
	const FVector SegmentEndInTangent = GetInTangent(Index);
	const float InsertOnSegmentIdx = Index - 1;
	
	// Insert at calculated segment and segment T, preserve user specified parameter.
	const float SegmentT = GetSpline().GetSegmentParameterRange(InsertOnSegmentIdx).GetT(Point.InputKey);
	const int32 InsertedIndex = GetSpline().InsertPointAtSegmentParam(InsertOnSegmentIdx, SegmentT, ControlPoint);
	GetSpline().SetParameter(InsertedIndex, Point.InputKey);
	
	if (GetSplinePointType(InsertedIndex - 1) == CIM_CurveUser)
	{
		SetOutTangent(InsertedIndex - 1, SegmentStartOutTangent);
	}
	
	if (GetSplinePointType(InsertedIndex + 1) == CIM_CurveUser)
	{
		SetInTangent(InsertedIndex + 1, SegmentEndInTangent);
	}
	
	float ScaleParam = MapParameterToChildSpace(ScaleAttrName, Point.InputKey);
	UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);
	ScaleChild->InsertPointAtGlobalParam(ScaleParam, UE::Geometry::Spline::TTangentBezierSpline<FVector>::FTangentBezierControlPoint(FVector::OneVector));
	ScaleChild->SetKnotVector(GetSpline().GetKnotVector());
	
	float RotParam = MapParameterToChildSpace(RotationAttrName, Point.InputKey);
	UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
	RotChild->InsertPointAtGlobalParam(RotParam, UE::Geometry::Spline::TTangentBezierSpline<FQuat>::FTangentBezierControlPoint(FQuat::Identity));
	RotChild->SetKnotVector(GetSpline().GetKnotVector());
	
	MarkLegacyCurvesDirty();
}

void FNewSpline::InsertPoint(const FSplinePoint& Point, int32 Index)
{
	ValidateRotScale();
	ON_SCOPE_EXIT
	{
		SetAttributeChannelRange(ScaleAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);
		SetAttributeChannelRange(RotationAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);
		ValidateRotScale();
	};
	
	FTangentBezierControlPoint ControlPoint = ConvertToTangentBezierControlPoint(Point);
	const int32 NumPoints = GetSpline().GetNumPoints();
    
	// Special case for empty spline
	if (NumPoints == 0 || Index >= NumPoints)
	{
		GetSpline().AppendPoint(ControlPoint);

		if (NumPoints == 0)
		{
			FirstPointParameter = Point.InputKey;
		}
		else if (NumPoints == 1)
		{
			GetSpline().SetParameter(0, FirstPointParameter.Get(0.f));
			FirstPointParameter.Reset();
		}

		GetSpline().SetParameter(NumPoints, Point.InputKey);
		
		UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);
		ScaleChild->AppendPoint(UE::Geometry::Spline::TTangentBezierSpline<FVector>::FTangentBezierControlPoint(FVector::OneVector));
		ScaleChild->SetKnotVector(GetSpline().GetKnotVector());
		
		UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
		RotChild->AppendPoint(UE::Geometry::Spline::TTangentBezierSpline<FQuat>::FTangentBezierControlPoint(FQuat::Identity));
		RotChild->SetKnotVector(GetSpline().GetKnotVector());
		
		MarkLegacyCurvesDirty();
		return;
	}
	else if (Index == 0)
	{
		GetSpline().PrependPoint(ControlPoint);
		
		if (NumPoints == 1)
		{
			GetSpline().SetParameter(1, FirstPointParameter.Get(0.f));
			FirstPointParameter.Reset();
		}
		
		GetSpline().SetParameter(0, Point.InputKey);
		UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);
		ScaleChild->PrependPoint(UE::Geometry::Spline::TTangentBezierSpline<FVector>::FTangentBezierControlPoint(FVector::OneVector));
		ScaleChild->SetKnotVector(GetSpline().GetKnotVector());
	
		UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
		RotChild->PrependPoint(UE::Geometry::Spline::TTangentBezierSpline<FQuat>::FTangentBezierControlPoint(FQuat::Identity));
		RotChild->SetKnotVector(GetSpline().GetKnotVector());
		
		MarkLegacyCurvesDirty();
		return;
	}
	
	// Clamp with a Min of 1 because we handle the 0 case above.
	Index = FMath::Clamp(Index, 1, GetSpline().GetNumPoints());

	const FVector SegmentStartOutTangent = GetOutTangent(Index - 1);
	const FVector SegmentEndInTangent = GetInTangent(Index);
	
	const int32 InsertedIndex = GetSpline().InsertPointAtPosition(Index, ControlPoint);
	GetSpline().SetParameter(InsertedIndex, Point.InputKey);
	
	if (GetSplinePointType(Index - 1) == CIM_CurveUser)
	{
		SetOutTangent(Index - 1, SegmentStartOutTangent);
	}
	
	if (GetSplinePointType(Index + 1) == CIM_CurveUser)
	{
		SetInTangent(Index + 1, SegmentEndInTangent);
	}
	
	float ScaleParam = MapParameterToChildSpace(ScaleAttrName, Point.InputKey);
	UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);
	ScaleChild->InsertPointAtGlobalParam(ScaleParam, UE::Geometry::Spline::TTangentBezierSpline<FVector>::FTangentBezierControlPoint(FVector::OneVector));
	ScaleChild->SetKnotVector(GetSpline().GetKnotVector());
	
	float RotParam = MapParameterToChildSpace(RotationAttrName, Point.InputKey);
	UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
	RotChild->InsertPointAtGlobalParam(RotParam, UE::Geometry::Spline::TTangentBezierSpline<FQuat>::FTangentBezierControlPoint(FQuat::Identity));
	RotChild->SetKnotVector(GetSpline().GetKnotVector());
	
	MarkLegacyCurvesDirty();
}

FSplinePoint FNewSpline::GetPoint(int32 Index) const
{
    FSplinePoint Point;
    
    if (Index < 0 || Index >= GetSpline().GetNumPoints())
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
void FNewSpline::RemovePoint(int32 Index)
{
	ValidateRotScale();
	ON_SCOPE_EXIT
	{
		SetAttributeChannelRange(ScaleAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);
		SetAttributeChannelRange(RotationAttrName, FInterval1f(0.f, 1.f), EMappingRangeSpace::Normalized);
		
		ValidateRotScale();
	};
	
	if (Index < 0 || Index >= GetSpline().GetNumPoints())
	{
		return;
	}

	if (GetSpline().GetNumPoints() == 2)
	{
		FirstPointParameter = Index == 0
			? GetSpline().GetParameter(1)
			: GetSpline().GetParameter(0);
	}
	
	GetSpline().RemovePoint(Index);

	UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);
	ScaleChild->RemovePoint(Index);
	ScaleChild->SetKnotVector(GetSpline().GetKnotVector());
	
	UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotChild = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
	RotChild->RemovePoint(Index);
	RotChild->SetKnotVector(GetSpline().GetKnotVector());
	
    MarkLegacyCurvesDirty();
}

void FNewSpline::SetLocation(int32 Index, const FVector& InLocation)
{
    if (Index < 0 || Index >= GetSpline().GetNumPoints())
    {
    	return;
    }
	
	GetSpline().ModifyPoint(Index, {InLocation, GetSpline().GetTangentIn(Index), GetSpline().GetTangentOut(Index), GetSpline().GetTangentMode(Index)});
	
	MarkReparamTableDirty();
    MarkLegacyCurvesDirty();
}

FVector FNewSpline::GetLocation(const int32 Index) const
{
	if (Index < 0 || Index >= GetSpline().GetNumPoints())
    {
    	return FVector();
    }

    return GetSpline().GetValue(Index);
}

void FNewSpline::SetInTangent(const int32 Index, const FVector& InTangent)
{
	if (Index < 0 || Index >= GetSpline().GetNumPoints())
    {
    	return;
    }

	GetSpline().SetPointTangentMode(Index, UE::Geometry::Spline::ETangentMode::User);
    GetSpline().SetTangentIn(Index, InTangent);

	MarkReparamTableDirty();
    MarkLegacyCurvesDirty();
}

FVector FNewSpline::GetInTangent(const int32 Index) const
{
	if (Index < 0 || Index >= GetSpline().GetNumPoints())
    {
    	return FVector();
    }

    return GetSpline().GetTangentIn(Index);
}

void FNewSpline::SetOutTangent(const int32 Index, const FVector& OutTangent)
{
	if (Index < 0 || Index >= GetSpline().GetNumPoints())
    {
    	return;
    }
	
	GetSpline().SetPointTangentMode(Index, UE::Geometry::Spline::ETangentMode::User);
	GetSpline().SetTangentOut(Index, OutTangent);

	MarkReparamTableDirty();
    MarkLegacyCurvesDirty();
}

FVector FNewSpline::GetOutTangent(const int32 Index) const
{
	if (Index < 0 || Index >= GetSpline().GetNumPoints())
    {
    	return FVector();
    }

    return GetSpline().GetTangentOut(Index);
}

void FNewSpline::SetRotation(int32 Index, const FQuat& InRotation)
{
	if (Index < 0 || Index >= GetSpline().GetNumPoints())
    {
    	return;
    }

	ValidateRotScale();

	SetAttributeValue<FQuat>(RotationAttrName, InRotation, Index);
	
    MarkLegacyCurvesDirty();
}

FQuat FNewSpline::GetRotation(const int32 Index) const
{
	if (Index < 0 || Index >= GetSpline().GetNumPoints())
    {
    	return FQuat::Identity;
    }
	
    return GetAttributeValue<FQuat>(RotationAttrName, Index);
}

void FNewSpline::SetScale(int32 Index, const FVector& InScale)
{
	if (Index < 0 || Index >= GetSpline().GetNumPoints())
    {
    	return;
    }

	ValidateRotScale();

	SetAttributeValue<FVector>(ScaleAttrName, InScale, Index);
    
    MarkLegacyCurvesDirty();
}

FVector FNewSpline::GetScale(const int32 Index) const
{
    if (Index < 0 || Index >= GetSpline().GetNumPoints())
    {
    	return FVector::OneVector;
    }

    return GetAttributeValue<FVector>(ScaleAttrName, Index);
}

void FNewSpline::SetSplinePointType(int32 Index, EInterpCurveMode Type)
{
    if (Index < 0 || Index >= GetSpline().GetNumPoints())
    {
    	return;
    }
	
	GetSpline().SetPointTangentMode(Index, ConvertInterpCurveModeToTangentMode(Type));

	MarkReparamTableDirty();
    MarkLegacyCurvesDirty();
}

EInterpCurveMode FNewSpline::GetSplinePointType(int32 Index) const
{
    if (Index < 0 || Index >= GetSpline().GetNumPoints())
    {
    	return CIM_Unknown;
    }
	UE::Geometry::Spline::ETangentMode TangentMode = GetSpline().GetTangentMode(Index);
    return ConvertTangentModeToInterpCurveMode(TangentMode);
}

void FNewSpline::SetParameterAtIndex(int32 Index, float Parameter)
{
	const int32 NumPoints = GetSpline().GetNumPoints();
	
	if (Index < 0 || Index >= NumPoints)
	{
		return;
	}

	UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotSpline = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
	UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleSpline = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);
	const float NewParameter = Parameter;

	if (NumPoints == 1)
	{
		FirstPointParameter = NewParameter;
	}
	else
	{
		GetSpline().SetParameter(Index, NewParameter);
		RotSpline->SetParameter(Index, NewParameter);
		ScaleSpline->SetParameter(Index, NewParameter);
	}
}

float FNewSpline::GetParameterAtIndex(int32 Index) const
{
	const int32 NumPoints = GetSpline().GetNumPoints();
	
    if (Index < 0 || (!IsClosedLoop() && Index >= NumPoints) || (IsClosedLoop() && Index > NumPoints))
    {
    	return 0.f;
    }

	if (NumPoints == 1)
	{
		return FirstPointParameter.Get(0.f);
	}
	else
	{
		return GetSpline().GetParameter(Index);
	}
}

float FNewSpline::GetParameterAtDistance(float Distance)
{
	UpdateReparamTable();
	
	FReadScopeLock Lock(ReparamTableRWLock);
	
	return ReparamTable.Eval(Distance);
}

float FNewSpline::GetDistanceAtParameter(float Parameter)
{
	if (!GetParameterSpace().Contains(Parameter))
	{
		return 0.f;
	}
	
	UpdateReparamTable();
	
	FReadScopeLock Lock(ReparamTableRWLock);

	if (ReparamTable.Points.IsEmpty())
	{
		return 0.f;
	}
	
	if (Parameter <= ReparamTable.Points[0].OutVal)
	{
		return ReparamTable.Points[0].InVal;
	}
	
	if (Parameter >= ReparamTable.Points.Last().OutVal)
	{
		return ReparamTable.Points.Last().InVal;
	}

	const int32 NumReparamPoints = ReparamTable.Points.Num();
	int32 Low = 0;
	int32 High = NumReparamPoints - 1;

	while (High - Low > 1)
	{
		const int32 Mid = (Low + High) / 2;
		
		if (ReparamTable.Points[Mid].OutVal < Parameter)
		{
			Low = Mid;
		}
		else
		{
			High = Mid;
		}
	}
	
	const float Alpha = FInterval1f(ReparamTable.Points[Low].OutVal, ReparamTable.Points[High].OutVal).GetT(Parameter);
	return FMath::Lerp(ReparamTable.Points[Low].InVal, ReparamTable.Points[High].InVal, Alpha);
}

int32 FNewSpline::GetIndexAtParameter(float Parameter) const
{
	if (!GetParameterSpace().Contains(Parameter))
	{
		return INDEX_NONE;
	}
	
	const int32 NumSegments = GetSpline().GetNumberOfSegments();

	int32 MinIndex = 0;
	int32 MaxIndex = NumSegments;

	while (MaxIndex - MinIndex > 1)
	{
		int32 MidIndex = (MinIndex + MaxIndex) / 2;

		if (GetSpline().GetParameter(MidIndex) <= Parameter)
		{
			MinIndex = MidIndex;
		}
		else
		{
			MaxIndex = MidIndex;
		}
	}

	return MinIndex;
}

float FNewSpline::FindNearest(const FVector& InLocation, float& OutSquaredDistance) const
{
    if (UE::Spline::GFallbackFindNearest)
    {
    	return PositionCurve.FindNearest(InLocation, OutSquaredDistance);
    }
    else
    {
	    return GetSpline().FindNearest(InLocation, OutSquaredDistance);
    }
}

float FNewSpline::FindNearestOnSegment(const FVector& InLocation, int32 SegmentIndex, float& OutSquaredDistance) const
{
    if (UE::Spline::GFallbackFindNearest)
    {
        if (!PositionCurve.Points.IsValidIndex(SegmentIndex))
        {
            return 0.f;
        }
    
        return PositionCurve.FindNearestOnSegment(InLocation, SegmentIndex, OutSquaredDistance);
    }
    else
    {
	   return GetSpline().FindNearestOnSegment(InLocation, SegmentIndex, OutSquaredDistance);
    }
}

FVector FNewSpline::EvaluatePosition(float Parameter) const
{
	return Evaluate(Parameter);
}

FVector FNewSpline::EvaluateDerivative(float Parameter) const
{
    return GetSpline().GetTangent(Parameter);
}

FQuat FNewSpline::EvaluateRotation(float Parameter) const
{
    return EvaluateAttribute<FQuat>(RotationAttrName, Parameter);
}

FVector FNewSpline::EvaluateScale(float Parameter) const
{
    return EvaluateAttribute<FVector>(ScaleAttrName, Parameter);
}

void FNewSpline::UpdateSpline()
{
    GetSpline().UpdateTangents();			// updates the tangents on our version of the points
	
    MarkReparamTableDirty();
    RebuildLegacyCurves();					// updates legacy curves based on points, never evaluates internal spline.
}

void FNewSpline::UpdateSpline(const FSpline::FUpdateSplineParams& Params)
{
	// todo: use Scale param
    
	LoopParameter = Params.bLoopPositionOverride ? Params.LoopPosition : TOptional<float>();
    SetClosedLoop(Params.bClosedLoop);
	GetSpline().SetStationaryEndpoints(Params.bStationaryEndpoints);
    ReparamStepsPerSegment = Params.ReparamStepsPerSegment;

    UpdateSpline();
}

void FNewSpline::MarkReparamTableDirty()
{
	ReparamTableNextVersion.Increment();
}

void FNewSpline::UpdateReparamTable()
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

	FWriteScopeLock Lock(ReparamTableRWLock);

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
		FInterval1f SegmentParameterRange = GetSegmentParameterRange(SegmentIndex);
		
		ReparamTable.Points.Emplace(AccumulatedLength, SegmentParameterRange.Min, 0.0f, 0.0f, CIM_Linear);
		for (int32 Step = 1; Step < ReparamStepsPerSegment; ++Step)
		{
			const float SegmentT = static_cast<float>(Step) / ReparamStepsPerSegment;
			ReparamTable.Points.Emplace(GetSegmentLength(SegmentIndex, SegmentT) + AccumulatedLength, SegmentParameterRange.Interpolate(SegmentT), 0.0f, 0.0f, CIM_Linear);
		}

		AccumulatedLength += GetSegmentLength(SegmentIndex, 1.0f);
	}
	ReparamTable.Points.Emplace(AccumulatedLength, GetParameterSpace().Max, 0.0f, 0.0f, CIM_Linear);

	ReparamTableVersion = CachedNextVersion;
}

void FNewSpline::MarkLegacyCurvesDirty()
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

void FNewSpline::RebuildLegacyCurves()
{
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

	PositionCurve.ClearLoopKey();
	RotationCurve.ClearLoopKey();
	ScaleCurve.ClearLoopKey();
	
	PositionCurve.Points.Reset(GetSpline().GetNumPoints());
	RotationCurve.Points.Reset(GetSpline().GetNumPoints());
	ScaleCurve.Points.Reset(GetSpline().GetNumPoints());
	
    for (int32 i = 0; i < GetSpline().GetNumPoints(); ++i)
    {
		const float Parameter = GetSpline().GetParameter(i);
    	
    	// Additionally populate interp curves here so we don't double loop
    	PositionCurve.Points.Emplace(Parameter, GetSpline().GetValue(i), GetSpline().GetTangentIn(i), GetSpline().GetTangentOut(i), ConvertTangentModeToInterpCurveMode(GetSpline().GetTangentModes()[i]));
    	RotationCurve.AddPoint(Parameter, GetAttributeValue<FQuat>(RotationAttrName, i));
    	ScaleCurve.AddPoint(Parameter, GetAttributeValue<FVector>(ScaleAttrName, i));
    }
	
	if (IsClosedLoop())
	{
		const FInterval1f ClosingSegmentInterval = GetSpline().GetSegmentParameterRange(GetNumberOfSegments() - 1);
		PositionCurve.SetLoopKey(ClosingSegmentInterval.Max);
		RotationCurve.SetLoopKey(ClosingSegmentInterval.Max);
		ScaleCurve.SetLoopKey(ClosingSegmentInterval.Max);
	}
	
    LegacyCurvesVersion = LegacyCurvesNextVersion.GetValue();
}

FNewSpline::FTangentBezierControlPoint FNewSpline::ConvertToTangentBezierControlPoint(const FSplinePoint& Point) const
{
	FTangentBezierControlPoint NewPoint;
	NewPoint.Position = Point.Position;
	NewPoint.TangentIn = Point.ArriveTangent;
	NewPoint.TangentOut = Point.LeaveTangent;
	NewPoint.TangentMode = ConvertInterpCurveModeToTangentMode(
		ConvertSplinePointTypeToInterpCurveMode(Point.Type));
	return NewPoint;
}

void FNewSpline::UpdatePointAttributes(const FSplinePoint& Point, int32 PointIndex)
{
	if (PointIndex < 0)
	{
		return;
	}
	
	SetRotation(PointIndex, Point.Rotation.Quaternion());
	SetScale(PointIndex, Point.Scale);
        
	MarkLegacyCurvesDirty();
}

float FNewSpline::ConvertIndexToInternalParameter(int32 Index, float Fraction) const
{
	// Handle empty spline
	if (GetSpline().GetNumPoints() <= 1)
		return 0.0f;
    
	// Clamp to valid range
	Index = FMath::Clamp(Index, 0, GetSpline().GetNumPoints() - 1);
    
	// For exact index, just return parameter at that index
	if (FMath::IsNearlyZero(Fraction))
		return GetSpline().GetParameter(Index);
    
	// For fractional indices, interpolate
	int32 NextIndex = FMath::Min(Index + 1, GetSpline().GetNumPoints() - 1);
	float StartParam = GetSpline().GetParameter(Index);
	float EndParam = GetSpline().GetParameter(NextIndex);
    
	return FMath::Lerp(StartParam, EndParam, Fraction);
}

int32 FNewSpline::ConvertInternalParameterToNearestPointIndex(float Parameter) const
{
	// Handle empty spline
	if (GetSpline().GetNumPoints() <= 1)
		return 0;
    
	// Find segment containing this parameter
	for (int32 i = 0; i < GetSpline().GetNumPoints() - 1; i++)
	{
		float StartParam = GetSpline().GetParameter(i);
		float EndParam = GetSpline().GetParameter(i + 1);
        
		if (Parameter >= StartParam && Parameter <= EndParam)
		{
			// Return closer index
			float Fraction = (Parameter - StartParam) / (EndParam - StartParam);
			return (Fraction <= 0.5f) ? i : (i + 1);
		}
	}
    
	// Out of range
	return (Parameter < GetSpline().GetParameter(0)) ? 0 : (GetSpline().GetNumPoints() - 1);
}

void FNewSpline::ValidateRotScale() const
{
	if (!UE::Spline::GValidateRotScale)
	{
		return;
	}
	
	// Validate child existence
	UE::Geometry::Spline::TTangentBezierSpline<FQuat>* RotSpline = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FQuat>>(RotationAttrName);
	UE::Geometry::Spline::TTangentBezierSpline<FVector>* ScaleSpline = GetTypedAttributeChannel<UE::Geometry::Spline::TTangentBezierSpline<FVector>>(ScaleAttrName);
	ensure (RotSpline && ScaleSpline);

	if (RotSpline && ScaleSpline)
	{
		// Validate number of points
		int32 NumControlPoints = GetSpline().GetNumPoints();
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

/** FLegacySpline Implementation */

FLegacySpline::FLegacySpline(const FNewSpline& Other)
	: FLegacySpline()
{
	PositionCurve = Other.GetSplinePointsPosition();
	RotationCurve = Other.GetSplinePointsRotation();
	ScaleCurve = Other.GetSplinePointsScale();

	FSpline::FUpdateSplineParams InParams;
	InParams.bClosedLoop = PositionCurve.bIsLooped;
	UpdateSpline(InParams);

	PositionCurve.AutoSetTangents(0.f, false);
}

FLegacySpline::FLegacySpline(const FSplineCurves& InSpline)
	: FLegacySpline()
{
	PositionCurve = InSpline.Position;
	RotationCurve = InSpline.Rotation;
	ScaleCurve = InSpline.Scale;
	ReparamTable = InSpline.ReparamTable;
}

void FLegacySpline::AddPoint(const FSplinePoint& InPoint)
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

void FLegacySpline::InsertPoint(const FSplinePoint& InPoint, int32 Index)
{
	const float InKey = (Index == 0) ? 0.0f : GetParameterAtIndex(Index - 1) + 1.0f;
	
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

FSplinePoint FLegacySpline::GetPoint(const int32 Index) const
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

void FLegacySpline::RemovePoint(int32 Index)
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

void FLegacySpline::SetLocation(int32 Index, const FVector& InLocation)
{
	if (!PositionCurve.Points.IsValidIndex(Index))
	{
		return;
	}
	
	PositionCurve.Points[Index].OutVal = InLocation;
}

FVector FLegacySpline::GetLocation(const int32 Index) const
{
	return PositionCurve.Points.IsValidIndex(Index) ? PositionCurve.Points[Index].OutVal : FVector();
}

void FLegacySpline::SetInTangent(const int32 Index, const FVector& InTangent)
{
	if (!PositionCurve.Points.IsValidIndex(Index))
	{
		return;
	}
	
	PositionCurve.Points[Index].ArriveTangent = InTangent;
	PositionCurve.Points[Index].InterpMode = CIM_CurveUser;
}

FVector FLegacySpline::GetInTangent(const int32 Index) const
{
	return PositionCurve.Points.IsValidIndex(Index) ? PositionCurve.Points[Index].ArriveTangent : FVector();
}

void FLegacySpline::SetOutTangent(const int32 Index, const FVector& OutTangent)
{
	if (!PositionCurve.Points.IsValidIndex(Index))
	{
		return;
	}
	
	PositionCurve.Points[Index].LeaveTangent = OutTangent;
	PositionCurve.Points[Index].InterpMode = CIM_CurveUser;
}

FVector FLegacySpline::GetOutTangent(const int32 Index) const
{
	return PositionCurve.Points.IsValidIndex(Index) ? PositionCurve.Points[Index].LeaveTangent : FVector();
}

void FLegacySpline::SetRotation(int32 Index, const FQuat& InRotation)
{
	if (!RotationCurve.Points.IsValidIndex(Index))
	{
		return;
	}
	
	RotationCurve.Points[Index].OutVal = InRotation;
}

FQuat FLegacySpline::GetRotation(const int32 Index) const
{
	return RotationCurve.Points.IsValidIndex(Index) ? RotationCurve.Points[Index].OutVal : FQuat();
}

void FLegacySpline::SetScale(int32 Index, const FVector& InScale)
{
	if (!ScaleCurve.Points.IsValidIndex(Index))
	{
		return;
	}
	
	ScaleCurve.Points[Index].OutVal = InScale;
}

FVector FLegacySpline::GetScale(const int32 Index) const
{
	return ScaleCurve.Points.IsValidIndex(Index) ? ScaleCurve.Points[Index].OutVal : FVector();
}

void FLegacySpline::SetSplinePointType(int32 Index, EInterpCurveMode Type)
{
	if (!PositionCurve.Points.IsValidIndex(Index))
	{
		return;
	}
	
	PositionCurve.Points[Index].InterpMode = Type;
}

EInterpCurveMode FLegacySpline::GetSplinePointType(const int32 Index) const
{
	return PositionCurve.Points.IsValidIndex(Index) ? PositionCurve.Points[Index].InterpMode.GetValue() : CIM_Unknown;
}

void FLegacySpline::SetParameterAtIndex(int32 Index, float Parameter)
{
	if (PositionCurve.Points.IsValidIndex(Index))
	{
		PositionCurve.Points[Index].InVal = Parameter;
		RotationCurve.Points[Index].InVal = Parameter;
		ScaleCurve.Points[Index].InVal = Parameter;
	}
}

float FLegacySpline::GetParameterAtIndex(int32 Index) const
{
	return PositionCurve.Points.IsValidIndex(Index) ? PositionCurve.Points[Index].InVal : 0.f;
}

float FLegacySpline::GetParameterAtDistance(float Distance) const
{
	return ReparamTable.Eval(Distance);
}

float FLegacySpline::GetDistanceAtParameter(float Parameter) const
{
	// this might be duplicating what an interp curve can already do...
	
	const float ParameterMax = PositionCurve.Points.Last().InVal;
	const float Key = (Parameter / ParameterMax) * (ReparamTable.Points.Num() - 1);
	const int32 LowerKey = FMath::FloorToInt32(Key);
	ensureAlways(LowerKey >= 0 && LowerKey < ReparamTable.Points.Num());
	const int32 UpperKey = FMath::CeilToInt32(Key);
	ensureAlways(UpperKey >= 0 && UpperKey < ReparamTable.Points.Num());
	const float Alpha = FMath::Frac(Key);
	const float Distance = FMath::Lerp(ReparamTable.Points[LowerKey].InVal, ReparamTable.Points[UpperKey].InVal, Alpha);

	return Distance;
}

int32 FLegacySpline::GetIndexAtParameter(float Parameter) const
{
	return PositionCurve.GetPointIndexForInputValue(Parameter);
}

FVector FLegacySpline::Evaluate(float Param) const
{
	return PositionCurve.Eval(Param);
}

FVector FLegacySpline::EvaluateDerivative(float Param) const
{
	return PositionCurve.EvalDerivative(Param);
}

FQuat FLegacySpline::EvaluateRotation(float Param) const
{
	return RotationCurve.Eval(Param);
}

FVector FLegacySpline::EvaluateScale(float Param) const
{
	return ScaleCurve.Eval(Param);
}

float FLegacySpline::FindNearest(const FVector& InLocation, float& OutSquaredDist) const
{
	return PositionCurve.FindNearest(InLocation, OutSquaredDist);
}

float FLegacySpline::FindNearestOnSegment(const FVector& InLocation, int32 SegmentIndex, float& OutSquaredDist) const
{
	if (!PositionCurve.Points.IsValidIndex(SegmentIndex))
	{
		return 0.f;
	}
	
	return PositionCurve.FindNearestOnSegment(InLocation, SegmentIndex, OutSquaredDist);
}

bool FLegacySpline::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	Ar << PositionCurve;
	Ar << RotationCurve;
	Ar << ScaleCurve;
	Ar << ReparamTable;

	return true;
}

float FLegacySpline::GetSegmentLength(const int32 Index, const float Param, const FVector& Scale3D) const
{
	const int32 NumPoints = PositionCurve.Points.Num();
	const int32 LastPoint = NumPoints - 1;

	check(Index >= 0 && ((PositionCurve.bIsLooped && Index < NumPoints) || (!PositionCurve.bIsLooped && Index < LastPoint)));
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

float FLegacySpline::GetSplineLength() const
{
	const int32 NumPoints = ReparamTable.Points.Num();

	// This is given by the input of the last entry in the remap table
	if (NumPoints > 0)
	{
		return ReparamTable.Points.Last().InVal;
	}

	return 0.0f;
}

int32 FLegacySpline::GetNumControlPoints() const
{
	return PositionCurve.Points.Num();
}

void FLegacySpline::Reset()
{
	PositionCurve.Points.Reset();
	RotationCurve.Points.Reset();
	ScaleCurve.Points.Reset();
}

void FLegacySpline::ResetRotation()
{
	RotationCurve.Points.Reset(PositionCurve.Points.Num());

	for (int32 Count = RotationCurve.Points.Num(); Count < PositionCurve.Points.Num(); Count++)
	{
		RotationCurve.Points.Emplace(static_cast<float>(Count), FQuat::Identity, FQuat::Identity, FQuat::Identity, CIM_CurveAuto);
	}
}

void FLegacySpline::ResetScale()
{
	ScaleCurve.Points.Reset(PositionCurve.Points.Num());

	for (int32 Count = ScaleCurve.Points.Num(); Count < PositionCurve.Points.Num(); Count++)
	{
		ScaleCurve.Points.Emplace(static_cast<float>(Count), FVector(1.0f), FVector::ZeroVector, FVector::ZeroVector, CIM_CurveAuto);
	}
}

void FLegacySpline::UpdateSpline(const FSpline::FUpdateSplineParams& InParams)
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
	const int32 NumSegments = PositionCurve.bIsLooped ? NumPoints : FMath::Max(0, NumPoints - 1);

	// Start by clearing it
	ReparamTable.Points.Reset(NumSegments * InParams.ReparamStepsPerSegment + 1);
	float AccumulatedLength = 0.0f;
	for (int32 SegmentIndex = 0; SegmentIndex < NumSegments; ++SegmentIndex)
	{
		for (int32 Step = 0; Step < InParams.ReparamStepsPerSegment; ++Step)
		{
			const float Param = static_cast<float>(Step) / InParams.ReparamStepsPerSegment;
			const float SegmentLength = (Step == 0) ? 0.0f : GetSegmentLength(SegmentIndex, Param, InParams.Scale3D);

			ReparamTable.Points.Emplace(SegmentLength + AccumulatedLength, SegmentIndex + Param, 0.0f, 0.0f, CIM_Linear);
		}
		AccumulatedLength += GetSegmentLength(SegmentIndex, 1.0f, InParams.Scale3D);
	}
	ReparamTable.Points.Emplace(AccumulatedLength, static_cast<float>(NumSegments), 0.0f, 0.0f, CIM_Linear);
}
