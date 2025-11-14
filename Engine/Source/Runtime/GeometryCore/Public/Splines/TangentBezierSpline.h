// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "TangentsPolicy.h"
#include "Splines/PolyBezierSpline.h"
namespace UE
{
namespace Geometry
{
namespace Spline
{
	
template<typename VALUETYPE> struct UE_EXPERIMENTAL(5.7, "New spline APIs are experimental.") TTangentBezierControlPoint;
template<typename VALUETYPE> class UE_EXPERIMENTAL(5.7, "New spline APIs are experimental.") TTangentBezierSpline;
	
/**
 * Enum defining how tangents are computed for a spline control point.
 */
enum class UE_EXPERIMENTAL(5.7, "New spline APIs are experimental.") ETangentMode : uint8
{
	/** FInterpCurve: Copies prev tangents if prev is not curve key */
	LegacyAuto,
	
	/** FInterpCurve: Clamped version with copying behavior */
	LegacyAutoClamped,
	
	/** User-specified tangents */
	User,
	
	/** Broken tangents - in and out can be different */
	Broken,
	
	/** FInterpCurve behavior (continuity-preserving) */
	LegacyLinear,
		
	/** Constant - no interpolation between points */
	Constant,
	
	/** Automatically compute unclamped tangents based on surrounding points */
	Auto,
    
	/** Automatically compute clamped tangents based on surrounding points */
	AutoClamped,
    
	/** Linear tangents aligned with adjacent points */
	Linear,
    
	/** Unknown or invalid tangent mode */
	Unknown
};

/**
 * Structure representing a control point on a tangent-based spline curve
 */
template<typename ValueType>
struct TTangentBezierControlPoint 
{
	/** Position of the control point */
	ValueType Position;

	/** Incoming tangent vector */
	ValueType TangentIn;

	/** Outgoing tangent vector */
	ValueType TangentOut;

	/** Tangent computation mode */
	ETangentMode TangentMode;

	/** Default constructor creates a point at origin with zero tangents */
	TTangentBezierControlPoint ()
		: Position(ValueType())
		, TangentIn(ValueType())
		, TangentOut(ValueType())
		, TangentMode(ETangentMode::Auto)
	{
	}

	/** Constructor with position only - defaults to auto tangents */
	explicit TTangentBezierControlPoint (const ValueType& InPosition)
		: Position(InPosition)
		, TangentIn(ValueType())
		, TangentOut(ValueType())
		, TangentMode(ETangentMode::Auto)
	{
	}

	/** Full constructor */
	TTangentBezierControlPoint (
		const ValueType& InPosition,
		const ValueType& InTangentIn,
		const ValueType& InTangentOut,
		ETangentMode InTangentMode)
		: Position(InPosition)
		, TangentIn(InTangentIn)
		, TangentOut(InTangentOut)
		, TangentMode(InTangentMode)
	{
	}
	
	void Serialize(FArchive& Ar)
	{
		Ar << Position;
		Ar << TangentIn;
		Ar << TangentOut;
		// Serialize as uint8 for compatibility
		uint8 TangentModeValue = static_cast<uint8>(TangentMode);
		Ar << TangentModeValue;
        
		if (Ar.IsLoading())
		{
			TangentMode = static_cast<ETangentMode>(TangentModeValue);
		}
		
	}
    
	friend FArchive& operator<<(FArchive& Ar, TTangentBezierControlPoint& Point)
	{
		Point.Serialize(Ar);
		return Ar;
	}

	bool operator==(const TTangentBezierControlPoint& Other) const
	{
		return Position == Other.Position
			&& TangentIn == Other.TangentIn
			&& TangentOut == Other.TangentOut
			&& TangentMode == Other.TangentMode;
	}
};
	
/**
 * A spline that provides tangent-based control over curve shape while using 
 * piecewise Bezier curves internally for evaluation. Supports both manual
 * tangent control and automatic tangent computation.
 */
template<typename VALUETYPE>
class TTangentBezierSpline :
	public TSplineWrapper<TPolyBezierSpline<VALUETYPE>>,
	private TSelfRegisteringSpline<TTangentBezierSpline<VALUETYPE>, VALUETYPE>
{
public:
	typedef typename TSplineWrapper<TPolyBezierSpline<VALUETYPE>>::ValueType ValueType;
	
	using FTangentBezierControlPoint = TTangentBezierControlPoint<ValueType>;
	using FPolyBezierSpline = TPolyBezierSpline<ValueType>;
	using FWindow      = typename FPolyBezierSpline::FWindow;
	using FWindowStore = typename FPolyBezierSpline::FWindowStore;
	using TangentOps = Math::TTangentOps<ValueType>;
	
	// Generate compile-time type ID for TangentBezier
	DECLARE_SPLINE_TYPE_ID(
		TEXT("TangentBezier"),
		*TSplineValueTypeTraits<VALUETYPE>::Name
	);
	
	TTangentBezierSpline()
	{
		InstallFindWindowOverride();
	}
	
	virtual ~TTangentBezierSpline() override = default;
	
	/** Default constructor with at least one segment */
	TTangentBezierSpline(const ValueType& StartPoint, const ValueType& EndPoint)
		: TTangentBezierSpline()
 
	{
		Tension = 0.f;
		TangentModes = {ETangentMode::Auto, ETangentMode::Auto};
		AssignInternalSpline(FPolyBezierSpline3d::CreateLine(StartPoint, EndPoint));
	}

	/**
	 * Constructor with full control over tangents
	 */
	TTangentBezierSpline(
		const ValueType& StartPoint, 
		const ValueType& EndPoint,
		const ValueType& StartTangent,
		const ValueType& EndTangent,
		bool bAutoTangents = false)
			: TTangentBezierSpline()
	{
		Tension = 0.f;
		TangentModes = {bAutoTangents ? ETangentMode::Auto : ETangentMode::User,
						bAutoTangents ? ETangentMode::Auto : ETangentMode::User};
		AssignInternalSpline( FPolyBezierSpline3d(StartPoint,
											TangentOps::TangentOutToP1(StartPoint, StartTangent),
											TangentOps::TangentInToP2(EndPoint, EndTangent),
											EndPoint));
	}
   
    /**  Copy constructor */
    TTangentBezierSpline(const TTangentBezierSpline& Other)
	: TTangentBezierSpline()
	{
		Tension = Other.Tension;
		TangentModes = Other.TangentModes;
		AssignInternalSpline(Other.InternalSpline);
	}

    /**  Copy assignment */
    TTangentBezierSpline& operator=(const TTangentBezierSpline& Other)
    {
        if (this != &Other)
        {
            Tension = Other.Tension;
            TangentModes = Other.TangentModes;
			bStationaryEndpoint = Other.bStationaryEndpoint;
        	AssignInternalSpline(Other.InternalSpline);
        }
        return *this;
    }

	/** Move constructor */
	TTangentBezierSpline(TTangentBezierSpline&& Other) noexcept
		: TTangentBezierSpline() 
	{
		Tension = Other.Tension;
		TangentModes = MoveTemp(Other.TangentModes);
		bStationaryEndpoint = Other.bStationaryEndpoint;
		AssignInternalSpline(MoveTemp(Other.InternalSpline));
	}
	/** Move assignment */
	TTangentBezierSpline& operator=(TTangentBezierSpline&& Other) noexcept
	{
		if (this != &Other)
		{
			Tension = Other.Tension;
			TangentModes = MoveTemp(Other.TangentModes);
			bStationaryEndpoint = Other.bStationaryEndpoint;
			AssignInternalSpline(MoveTemp(Other.InternalSpline));
		}
		return *this;
	}

	virtual bool IsEqual(const ISplineInterface* OtherSpline) const override
	{
		if (OtherSpline->GetTypeId() == GetTypeId())
		{
			const TTangentBezierSpline* Other = static_cast<const TTangentBezierSpline*>(OtherSpline);
			return operator==(*Other);
		}
		
		return false;
	}

    virtual bool Serialize(FArchive& Ar) override
    {
		// Call immediate parent's Serialize (TSplineWrapper)
		if (!TSplineWrapper<TPolyBezierSpline<ValueType>>::Serialize(Ar))
		{
			return false;
		}
        
        Ar << Tension;
		// Serialize as uint8 for compatibility
		int32 NumTangentModes = TangentModes.Num();
		Ar << NumTangentModes;
        
		if (Ar.IsLoading())
		{
			TangentModes.SetNum(NumTangentModes);

			InstallFindWindowOverride();
			
			// It was once valid for a spline to have a single bezier point, but we now expect 3 for this case.
			// It is never valid to have 1 or 2 points.
			switch (InternalSpline.NumKeys())
			{
			case 1: InternalSpline.AddValue(ValueType());	// fallthrough
			case 2: InternalSpline.AddValue(ValueType());	// fallthrough
			default: break;
			}
		}
        
		for (int32 i = 0; i < NumTangentModes; ++i)
		{
			uint8 TangentModeValue = static_cast<uint8>(TangentModes[i]);
			Ar << TangentModeValue;
            
			if (Ar.IsLoading())
			{
				TangentModes[i] = static_cast<ETangentMode>(TangentModeValue);
			}
		}
		Ar << bStationaryEndpoint;
		
        return true;
    }

    friend FArchive& operator<<(FArchive& Ar, TTangentBezierSpline& Spline)
    {
        Spline.Serialize(Ar);
        return Ar;
    }

	bool operator==(const TTangentBezierSpline<ValueType>& Other) const
	{
		return	InternalSpline == Other.InternalSpline &&
				Tension == Other.Tension &&
				TangentModes == Other.TangentModes &&
				bStationaryEndpoint == Other.bStationaryEndpoint;
	}

	// Static shape generators

    /**
     * Creates a straight line between two points
     * @param StartPoint - Start point of the line
     * @param EndPoint - End point of the line
     * @return New TangentBezierSpline initialized as a line
     */
    static TTangentBezierSpline CreateLine(
        const ValueType& StartPoint, 
        const ValueType& EndPoint)
    {
		// Create empty spline - we'll manually build it
		TTangentBezierSpline Result;
        
		// Clear the default initialization
		Result.AssignInternalSpline(FPolyBezierSpline3d::CreateLine(StartPoint, EndPoint));
		
        Result.Reparameterize(EParameterizationPolicy::Uniform);
        return Result;
    }

    /**
     * Creates a circular arc with specified parameters
     * @param Center - Center point of the circle
     * @param Radius - Radius of the circle
     * @param StartAngle - Start angle in radians
     * @param EndAngle - End angle in radians
     * @param NumSegments - Number of segments to use (more segments = smoother curve)
     * @return New TangentBezierSpline initialized as an arc
     */
    static TTangentBezierSpline CreateCircleArc(
        const ValueType& Center,
        float Radius,
        float StartAngle,
        float EndAngle,
        int32 NumSegments = 4)
    {
        // Create empty spline - we'll manually build it
        TTangentBezierSpline Result;
        
        // Clear the default initialization
        Result.AssignInternalSpline(FPolyBezierSpline3d::CreateCircleArc(
            Center, Radius, StartAngle, EndAngle, NumSegments));
        
		// Set up tangent status for all points
		Result.TangentModes.Init(ETangentMode::Auto, Result.GetNumPoints());
        
        // Apply consistent parameterization - even though the internal PolyBezier already calls
        // Reparameterize, we need to do it again here to ensure consistency
        Result.Reparameterize(EParameterizationPolicy::Uniform);
        
        return Result;
    }

    /**
     * Creates a complete circle
     * @param Center - Center point of the circle
     * @param Radius - Radius of the circle
     * @param NumSegments - Number of segments to use (more segments = smoother curve)
     * @return New TangentBezierSpline initialized as a circle
     */
    static TTangentBezierSpline CreateCircle(
        const ValueType& Center,
        float Radius,
        int32 NumSegments = 4)
    {
        // Create the circle
        TTangentBezierSpline Result;
        Result.AssignInternalSpline(FPolyBezierSpline3d::CreateCircle(
            ValueType(Center), Radius, NumSegments));
        
        // Set up tangent status for all points
		Result.TangentModes.Init(ETangentMode::Auto, Result.GetNumPoints());
		
		// Apply consistent parameterization
		Result.Reparameterize(EParameterizationPolicy::Uniform);
        
        return Result;
    }

    /**
     * Creates an ellipse with specified parameters
     * @param Center - Center point of the ellipse
     * @param RadiusX - Radius along X axis
     * @param RadiusY - Radius along Y axis
     * @param NumSegments - Number of segments to use (more segments = smoother curve)
     * @return New TangentBezierSpline initialized as an ellipse
     */
    static TTangentBezierSpline CreateEllipse(
        const ValueType& Center,
        float RadiusX,
        float RadiusY,
        int32 NumSegments = 4)
    {
        // Create the ellipse
        TTangentBezierSpline Result;
        Result.AssignInternalSpline(FPolyBezierSpline3d::CreateEllipse(
            Center, RadiusX, RadiusY, NumSegments));
        
		// Set up tangent status for all points
		Result.TangentModes.Init(ETangentMode::Auto, Result.GetNumPoints());
        
        // Apply consistent parameterization
        Result.Reparameterize(EParameterizationPolicy::Uniform);
        
        return Result;
    }
	virtual TUniquePtr<ISplineInterface> Clone() const override
	{
		TUniquePtr<TTangentBezierSpline<VALUETYPE>> Clone = MakeUnique<TTangentBezierSpline<VALUETYPE>>();
    
		// Copy internal spline
		Clone->AssignInternalSpline(this->InternalSpline);
    
		// Copy tangent settings
		Clone->Tension = this->Tension;
		Clone->TangentModes = this->TangentModes;
		Clone->bStationaryEndpoint = this->bStationaryEndpoint;
    
		// Copy infinity modes
		Clone->PreInfinityMode = this->PreInfinityMode;
		Clone->PostInfinityMode = this->PostInfinityMode;
    
		return Clone;
	}

	virtual bool IsClosedLoop() const override
	{
		return InternalSpline.IsClosedLoop();
	}

	virtual void SetClosedLoop(bool bInClosedLoop) override
	{
        // Skip if state isn't changing
	    if (bInClosedLoop == InternalSpline.IsClosedLoop())
	        return;
	        
	    if (bInClosedLoop)
	    {
	        const int32 NumPoints = GetNumPoints();
	        if (NumPoints >= 2)
	        {
	            // Get first and last points
	            const ValueType FirstPos = GetValue(0);
	            const ValueType LastPos = GetValue(NumPoints - 1);
	            
	            // Compute tangents for the closure segment
	            ValueType LastOutTangent, FirstInTangent;
	            
	            if (IsAutoTangent(NumPoints - 1) && IsAutoTangent(0))
	            {
	                // Auto tangents for closure
	                ValueType ClosingTangent = (FirstPos - LastPos) * (1.0f - Tension);
	                LastOutTangent = ClosingTangent;
	                FirstInTangent = -ClosingTangent;
	            }
	            else
	            {
	                // Use existing tangents
	                LastOutTangent = GetTangentOut(NumPoints - 1);
	                FirstInTangent = GetTangentIn(0);
	            }
	            
	            // Calculate control points for the closing segment
	            ValueType P0 = LastPos;
	            ValueType P3 = FirstPos;
	        	ValueType P1 = TangentOps::TangentOutToP1(P0, LastOutTangent);
	        	ValueType P2 = TangentOps::TangentInToP2(P3, FirstInTangent);
	        	
	            // Add the closing segment to the internal spline
	            InternalSpline.AppendBezierSegment(P1, P2, P3, EParameterizationPolicy::Uniform);
	        	
	        	InternalSpline.SetClosedLoopFlag(bInClosedLoop);
	        }
	    }
	    else
	    {
	    	// For an open spline, remove the closing segment first
	    	// then update the internal flag
	    	const int32 NumSegments = GetNumberOfSegments();
	    	if (NumSegments > 0)
	    	{
	    		// Remove the last segment
	    		InternalSpline.RemoveSegment(NumSegments - 1);
	    	}
        
	    }

		// update flag on the internal spline
		InternalSpline.SetClosedLoopFlag(bInClosedLoop);
	    	
	    
	    // Ensure auto tangents are updated after changing loop state
	    UpdateTangents();
    }
    
	/**
	 * Replaces all points in the spline with the provided points.
	 * 
	 * @param Points - Array of control points to set
	 * @return True if the points were successfully set
	 */
	bool SetControlPoints(const TArray<FTangentBezierControlPoint>& Points,
		EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Uniform)
	{
	    const int32 NumPoints = Points.Num();
		
		Clear();
		
	    // Special case for less than 2 points
	    if (NumPoints < 2)
	    {
	    	if (NumPoints == 1)
	    	{
	    		// Initialize the spline with a single point
	    		int32 OutNewIndex;
	    		return InitializeFirstSegment(Points[0], OutNewIndex);
	    	}
	    	return true;
	    }
	    
	    // Convert to cubic Bezier control points for the internal spline
	    TArray<ValueType> BezierPoints;
	    
	    // For each segment (between consecutive points), we need 4 control points
	    // Reserve space based on number of segments
	    const int32 NumSegments = NumPoints - 1;
	    BezierPoints.Reserve(NumSegments * 4);
	    
	    for (int32 i = 0; i < NumSegments; ++i)
	    {
	        const FTangentBezierControlPoint& StartPoint = Points[i];
	        const FTangentBezierControlPoint& EndPoint = Points[i + 1];
	        
	        ValueType P0 = StartPoint.Position;
	        ValueType P3 = EndPoint.Position;
	    	
	    	ValueType OutTangent = StartPoint.TangentOut;
	    	ValueType InTangent = EndPoint.TangentIn;
	       	        
	        // Calculate bezier control points
	    	ValueType P1 = TangentOps::TangentOutToP1(P0, OutTangent);
	    	ValueType P2 = TangentOps::TangentInToP2(P3, InTangent);
	        
	        // Add all 4 control points for this segment
	        BezierPoints.Add(P0);
	        BezierPoints.Add(P1);
	        BezierPoints.Add(P2);
	        BezierPoints.Add(P3);
	    }
	    
	    // Set the control points in the internal spline
	    InternalSpline.SetControlPoints(BezierPoints, ParameterizationPolicy);
	    
	    // Store tangent modes for later use
	    TangentModes.Reset(NumPoints);
	    for (const FTangentBezierControlPoint& Point : Points)
	    {
	        TangentModes.Add(Point.TangentMode);
	    }
	    
	    // Update tangents to ensure proper curve continuity
	    UpdateTangents();
	    	    
	    return true;
	}

	/**
	 * Adds multiple points to the spline.
	 * 
	 * @param Points - Array of control points to add
	 * @param bAppend - If true, append to the end of spline; if false, prepend to the beginning
	 * @return True if the points were successfully added
	 */
	 bool AddControlPoints(
        const TArray<FTangentBezierControlPoint>& Points,
        bool bAppend = true)
    {
        const int32 NumPoints = Points.Num();
        
        // Need at least 2 points to add a valid segment
        if (NumPoints < 2)
        {
            UE_LOG(LogSpline, Warning, TEXT("AddControlPoints requires at least 2 points to add a valid segment. Got %d points."), NumPoints);
            return false;
        }
        
        // If the spline is currently empty (though it shouldn't be based on our design),
        // this is equivalent to SetControlPoints
        if (GetNumPoints() == 0)
        {
            return SetControlPoints(Points);
        }
        
        if (bAppend)
        {
            // For each point, use AddPoint 
            for (int32 i = 0; i < NumPoints; ++i)
            {
                // Skip the first point if it's the same as our last existing point 
                // (to avoid duplicates at connection point)
                if (i == 0)
                {
                    const int32 ExistingNumPoints = GetNumPoints();
                    const ValueType LastExistingPoint = GetValue(ExistingNumPoints - 1);
                    
                    // Check if connection points are reasonably close
                	constexpr double ConnectionTolerance = 1e-4;
                	bool bSameEndpoint;

                	if constexpr (Math::TIsQuaternionType<ValueType>::value)
                	{
                		// angular distance
                		const double dot = Math::Dot(LastExistingPoint, Points[0].Position);
						const double ang = FMath::Acos(FMath::Clamp(dot, -1.0, 1.0)); // radians
						bSameEndpoint = (ang <= ConnectionTolerance);
                	}
                	else
                	{
                		const double DistanceSquared = Math::SizeSquared(LastExistingPoint - Points[0].Position);
                		bSameEndpoint = (DistanceSquared <= ConnectionTolerance);
                	}
                    
                    if (bSameEndpoint)
                    {
                        // Points are close - the first existing point is the same as our first new point
                        // So update the last point's tangent mode if needed
                        if (Points[0].TangentMode != ETangentMode::User && Points[0].TangentMode != ETangentMode::Broken)
                        {
                            SetPointTangentMode(ExistingNumPoints - 1, Points[0].TangentMode);
                        }
                        continue; // Skip adding this point
                    }
                }
                
                // Add each point normally
                AppendPoint(Points[i]);
            }
        }
        else
        {
            // For prepending, we need to add points in reverse order
            for (int32 i = NumPoints - 1; i >= 0; --i)
            {
                // Skip the last point if it's the same as our first existing point
                if (i == NumPoints - 1)
                {
                    const ValueType FirstExistingPoint = GetValue(0);
                    
                    // Check if connection points are reasonably close
                    constexpr double ConnectionTolerance = 1e-4;
                	bool bSameEndpoint;

                	if constexpr (Math::TIsQuaternionType<ValueType>::value)
                	{
                		// angular distance
                		const double dot = Math::Dot(FirstExistingPoint, Points[i].Position);
                		const double ang = FMath::Acos(FMath::Clamp(dot, -1.0, 1.0)); // radians
                		bSameEndpoint = (ang <= ConnectionTolerance); // choose a small angular eps, e.g. ~1e-4 rad
                	}
	                else
	                {
		                const double DistanceSquared = Math::SizeSquared(FirstExistingPoint - Points[i].Position);
	                	bSameEndpoint = (DistanceSquared <= ConnectionTolerance);
	                }
                    
                    if (bSameEndpoint)
                    {
                        // Points are close - update first point's tangent mode if needed
                        if (Points[i].TangentMode != ETangentMode::User && Points[i].TangentMode != ETangentMode::Broken)
                        {
                            SetPointTangentMode(0, Points[i].TangentMode);
                        }
                        continue; // Skip adding this point
                    }
                }
                
                // Prepend each point
                PrependPoint(Points[i]);
            }
        }
        
        // Reparameterize for consistent parameter distribution
        Reparameterize();
        
        return true;
    }

	

    /**
     * Inserts a new point at the specified parameter along the spline.
     * 
     * @param Parameter - Parameter value where to insert the point (Spline Space)
	 * @param ControlPoint - Control point to insert
     * @return The index of the newly created point
     */
    int32 InsertPointAtGlobalParam(float Parameter, 
                     const FTangentBezierControlPoint& ControlPoint)
    {
		int32 SegmentIndex;
		float LocalT;
		bool bValidSegment = InternalSpline.MapGlobalParameterToLocalSegment(Parameter, SegmentIndex, LocalT);

		return InsertPointAtSegmentParam(SegmentIndex, LocalT, ControlPoint);
    }

	/**
	 * Inserts a point at a specific segment with local parameter.
	 * This splits the segment at the specified location and places the new point
	 * at the provided position, which may change the spline shape.
	 * 
	 * @param SegmentIndex Index of the segment to split
	 * @param LocalT Local parameter [0,1] within the segment
	 * @param Position Position for the new point
	 * @param ParameterizationPolicy How to distribute parameters
	 * @return The index of the newly created point
	 */
	int32 InsertPointAtSegmentParam(
		int32 SegmentIndex,
		float LocalT,
		const FTangentBezierControlPoint& ControlPoint,
		EParameterizationPolicy ParameterizationPolicy = EParameterizationPolicy::Uniform)
	{
		int32 OutNewIndex;
		// Special case: handle first two points
		if (InitializeFirstSegment(ControlPoint, OutNewIndex))
		{
			return OutNewIndex;
		}
		
		// Insert at that parameter with the exact position
		// Have the internal spline handle the insertion
		int32 InsertedPointIndex = InternalSpline.InsertPointAtSegmentParam(SegmentIndex, LocalT, ControlPoint.Position, ParameterizationPolicy);
		
		// If insertion was successful, update tangents if not auto-computed
		if (InsertedPointIndex >= 0 &&
			(ControlPoint.TangentMode == ETangentMode::User ||
			 ControlPoint.TangentMode == ETangentMode::Broken))
		{
			SetTangentIn(InsertedPointIndex, ControlPoint.TangentIn);
			SetTangentOut(InsertedPointIndex, ControlPoint.TangentOut);
		}

		TangentModes.InsertDefaulted(InsertedPointIndex);
		SetPointTangentMode(InsertedPointIndex, ControlPoint.TangentMode);
				
		// Update adjacent points if they have automatic tangents
		if (InsertedPointIndex > 0 && IsAutoTangent(InsertedPointIndex-1))
		{
			UpdatePointTangents(InsertedPointIndex-1, TangentModes[InsertedPointIndex-1]);
		}
        
		if (InsertedPointIndex+1 < GetNumPoints() && IsAutoTangent(InsertedPointIndex+1))
		{
			UpdatePointTangents(InsertedPointIndex+1, TangentModes[InsertedPointIndex+1]);
		}
		return InsertedPointIndex;
	}

    /**
     * Inserts a new point at the specified parameter along the spline.
     * 
     * @param PointIndex - Index of the new Point
	 * @param ControlPoint - Control point to insert
     * @return The index of the newly created point
     */
    int32 InsertPointAtPosition(int32 PointIndex, 
                     const FTangentBezierControlPoint& ControlPoint)
    {
	    int32 NewPointIndex;
	    if (InitializeFirstSegment(ControlPoint, NewPointIndex)) return NewPointIndex;

	    const int32 NumPoints = GetNumPoints();
		// need to convert point index to segment index while also clamping,
		// also keeping in mind that we could append or prepend a segment
		const int32 SegmentIndex = FMath::Clamp(PointIndex - 1, 0, NumPoints - 1);
		// Insert at that parameter with the exact position
        // Have the internal spline handle the insertion
        int32 InsertedPointIndex = InternalSpline.InsertPointAtPosition(SegmentIndex, ControlPoint.Position);
		
		// If insertion was successful, update tangents if not auto-computed
		if (InsertedPointIndex >= 0 &&
			(ControlPoint.TangentMode == ETangentMode::User ||
			 ControlPoint.TangentMode == ETangentMode::Broken))
		{
			SetTangentIn(InsertedPointIndex, ControlPoint.TangentIn);
			SetTangentOut(InsertedPointIndex, ControlPoint.TangentOut);
		}
		
		TangentModes.InsertDefaulted(InsertedPointIndex);
		SetPointTangentMode(InsertedPointIndex, ControlPoint.TangentMode);
		
		// Update adjacent points if they have automatic tangents
		if (InsertedPointIndex > 0 && IsAutoTangent(InsertedPointIndex-1))
		{
			UpdatePointTangents(InsertedPointIndex-1, TangentModes[InsertedPointIndex-1]);
		}
        
		if (InsertedPointIndex + 1 < GetNumPoints() && IsAutoTangent(InsertedPointIndex+1))
		{
			UpdatePointTangents(InsertedPointIndex+1, TangentModes[InsertedPointIndex+1]);
		}
        return InsertedPointIndex;
    }
    
    /**
	 * Helper method to prepend a point to the spline.
	 * 
	 * @param ControlPoint Control point structure to prepend
	 * @return Index of the new point
	 */
	void PrependPoint(const FTangentBezierControlPoint& ControlPoint)
	{
		bool bWasClosed = IsClosedLoop();
		SetClosedLoop(false);
		ON_SCOPE_EXIT
		{
			if (bWasClosed)
			{
				SetClosedLoop(true);
			}
		};
		
    	int32 OutNewIndex;

    	// Special case: handle first two points
    	if (InitializeFirstSegment(ControlPoint, OutNewIndex))
    	{
    		return;
    	}
		        
		// Calculate control points for the cubic Bezier segment
		ValueType P0 = ControlPoint.Position;
        
		// Handle tangent computation based on mode
		ValueType OutTangent;
        
		if (ControlPoint.TangentMode == ETangentMode::User || 
			ControlPoint.TangentMode == ETangentMode::Broken)
		{
			// Use the provided tangent for user-specified mode
			OutTangent = ControlPoint.TangentOut;
		}
		else
		{
			// For auto modes, use a reasonable default that will be updated later
			OutTangent = GetValue(0) - ControlPoint.Position;
		}
        
		ValueType P1, P2;
		P2 = TangentOps::TangentInToP2(GetValue(0), GetTangentIn(0));
		P1 = TangentOps::TangentOutToP1(P0, OutTangent);
		
		// Let InternalSpline handle the prepending efficiently
		InternalSpline.PrependBezierSegment(P0, P1, P2, EParameterizationPolicy::Uniform);
        
		TangentModes.InsertDefaulted(0);
		SetPointTangentMode(0, ControlPoint.TangentMode);
		
		// Update tangents for the next point if it's auto
		if (GetNumPoints() > 0 && IsAutoTangent(1))
		{
			UpdatePointTangents(1, TangentModes[1]);
		}
	}
    /** 
	 * Appends a control point to the end of the spline.
	 * @param ControlPoint Structure containing position and tangent information
     */
    void AppendPoint(const FTangentBezierControlPoint& ControlPoint)
    {
		bool bWasClosed = IsClosedLoop();
		SetClosedLoop(false);
		ON_SCOPE_EXIT
		{
			if (bWasClosed)
			{
				SetClosedLoop(true);
			}
		};
		
    	int32 NewIndex = GetNumPoints();

    	// Special case: handle first two points
    	if (InitializeFirstSegment(ControlPoint, NewIndex))
    	{
    		return;
    	}
		
    	
	    // Normal case - add segment to existing spline
        ValueType P0 = GetValue(NewIndex - 1);
	    
		        
		ValueType P3 = ControlPoint.Position;
    
		// Update the previous point's tangents if needed
		if (IsAutoTangent(NewIndex - 1))
		{
			UpdatePointTangents(NewIndex - 1, TangentModes[NewIndex - 1]);
		}
    
		// Get its outgoing tangent (may have been updated above)
		ValueType OutTangentPrev = GetTangentOut(NewIndex - 1);
    
		// Calculate control points for the new segment
		// For the incoming tangent of the new point
		ValueType P1, P2;
		ValueType InTangent = ControlPoint.TangentIn;
		P2 = TangentOps::TangentInToP2(P3, InTangent);
		P1 = TangentOps::TangentOutToP1(P0, OutTangentPrev);
    
		// Add the segment
		InternalSpline.AppendBezierSegment(P1, P2, P3, EParameterizationPolicy::Uniform);
		
		TangentModes.InsertDefaulted(NewIndex);
		SetPointTangentMode(NewIndex, ControlPoint.TangentMode);

        // If this is auto mode, update tangents for adjacent points
        if (ControlPoint.TangentMode == ETangentMode::Auto || 
            ControlPoint.TangentMode == ETangentMode::AutoClamped ||
            ControlPoint.TangentMode == ETangentMode::LegacyAuto || 
			ControlPoint.TangentMode == ETangentMode::LegacyAutoClamped)
        {
            // Update previous point's tangents again to ensure continuity
            if (IsAutoTangent(NewIndex - 1))
            {
                UpdatePointTangents(NewIndex - 1, TangentModes[NewIndex - 1]);
            }
        }
    }
	
	/**
	 * Gets the control point at the specified index
	 * @param Index Index of the point to retrieve
	 * @return Control point structure with position and tangent information
	 */
	FTangentBezierControlPoint GetControlPoint(int32 Index) const
	{
		const int32 NumPoints = GetNumPoints();
		if (Index < 0 || Index >= NumPoints)
		{
			return FTangentBezierControlPoint();
		}
    
		FTangentBezierControlPoint Result;
		Result.Position = GetValue(Index);
		Result.TangentIn = GetTangentIn(Index);
		Result.TangentOut = GetTangentOut(Index);
    
		// Get tangent mode
		if (TangentModes.IsValidIndex(Index))
		{
			Result.TangentMode = TangentModes[Index];
		}
		else
		{
			Result.TangentMode = ETangentMode::Auto;
		}
    
		return Result;
	}
	
    /**
     * Removes a point from the spline
     * @param Index - Index of the point to remove
     */
    void RemovePoint(int32 Index)
	{
		const int32 NumPoints = GetNumPoints();
		if (Index < 0 || Index >= NumPoints)
		{
			return;
		}
		// special case for handling the last point and second last point
		if (NumPoints == 1)
		{
			InternalSpline.Clear();
			TangentModes.Reset();
			return;
		}
		else if (NumPoints == 2 && !IsClosedLoop())
		{
			ValueType PadValue = Index == 0 ? InternalSpline.GetValue(2) : InternalSpline.GetValue(1);
		
			// Removing the last point and tangents
			// For CP = 0, we remove P0, P1, P2
			// For CP = 1, we remove P1, P2, P3
			InternalSpline.RemoveValue(Index+2);
			InternalSpline.RemoveValue(Index+1);
			InternalSpline.RemoveValue(Index);
			TangentModes.RemoveAt(Index);
			
			// If we remove point 0:
			// Values = < p3, p2, p2 >
			
			// Ff we remove point 1:
			// Values = < p0, p1, p1 >

			InternalSpline.AddValue(PadValue);
			InternalSpline.AddValue(PadValue);
			
			return;
		}
    
		// Remove the corresponding tangent mode
		if (TangentModes.IsValidIndex(Index))
		{
			TangentModes.RemoveAt(Index);
		}

		InternalSpline.RemovePoint(Index);
    
		// Ensure tangent modes array size matches number of points after removal
		if (TangentModes.Num() > GetNumPoints())
		{
			TangentModes.SetNum(GetNumPoints());
		}
    
		// Update tangents for adjacent points
		UpdateTangents();
		
    }

	/** 
	 * Modifies an existing point
	 * @param Index - Index of the point to modify
	 * @param ControlPoint - New control point data
	 */
	void ModifyPoint(int32 Index, const FTangentBezierControlPoint& ControlPoint)
	{
       const int32 NumPoints = GetNumPoints();
        if (Index < 0 || Index >= NumPoints)
        {
            return;
        }

        const ValueType OldPosition = GetValue(Index);
        bool bPositionChanged = (OldPosition != ControlPoint.Position);
		const bool bTangentModeChanged = (TangentModes[Index] != ControlPoint.TangentMode);

        SetPointTangentMode(Index, ControlPoint.TangentMode);

        // Update position
        if (Index == 0)
        {
            // First point
            UpdateBezierControlPoint(Index * 4, ControlPoint.Position);

        	if (IsClosedLoop())
        	{
        		UpdateBezierControlPoint((NumPoints - 1) * 4 + 3, ControlPoint.Position);
        	}
        }
        else if (Index == NumPoints - 1)
        {
            // Last point
            UpdateBezierControlPoint(Index * 4 - 1, ControlPoint.Position);
        	if (IsClosedLoop())
        	{
        		UpdateBezierControlPoint(Index * 4, ControlPoint.Position);
        	}
        }
        else
        {
            // Middle point - affects two segments
            UpdateBezierControlPoint((Index - 1) * 4 + 3, ControlPoint.Position);
            UpdateBezierControlPoint(Index * 4, ControlPoint.Position);
        }
        
        // If not auto tangents, apply the specified tangents
        if (ControlPoint.TangentMode != ETangentMode::Auto && 
            ControlPoint.TangentMode != ETangentMode::AutoClamped &&
            ControlPoint.TangentMode != ETangentMode::LegacyAuto && 
            ControlPoint.TangentMode != ETangentMode::LegacyAutoClamped && 
            ControlPoint.TangentMode != ETangentMode::Linear && 
            ControlPoint.TangentMode != ETangentMode::LegacyLinear && 
            ControlPoint.TangentMode != ETangentMode::Constant)
        {
            SetTangentIn(Index, ControlPoint.TangentIn);
            SetTangentOut(Index, ControlPoint.TangentOut);
        }
        
        // Update tangents based on tangent mode
		if (bTangentModeChanged)
		{
			UpdatePointTangents(Index, ControlPoint.TangentMode);
		}

		// Update surrounding points if position changed and they're auto tangents
		// Only update neighbors for non-quaternion splines
        if (bPositionChanged)
        {
            if (Index > 0 && IsAutoTangent(Index-1))
            {
                UpdatePointTangents(Index-1, TangentModes[Index-1]);
            }
            
            if (Index < NumPoints-1 && IsAutoTangent(Index+1))
            {
                UpdatePointTangents(Index+1, TangentModes[Index+1]);
            }
        }
    }

	void SetValue(int32 Index, const ValueType& NewValue)
	{
		FTangentBezierControlPoint NewPoint = GetControlPoint(Index);
		NewPoint.Position = NewValue;
		ModifyPoint(Index, NewPoint);
	}
	
    /** Gets position at specified parent space parameter */
    ValueType GetValue(float Parameter) const
    {
        return InternalSpline.Evaluate(Parameter);
    }
    
    /** Gets the value of the specified point */
    ValueType GetValue(int32 Index) const
    {
    	const int32 NumPoints = GetNumPoints();

    	if (NumPoints == 0 || Index < 0 || Index > GetNumPoints())
    		return ValueType();
    
    	if (NumPoints == 1)
    	{
    		// Special case when we only have one point
    		if (Index == 0)
    			return InternalSpline.GetValue(0);
    		
    		return ValueType();
    	}

    	// Regular case - convert from point index to bezier control point index
    	if (Index == 0)
    	{
    		// First point is P0 of first segment
    		return InternalSpline.GetValue(0);
    	}
    	else
    	{
    		// Other points are P3 of previous segments
    		const int32 ControlPointIndex = (Index - 1) * 4 + 3;
    		if (ControlPointIndex < InternalSpline.NumKeys())
    			return InternalSpline.GetValue(ControlPointIndex);
    	}

    	return ValueType();
    }

    /** Gets tangent at parameter in spline space */
    ValueType GetTangent(float Parameter) const
    {
        return InternalSpline.template EvaluateDerivative<1>(Parameter);
    }
    
    /** Gets incoming tangent for the specified point */
    ValueType GetTangentIn(int32 Index) const
    {
		const int32 NumPoints = GetNumPoints();

		if (NumPoints <= 1)
		{
			return ValueType();
		}
		
        if (Index == 0)
        {
            if (IsClosedLoop())
            {
            	// The point at NumPoints when the spline is closed is the point that is coincident with point 0.
                return GetTangentIn(NumPoints);
            }
            else
            {
            	// If spline is unclosed, in tangent == out tangent at first point.
				return GetTangentOut(Index);
            }
        }
		const int32 p2Idx = P2IndexForIncomingOfPoint(Index);
		if (p2Idx < 0)
			return ValueType();

		const ValueType P3 = GetValue(Index);
		const ValueType P2 = InternalSpline.GetValue(p2Idx);
		return TangentOps::P2ToTangentIn(P3, P2);
    }
    
	/** Gets outgoing tangent for the specified point */
	ValueType GetTangentOut(int32 Index) const
	{
		const int32 NumPoints = GetNumPoints();
		if (Index == NumPoints - 1 && !IsClosedLoop())
		{
			// If spline is unclosed, out tangent == in tangent at final point.
			return GetTangentIn(Index);
		}
		
		const int32 p1Idx = P1IndexForOutgoingOfPoint(Index);
		if (p1Idx < 0) return ValueType();

		const ValueType P0 = GetValue(Index);
		const ValueType P1 = InternalSpline.GetValue(p1Idx);

		return TangentOps::P1ToTangentOut(P0, P1);
	}

    /** Sets tangent in for the specified point */
    void SetTangentIn(int32 Index, const ValueType& NewTangent)
    {
		if (Index < 0 || Index >= GetNumPoints())
		{
			return;
		}
		// No incoming segment? (first point on open spline)
		const int32 P2Index = P2IndexForIncomingOfPoint(Index);
		if (P2Index < 0) return;

		ValueType P3 = GetValue(Index);
		ValueType Tin = NewTangent;
		
        ValueType P2 = TangentOps::TangentInToP2(P3, Tin);
        UpdateBezierControlPoint(P2Index, P2);
        
    }
    
    /** Sets tangent out for the specified point */
    void SetTangentOut(int32 Index, const ValueType& NewTangent)
    {
		const int32 NumPoints = GetNumPoints();
		if (Index < 0 || (Index >= NumPoints && !IsClosedLoop()))
		{
		    return;
		}

		// No outgoing segment? (last point on open spline)
		const int32 P1Index = P1IndexForOutgoingOfPoint(Index);
		if (P1Index < 0) return;

		ValueType P0 = GetValue(Index);
		ValueType Tout = NewTangent;
		
		ValueType P1 = TangentOps::TangentOutToP1(P0, Tout);
		UpdateBezierControlPoint(P1Index, P1);
      
    }

    /** Gets the number of points in the spline */
    int32 GetNumPoints() const
    {
    	const int32 NumKeys = InternalSpline.NumKeys();
    
    	switch (NumKeys)
    	{
    	case 0:
    		return 0;
    	case 1:
    		// intentional fallthrough!
    	case 2:
    		ensureAlwaysMsgf(false, TEXT("Invalid number of bezier points!"));
    	case 3:
			return 1;
    	default:
			return IsClosedLoop() ? GetNumberOfSegments() : GetNumberOfSegments() + 1;
    	}
    }
	

	virtual int32 GetNumberOfSegments() const override
	{
		return InternalSpline.GetNumberOfSegments();
	}

	virtual FInterval1f GetSegmentParameterRange(int32 SegmentIndex) const override
	{
		return InternalSpline.GetSegmentParameterRange(SegmentIndex);
	}

    /** Checks if a point's tangents are automatically computed */
    bool IsAutoTangent(int32 Index) const
    {
		return TangentModes.IsValidIndex(Index) && (TangentModes[Index] == ETangentMode::Auto ||
													TangentModes[Index] == ETangentMode::AutoClamped ||
													TangentModes[Index] == ETangentMode::LegacyAuto ||
													TangentModes[Index] == ETangentMode::LegacyAutoClamped);
    }

	/**
	  * Sets the tangent mode for a specific point
	  * @param Index - Index of the point
	  * @param Mode - New tangent mode to set
	  */
	void SetPointTangentMode(int32 Index, ETangentMode Mode)
	{
		if (Index < 0 || Index > GetNumPoints())
		{
			return;
		}
        
		TangentModes[Index] = Mode;

		// Update tangents based on new mode
        UpdatePointTangents(Index, Mode);
	}
	
	virtual void Clear() override
	{
		InternalSpline.Clear();
		TangentModes.Empty();
	}
	
	float GetParameter(int32 Index) const
	{
		const int32 ControlPointIndex = (Index == 0) ? 0 : ((Index - 1) * 4 + 3);
		return InternalSpline.GetParameter(ControlPointIndex);
	}

	int32 SetParameter(int32 Index, float NewParameter)
    {
		const int32 ControlPointIndex = (Index == 0) ? 0 : ((Index - 1) * 4 + 3);
		const int32 NewIndex = (InternalSpline.SetParameter(ControlPointIndex, NewParameter) + 1) / 4;

		// We likely need to do better in PolyBezier's SetParameter to account for user tangents, but this works for now.
		if (NewIndex != Index)
		{
			UpdateTangents();

			UE_LOG(LogSpline, Verbose, TEXT("\t"));
			UE_LOG(LogSpline, Verbose, TEXT("After Tangent Recompute:"));
			InternalSpline.Dump();
		}

		return NewIndex;
    }

	virtual FInterval1f GetParameterSpace() const override
	{
		if (GetNumPoints() == 1)
		{
			return FInterval1f(0.f, 0.f);
		}
		
		return InternalSpline.GetParameterSpace();
	}

	int32 FindSegmentIndex(float Parameter, float &OutLocalParam) const
	{
		return InternalSpline.FindSegmentIndex(Parameter, OutLocalParam);
	}

    /**
	 * Updates tangents for all control points based on their tangent modes
	 */
	void UpdateTangents()
	{
	    const int32 NumPoints = GetNumPoints();
	    if (NumPoints < 2)
	    {
	        return;
	    }
		// Update tangents for each point according to its mode
		for (int32 i = 0; i < NumPoints; ++i)
		{
			UpdatePointTangents(i, TangentModes[i]);
		}
	}

	/**
	 * Updates tangents for a specific point based on its tangent mode
	 * @param Index Index of the point to update
	 * @param Mode Tangent mode to apply
	 */
	void UpdatePointTangents(int32 Index, ETangentMode Mode)
	{
		const int32 NumPoints = GetNumPoints();
		const int32 NumSegments = GetNumberOfSegments();
		if (Index < 0 || Index >= NumPoints || Mode == ETangentMode::User || Mode == ETangentMode::Broken)
		{
			// Invalid index or user-defined mode, no action needed
			return;
		}

		if constexpr (Math::TIsQuaternionType<ValueType>::value)
		{
			if (Mode == ETangentMode::Linear || Mode == ETangentMode::LegacyLinear)
			{
				const ValueType Q = GetValue(Index).GetNormalized();
				SetTangentIn(Index,  Q);
				SetTangentOut(Index, Q);
				return; 
			}
		}

		// Get the position of the current point
		const ValueType& Current = GetValue(Index);

		// Calculate indices handling closed loops
		const int32 PrevIndex = (Index > 0) ? (Index - 1) : (IsClosedLoop() ? NumPoints - 1 : Index);
		const int32 NextIndex = (Index < NumPoints - 1) ? (Index + 1) : (IsClosedLoop() ? 0 : Index);
		const ValueType& Prev = GetValue(PrevIndex);
		const ValueType& Next = GetValue(NextIndex);

		// Get the actual parameter values for each point
		float PrevParam = GetParameter(PrevIndex);
		float CurrentParam = GetParameter(Index);
		float NextParam = GetParameter(NextIndex);
		
		// If we are closed and updating the first or last point, we need to do some special work 
		// to get virtual PrevParam or NextParam. The 'virtual' parameter is not the actual parameter 
		// of the previous or next point, but the current parameter +- the knot delta (closing segment length).
		if (IsClosedLoop())
		{
			if (Index == 0 && PrevIndex == NumPoints - 1)
			{
				// First point, prev wraps from end - subtract the closing segment length
				// The closing segment is the last segment in a closed loop
				PrevParam = CurrentParam - GetSegmentParameterRange(NumSegments - 1).Length();
			}
			else if (Index == NumPoints - 1 && NextIndex == 0)
			{
				// Last point, next wraps to start - add the closing segment length
				NextParam = CurrentParam + GetSegmentParameterRange(NumSegments - 1).Length();
			}
		}

		const float dTL = FMath::Max(UE_KINDA_SMALL_NUMBER, CurrentParam  - PrevParam); // span to the *left*
		const float dTR = FMath::Max(UE_KINDA_SMALL_NUMBER, NextParam - CurrentParam ); // span to the *right*
		
		
		// Calculate tangents based on mode
		ValueType InTangent = GetTangentIn(Index); // Keep existing if not changing
		ValueType OutTangent = GetTangentOut(Index);
		
		switch (Mode)
		{
		case ETangentMode::Auto:
		case ETangentMode::AutoClamped:
			{
				const bool bIsStationaryEndpoint = bStationaryEndpoint && 
										  (Index == 0 || Index == NumPoints - 1) && 
										  !IsClosedLoop();
        
				if (bIsStationaryEndpoint)
				{
					if constexpr (Math::TIsQuaternionType<ValueType>::value)
					{
						InTangent  = Current; // control = key rotation
						OutTangent = Current;
					}
					else
					{
						// Stationary endpoints get zero tangent
						InTangent  = ValueType(0);
						OutTangent = ValueType(0);
					}
				}
				else
				{
					const bool bWantClamping = (Mode == ETangentMode::AutoClamped);
					TangentOps::ComputeAutoTangent(
						PrevParam, Prev, CurrentParam, Current, NextParam, Next,
						Tension, bWantClamping, InTangent);
					OutTangent = InTangent;
				}
			}
			break;

		case ETangentMode::Linear:
			{
				InTangent  = Current - Prev;
				OutTangent = Next - Current;
			}
			break;
			
		case ETangentMode::LegacyLinear:
		{
			// FInterpCurve-compatible behavior
			OutTangent = Next - Current;
			InTangent = IsCurveKey(TangentModes[PrevIndex]) ? InTangent = OutTangent : (Current - Prev);
		}
			break;
		case ETangentMode::LegacyAuto:
		case ETangentMode::LegacyAutoClamped:
			{
				if (bStationaryEndpoint && (Index == 0 || Index == NumPoints - 1) && !IsClosedLoop())
				{
					// Stationary endpoints get zero tangent
					InTangent  = ValueType(0);
					OutTangent = ValueType(0);
				}
				else if (IsCurveKey(TangentModes[PrevIndex]))
				{
					// Use TTangentOps which handles clamping correctly
					const bool bWantClamping = (Mode == ETangentMode::LegacyAutoClamped);
					TangentOps::ComputeAutoTangent(
						PrevParam, Prev,
						CurrentParam, Current,
						NextParam, Next,
						Tension,
						bWantClamping,
						InTangent);
					OutTangent = InTangent;
				}
				else
				{
					// Previous is Linear or Constant - copy its tangents (legacy behavior)
					InTangent = GetTangentIn(PrevIndex);
					OutTangent = GetTangentOut(PrevIndex);
				}
			}
			break;

		case ETangentMode::Constant:
			{
				// Zero tangents for constant interpolation
				InTangent = ValueType();
				OutTangent = ValueType();
			}
			break;

		case ETangentMode::User:
			break;
			
		case ETangentMode::Unknown:
		default:
			// Default to Auto mode if unknown
			{
				ValueType Tangent;
				TangentOps::ComputeAutoTangent(
						PrevParam, Prev,
						CurrentParam, Current,
						NextParam, Next,
						Tension,
						false,
						Tangent);
				InTangent = Tangent;
				OutTangent = Tangent;
			}
			break;
		}		
		// Apply the calculated tangents
		SetTangentIn(Index, InTangent);
		SetTangentOut(Index, OutTangent);

	}

	virtual ValueType EvaluateImpl(float Parameter) const override
	{
		if (GetNumPoints() == 1)
		{
			return GetValue(0);
		}
		
		return InternalSpline.EvaluateImpl(Parameter);
	}
	
	virtual float FindNearest(const ValueType& Point, float& OutSquaredDistance) const override
	{
        // Delegate to internal spline
        return InternalSpline.FindNearest(Point, OutSquaredDistance);
    }

	void Reparameterize(EParameterizationPolicy Policy = EParameterizationPolicy::Uniform)
    {
	    InternalSpline.Reparameterize(Policy);
		
	    // Update tangents to maintain proper curve shape
	    UpdateTangents();
    }

	void SetKnotVector(const TArray<FKnot>& InKnots)
	{
		InternalSpline.SetKnotVector(InKnots);

		UpdateTangents();
	}
	
	const TArray<FKnot>& GetKnotVector() const
	{
		return InternalSpline.GetKnotVector();
	}
    
    /** Getter for internal spline */
    const FPolyBezierSpline3d& GetInternalSpline() const
    {
        return InternalSpline;
    }
	
	float GetTension() const
	{
		return Tension;
	}

	void SetTension(const float InTension)
	{
		this->Tension = InTension;
	}

	ETangentMode GetTangentMode(int32 Index) const
	{
		if (Index < 0 || Index >= GetNumPoints())
		{
			return ETangentMode::Unknown;
		}
		return TangentModes[Index];
	}

	void SetTangentModes(const TArray<ETangentMode>& InTangentModes)
	{
		TangentModes = InTangentModes;
	}
	
	const TArray<ETangentMode>& GetTangentModes() const
	{
		return TangentModes;
	}

	void SetStationaryEndpoints(bool bInStationaryEndpoints)
	{
		bStationaryEndpoint = bInStationaryEndpoints;
		UpdateTangents(); // Update tangents when this flag changes
	}

	bool IsStationaryEndpoints() const
	{
		return bStationaryEndpoint;
	}
	
	float FindNearestOnSegment(const ValueType& Point, int32 SegmentIndex, float& OutSquaredDistance) const
		{ return InternalSpline.FindNearestOnSegment(Point, SegmentIndex, OutSquaredDistance); }

protected:
	/** Updates a Bezier control point in the internal spline */
	void UpdateBezierControlPoint(int32 Index, const ValueType& NewValue)
	{
		if (Index < InternalSpline.NumKeys())
		{
			InternalSpline.SetValue(Index, NewValue);
		}
	}
private:
	void InstallFindWindowOverride()
	{
		InternalSpline.SetFindWindowOverride(&RescaleNormalizedHandlesForSegment);
	}
	
	/** ONLY adjusts P1/P2 in caller-provided scratch; generic over WindowSize */
	static void RescaleNormalizedHandlesForSegment(FWindow& Window, int32 SegmentIndex,  const FInterval1f& SegRange, FWindowStore& Scratch)
	{
		// bail if window not complete
		if (!Math::FSplineValidation::IsValidWindow<ValueType, 4>(Window))
		{
			return;
		}
		const float L = SegRange.Length();
		const ValueType& P0 = *Window[0];
		const ValueType& P1 = *Window[1];
		const ValueType& P2 = *Window[2];
		const ValueType& P3 = *Window[3];
		
		ValueType TOut = TangentOps::P1ToTangentOut(P0, P1);
		ValueType TIn  = TangentOps::P2ToTangentIn(P3, P2);
		
		// Only write adjusted P1/P2 into scratch; keep P0,P3 pointers intact
		Scratch[1] = TangentOps::TangentOutToP1(P0, TOut * L);
		Scratch[2] = TangentOps::TangentInToP2(P3, TIn * L);
		Window[1] = &Scratch[1];
		Window[2] = &Scratch[2];
	}

	static bool IsCurveKey(ETangentMode Mode)
	{
		return Mode == ETangentMode::Auto || 
			   Mode == ETangentMode::AutoClamped ||
			   Mode == ETangentMode::LegacyAuto ||
			   Mode == ETangentMode::LegacyAutoClamped ||
			   Mode == ETangentMode::User ||
			   Mode == ETangentMode::Broken;
	}

	/** Returns base Bezier index for the given segment */
	static int32 SegmentBaseIndex(int32 Segment) { return 4 * Segment; }

	/** Returns Bezier index for the outgoing P1 control of point i; -1 if none */
	int32 P1IndexForOutgoingOfPoint(int32 i) const
	{
		const int32 N = GetNumPoints();
		const int32 S = i;
		if (GetNumberOfSegments() == 0) return -1;
		if (!IsClosedLoop() && i >= N - 1) return -1; // no outgoing at last point
		const int32 base = SegmentBaseIndex(S);
		return base + 1; // P1
	}

	/** Returns Bezier index for the incoming P2 control of point i; -1 if none */
	int32 P2IndexForIncomingOfPoint(int32 i) const
	{
		const int32 N = GetNumPoints();
		if (GetNumberOfSegments() == 0) return -1;
		if (!IsClosedLoop() && i == 0) return -1; // no incoming at first point
		const int32 S = (IsClosedLoop() && i == 0) ? (GetNumberOfSegments() - 1) : (i - 1);
		const int32 base = SegmentBaseIndex(S);
		return base + 2; // P2
	}
	
	/**
	 * Helper method to add the first segment to the spline
	 * @param ControlPoint - Control point to insert
	 * @param OutPointIndex - Index of the newly created point
	 * @return true if the points were added, false otherwise
	 */
	bool InitializeFirstSegment(const FTangentBezierControlPoint& ControlPoint, int32& OutPointIndex)
    {
		const int32 NumPoints = GetNumPoints();
    
    	if (NumPoints == 0)
    	{
    		// First point - just store it directly with both tangents, these are not used until the first segment is completed
    		InternalSpline.AddValue(ControlPoint.Position);
    		InternalSpline.AddValue(TangentOps::TangentOutToP1(ControlPoint.Position, ControlPoint.TangentOut));
    		InternalSpline.AddValue(TangentOps::TangentInToP2(ControlPoint.Position, ControlPoint.TangentIn));
    		
    		// update tangent mode
            if (TangentModes.IsEmpty())
            {
	            TangentModes.Add(ControlPoint.TangentMode);
            }
    		else
    		{
    			TangentModes[0] = ControlPoint.TangentMode;
    		}
    		
    		OutPointIndex = 0;
    		return true;
    	}
    	else if (NumPoints == 1)
    	{
    		constexpr bool bAppend = true;
    		if (bAppend)
    		{
				// We have exactly one point stored - this is our second point
				// Get the first point, then clear to start building segments
				
				// Calculate control points
    			ValueType OutTangent = ControlPoint.TangentOut;
    			ValueType InTangent = ControlPoint.TangentIn;
    			
				ValueType P0 = InternalSpline.GetValue(0);
    			ValueType P1 = InternalSpline.GetValue(1);  // Already stored placeholder P1
    			ValueType P3 = ControlPoint.Position;
    			ValueType P2 = TangentOps::TangentInToP2(P3, ControlPoint.TangentIn);  // Second point's IN tangent

				// Add the first segment
				InternalSpline.SetControlPoints( {P0, P1, P2, P3}, EParameterizationPolicy::Uniform);
				
				// update tangent mode
				TangentModes.AddDefaulted();
				SetPointTangentMode(1, ControlPoint.TangentMode);
				
				OutPointIndex = 1;
				return true;
    		}
    		else
    		{
    			// todo: prepend
    		}
    	}
    	
    	return false;
    }
	void AssignInternalSpline(const FPolyBezierSpline& NewSpline)
	{
		InternalSpline = NewSpline;
		InstallFindWindowOverride();
	}
	void AssignInternalSpline(FPolyBezierSpline&& NewSpline)
	{
		InternalSpline = MoveTemp(NewSpline);
		InstallFindWindowOverride();
	}
protected:
	/* Tension parameter for auto-computed tangents [0,1] */
	float Tension = 0.0f;

	/* How tangents should be computed for each point */
	TArray<ETangentMode> TangentModes;

	bool bStationaryEndpoint = false;
	
	TStaticArray<ValueType, TPolyBezierSpline<VALUETYPE>::Base::WindowSize> IntermediateWindow;
private:
	using TSplineWrapper<TPolyBezierSpline<VALUETYPE>>::InternalSpline;
};

using FTangentBezierSpline3f = TTangentBezierSpline<FVector3f>; 
using FTangentBezierSpline3d = TTangentBezierSpline<FVector3d>; 
} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE