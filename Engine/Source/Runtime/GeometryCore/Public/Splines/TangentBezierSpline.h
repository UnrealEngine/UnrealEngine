// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Splines/PolyBezierSpline.h"
namespace UE
{
namespace Geometry
{
namespace Spline
{
	
/**
 * Enum defining how tangents are computed for a spline control point.
 */
enum class ETangentMode : uint8
{
	/** Automatically compute unclamped tangents based on surrounding points */
	Auto,
    
	/** Automatically compute clamped tangents based on surrounding points */
	AutoClamped,
    
	/** User-specified tangents */
	User,
    
	/** Broken tangents - in and out can be different */
	Broken,
    
	/** Linear tangents aligned with adjacent points */
	Linear,
    
	/** Constant - no interpolation between points */
	Constant,
    
	/** Unknown or invalid tangent mode */
	Unknown
};

/**
 * Structure representing a control point on a tangent-based spline curve
 */
struct FTangentBezierControlPoint 
{
	/** Position of the control point */
	FVector Position;

	/** Incoming tangent vector */
	FVector TangentIn;

	/** Outgoing tangent vector */
	FVector TangentOut;

	/** Tangent computation mode */
	ETangentMode TangentMode;

	/** Default constructor creates a point at origin with zero tangents */
	FTangentBezierControlPoint ()
		: Position(FVector::ZeroVector)
		, TangentIn(FVector::ZeroVector)
		, TangentOut(FVector::ZeroVector)
		, TangentMode(ETangentMode::Auto)
	{
	}

	/** Constructor with position only - defaults to auto tangents */
	explicit FTangentBezierControlPoint (const FVector& InPosition)
		: Position(InPosition)
		, TangentIn(FVector::ZeroVector)
		, TangentOut(FVector::ZeroVector)
		, TangentMode(ETangentMode::Auto)
	{
	}

	/** Full constructor */
	FTangentBezierControlPoint (
		const FVector& InPosition,
		const FVector& InTangentIn,
		const FVector& InTangentOut,
		ETangentMode InTangentMode = ETangentMode::Auto)
		: Position(InPosition)
		, TangentIn(InTangentIn)
		, TangentOut(InTangentOut)
		, TangentMode(InTangentMode)
	{
	}
};

/**
 * A spline that provides tangent-based control over curve shape while using 
 * piecewise Bezier curves internally for evaluation. Supports both manual
 * tangent control and automatic tangent computation.
 */
struct FTangentBezierSpline
{
    /** Tension parameter for auto-computed tangents [0,1] */
    float Tension;

	/** How tangents should be computed for each point */
	TArray<ETangentMode> TangentModes;
	
protected:
	/** 
	 * Protected default constructor for serialization
	 * Initializes with a minimal default segment
	 */
	FTangentBezierSpline()
		: Tension(0.0f)
		, InternalSpline(FPolyBezierSpline3d::CreateLine(FVector::ZeroVector, FVector(100,0,0)))
	{
	}
	
public:
	/** Default constructor with at least one segment */
	FTangentBezierSpline(const FVector& StartPoint, const FVector& EndPoint)
		: Tension(0.0f)
		, InternalSpline(FPolyBezierSpline3d::CreateLine(StartPoint, EndPoint))
	{
		
	}

	/**
	 * Constructor with full control over tangents
	 */
	FTangentBezierSpline(
		const FVector& StartPoint, 
		const FVector& EndPoint,
		const FVector& StartTangent,
		const FVector& EndTangent,
		bool bAutoTangents = false)
		: Tension(0.0f)
		, TangentModes({bAutoTangents ? ETangentMode::Auto : ETangentMode::User,
							bAutoTangents ? ETangentMode::Auto : ETangentMode::User})
		, InternalSpline(FPolyBezierSpline3d(StartPoint,
											StartPoint + StartTangent / 3.0f,
											EndPoint - (EndTangent / 3.0f),
											EndPoint))
	{
	}
   
    /**  Copy constructor */
    FTangentBezierSpline(const FTangentBezierSpline& Other)
	    : Tension(Other.Tension)
	    , TangentModes(Other.TangentModes)
	    , InternalSpline(Other.InternalSpline)
    {
    }

    /**  Copy assignment */
    FTangentBezierSpline& operator=(const FTangentBezierSpline& Other)
    {
        if (this != &Other)
        {
            Tension = Other.Tension;
            TangentModes = Other.TangentModes;
            InternalSpline = Other.InternalSpline;
        }
        return *this;
    }

    bool Serialize(FArchive& Ar)
    {
        Ar << Tension;
		// Serialize as uint8 for compatibility
		int32 NumTangentModes = TangentModes.Num();
		Ar << NumTangentModes;
        
		if (Ar.IsLoading())
		{
			TangentModes.SetNum(NumTangentModes);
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
        Ar << InternalSpline;
                
        return true;
    }

    friend FArchive& operator<<(FArchive& Ar, FTangentBezierSpline& Spline)
    {
        Spline.Serialize(Ar);
        return Ar;
    }

	// Static shape generators

    /**
     * Creates a straight line between two points
     * @param StartPoint - Start point of the line
     * @param EndPoint - End point of the line
     * @return New TangentBezierSpline initialized as a line
     */
    static FTangentBezierSpline CreateLine(
        const FVector& StartPoint, 
        const FVector& EndPoint)
    {
		// Create empty spline - we'll manually build it
		FTangentBezierSpline Result;
        
		// Clear the default initialization
		Result.InternalSpline = FPolyBezierSpline3d::CreateLine(StartPoint, EndPoint);
		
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
    static FTangentBezierSpline CreateCircleArc(
        const FVector& Center,
        float Radius,
        float StartAngle,
        float EndAngle,
        int32 NumSegments = 4)
    {
        // Create empty spline - we'll manually build it
        FTangentBezierSpline Result;
        
        // Clear the default initialization
        Result.InternalSpline = FPolyBezierSpline3d::CreateCircleArc(
            FVector3d(Center), Radius, StartAngle, EndAngle, NumSegments);
        
		// Set up tangent status for all points
		Result.TangentModes.Init(ETangentMode::Auto, Result.GetNumPoints());
        
        // Apply consistent parameterization - even though the internal PolyBezier already calls
        // Reparameterize, we need to do it again here to ensure consistency
        Result.Reparameterize(EParameterizationPolicy::Centripetal);
        
        return Result;
    }

    /**
     * Creates a complete circle
     * @param Center - Center point of the circle
     * @param Radius - Radius of the circle
     * @param NumSegments - Number of segments to use (more segments = smoother curve)
     * @return New TangentBezierSpline initialized as a circle
     */
    static FTangentBezierSpline CreateCircle(
        const FVector& Center,
        float Radius,
        int32 NumSegments = 4)
    {
        // Create the circle
        FTangentBezierSpline Result;
        Result.InternalSpline = FPolyBezierSpline3d::CreateCircle(
            FVector3d(Center), Radius, NumSegments);
        
        // Set up tangent status for all points
		Result.TangentModes.Init(ETangentMode::Auto, Result.GetNumPoints());
		
		// Apply consistent parameterization
		Result.Reparameterize(EParameterizationPolicy::Centripetal);
        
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
    static FTangentBezierSpline CreateEllipse(
        const FVector& Center,
        float RadiusX,
        float RadiusY,
        int32 NumSegments = 4)
    {
        // Create the ellipse
        FTangentBezierSpline Result;
        Result.InternalSpline = FPolyBezierSpline3d::CreateEllipse(
            FVector3d(Center), RadiusX, RadiusY, NumSegments);
        
		// Set up tangent status for all points
		Result.TangentModes.Init(ETangentMode::Auto, Result.GetNumPoints());
        
        // Apply consistent parameterization
        Result.Reparameterize(EParameterizationPolicy::Centripetal);
        
        return Result;
    }
    
    void SetClosedLoop(bool bInClosedLoop)
    {
        // Skip if state isn't changing
	    if (bInClosedLoop == InternalSpline.IsClosedLoop())
	        return;
	        
	    if (bInClosedLoop)
	    {
	    	// First set the flag on the internal spline
	    	InternalSpline.SetClosedLoop(bInClosedLoop);
	    	
	        const int32 NumPoints = GetNumPoints();
	        if (NumPoints >= 2)
	        {
	            // Get first and last points
	            const FVector FirstPos = GetPosition(0);
	            const FVector LastPos = GetPosition(NumPoints - 1);
	            
	            // Compute tangents for the closure segment
	            FVector LastOutTangent, FirstInTangent;
	            
	            if (IsAutoTangent(NumPoints - 1) && IsAutoTangent(0))
	            {
	                // Auto tangents for closure
	                FVector ClosingTangent = (1.0f - Tension) * (FirstPos - LastPos);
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
	            FVector P0 = LastPos;
	            FVector P3 = FirstPos;
	            FVector P1 = P0 + (LastOutTangent / 3.0f);
	            FVector P2 = P3 - (FirstInTangent / 3.0f);
	            
	            // Add the closing segment to the internal spline
	            InternalSpline.AppendBezierSegment(P1, P2, P3);
	        }
	    }
	    else
	    {
	    	// For an open spline, remove the closing segment first
	    	// then update the internal flag
	    	const int32 NumSegments = InternalSpline.GetNumSegments();
	    	if (NumSegments > 0)
	    	{
	    		// Remove the last segment
	    		InternalSpline.RemoveSegment(NumSegments - 1);
	    	}
        
	    	// Now update the flag on the internal spline
	    	InternalSpline.SetClosedLoop(bInClosedLoop);
	    }

	    
	    // Ensure auto tangents are updated after changing loop state
	    UpdateTangents();
    }
    
	/**
	 * Replaces all points in the spline with the provided points.
	 * 
	 * @param Points - Array of control points to set
	 * @return True if the points were successfully set
	 */
	bool SetControlPoints(const TArray<FTangentBezierControlPoint>& Points)
	{
	    const int32 NumPoints = Points.Num();
	    
	    // Require at least 2 points to form a valid segment
	    if (NumPoints < 2)
	    {
	        UE_LOG(LogSpline, Warning, TEXT("SetControlPoints requires at least 2 points to form a valid segment. Got %d points."), NumPoints);
	        return false;
	    }
	    
	   // Convert to cubic Bezier control points for the internal spline
	    TArray<FVector> BezierPoints;
	    
	    // Reserve space for Bezier control points (3n-2 for n points)
	    BezierPoints.Reserve(3 * NumPoints - 2);
	    
	    // Handle the first point
	    const FVector& FirstPoint = Points[0].Position;
	    FVector FirstOutTangent = Points[0].TangentOut;
	    
		// Apply auto tangent calculation if needed
		if (Points[0].TangentMode == ETangentMode::Auto || Points[0].TangentMode == ETangentMode::AutoClamped)
		{
			FirstOutTangent = (1.0f - Tension) * (Points[1].Position - FirstPoint);
		}
	    
	    // Add first point and its outgoing control point
	    BezierPoints.Add(FirstPoint);
	    BezierPoints.Add(FirstPoint + FirstOutTangent / 3.0f);
	    
	    // Handle middle points
	    for (int32 i = 1; i < NumPoints - 1; ++i)
	    {
	        const FVector& CurrentPoint = Points[i].Position;
	        
	        // Get tangents based on mode
	        FVector InTangent = Points[i].TangentIn;
	        FVector OutTangent = Points[i].TangentOut;
	        
	        if (Points[i].TangentMode == ETangentMode::Auto || Points[i].TangentMode == ETangentMode::AutoClamped)
	        {
	            // Compute a smooth tangent using surrounding points
	            FVector AutoTangent = (1.0f - Tension) * (Points[i+1].Position - Points[i-1].Position);
	            InTangent = AutoTangent;
	            OutTangent = AutoTangent;
	        }
	        else if (Points[i].TangentMode == ETangentMode::Linear)
	        {
	            // Linear tangents aligned with adjacent points
	            InTangent = CurrentPoint - Points[i-1].Position;
	            OutTangent = Points[i+1].Position - CurrentPoint;
	        }
	        else if (Points[i].TangentMode == ETangentMode::Constant)
	        {
	            // Zero tangents for constant interpolation
	            InTangent = FVector::ZeroVector;
	            OutTangent = FVector::ZeroVector;
	        }
	        
	        // Add the control points
	        BezierPoints.Add(CurrentPoint - InTangent / 3.0f);
	        BezierPoints.Add(CurrentPoint);
	        BezierPoints.Add(CurrentPoint + OutTangent / 3.0f);
	    }
	    
	    // Handle the last point
	    const FVector& LastPoint = Points.Last().Position;
	    FVector LastInTangent = Points.Last().TangentIn;
	    
	    if (Points.Last().TangentMode == ETangentMode::Auto || Points.Last().TangentMode == ETangentMode::AutoClamped)
	    {
	        LastInTangent = (1.0f - Tension) * (LastPoint - Points[NumPoints - 2].Position);
	    }
	    
	    // Add last incoming control point and the last point
	    BezierPoints.Add(LastPoint - LastInTangent / 3.0f);
	    BezierPoints.Add(LastPoint);
	    
	    // Set the control points in the internal spline
	    InternalSpline.SetControlPoints(BezierPoints, EParameterizationPolicy::Centripetal);
	    
	    // Store tangent modes for later use
	    TangentModes.Reset(NumPoints);
	    for (const FTangentBezierControlPoint& Point : Points)
	    {
	        TangentModes.Add(Point.TangentMode);
	    }
	    
	    // Update auto tangents to ensure proper shape
	    UpdateTangents();
	    
	    // Reparameterize the spline for better parameter distribution
	    Reparameterize();
	    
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
                    const FVector LastExistingPoint = GetPosition(ExistingNumPoints - 1);
                    
                    // Check if connection points are reasonably close
                    constexpr double ConnectionTolerance = 1e-4;
                    const double DistanceSquared = (LastExistingPoint - Points[0].Position).SizeSquared();
                    
                    if (DistanceSquared <= ConnectionTolerance)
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
                AddPoint(Points[i]);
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
                    const FVector FirstExistingPoint = GetPosition(0);
                    
                    // Check if connection points are reasonably close
                    constexpr double ConnectionTolerance = 1e-4;
                    const double DistanceSquared = (FirstExistingPoint - Points[i].Position).SizeSquared();
                    
                    if (DistanceSquared <= ConnectionTolerance)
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
	 * Helper method to prepend a point to the spline.
	 * 
	 * @param ControlPoint Control point structure to prepend
	 */
	void PrependPoint(const FTangentBezierControlPoint& ControlPoint)
	{
		const int32 NumPoints = GetNumPoints();
		if (NumPoints == 0)
		{
			// If spline is empty (shouldn't happen with our design), just use regular AddPoint
			AddPoint(ControlPoint);
			return;
		}
        
		// First ensure the tangent modes array is large enough for existing points
		if (TangentModes.Num() < NumPoints)
		{
			// Fill with default values (Auto) for any missing entries
			TangentModes.AddDefaulted(NumPoints - TangentModes.Num());
		}
        
		// Now insert the new tangent mode at the beginning
		TangentModes.Insert(ControlPoint.TangentMode, 0);
        
		// Calculate control points for the cubic Bezier segment
		FVector P0 = ControlPoint.Position;
        
		// Handle tangent computation based on mode
		FVector OutTangent;
        
		if (ControlPoint.TangentMode == ETangentMode::User || 
			ControlPoint.TangentMode == ETangentMode::Broken)
		{
			// Use the provided tangent for user-specified mode
			OutTangent = ControlPoint.TangentOut;
		}
		else
		{
			// For auto modes, use a reasonable default that will be updated later
			OutTangent = GetPosition(0) - ControlPoint.Position;
		}
        
		FVector P1 = P0 + (OutTangent / 3.0f);
		FVector P2 = GetPosition(0) - (GetTangentIn(0) / 3.0f);
        
		// Let InternalSpline handle the prepending efficiently
		InternalSpline.PrependBezierSegment(P0, P1, P2);
        
		// Update tangents based on tangent mode
		UpdatePointTangents(0, ControlPoint.TangentMode);
        
		// Update tangents for the next point if it's auto
		if (NumPoints > 0 && 
			(TangentModes[1] == ETangentMode::Auto || TangentModes[1] == ETangentMode::AutoClamped))
		{
			UpdatePointTangents(1, TangentModes[1]);
		}
	}
    
    /**
     * Inserts a new point at the specified parameter along the spline.
     * Uses distance-based parameterization to preserve attribute positions.
     * 
     * @param Parameter - Parameter value [0,1] where to insert the point
     * @param Position - Position for the new point
	 * @param InTangentMode - Tangent mode for the new point
     * @return The index of the newly created point
     */
    int32 InsertPoint(float Parameter, 
                     const FVector& Position,
                     ETangentMode InTangentMode = ETangentMode::Auto)
    {
               
        // Have the internal spline handle the insertion
        // This efficiently splits the Bezier segment while preserving attributes
        int32 InsertedIndex = InternalSpline.InsertPoint(Parameter, Position);
        
        // Convert from PolyBezier control point index to TangentBezier point index
        int32 NewPointIndex = (InsertedIndex + 1) / 4;
        
		// Insert tangent mode at the correct position
		if (NewPointIndex >= TangentModes.Num())
		{
			TangentModes.SetNum(NewPointIndex + 1);
		}
		else
		{
			TangentModes.Insert(InTangentMode, NewPointIndex);
		}
		TangentModes[NewPointIndex] = InTangentMode;
        
		// Update tangents to ensure proper curve continuity
		UpdatePointTangents(NewPointIndex, InTangentMode);
        
		// Update adjacent points if they have automatic tangents
		if (NewPointIndex > 0 && 
			(TangentModes[NewPointIndex-1] == ETangentMode::Auto || 
			 TangentModes[NewPointIndex-1] == ETangentMode::AutoClamped))
		{
			UpdatePointTangents(NewPointIndex-1, TangentModes[NewPointIndex-1]);
		}
        
		if (NewPointIndex+1 < GetNumPoints() && 
			(TangentModes[NewPointIndex+1] == ETangentMode::Auto || 
			 TangentModes[NewPointIndex+1] == ETangentMode::AutoClamped))
		{
			UpdatePointTangents(NewPointIndex+1, TangentModes[NewPointIndex+1]);
		}
                
        return NewPointIndex;
    }
    
    /** 
     * Adds a new point to the spline
	 * @param ControlPoint Structure containing position and tangent information
     */
    void AddPoint(const FTangentBezierControlPoint& ControlPoint)
    {
        const int32 NewIndex = GetNumPoints();
        
		// Store tangent mode
		if (TangentModes.Num() <= NewIndex)
		{
			TangentModes.AddZeroed(NewIndex - TangentModes.Num() + 1);
		}
		TangentModes[NewIndex] = ControlPoint.TangentMode;
     	    
        FVector P0 = GetPosition(NewIndex - 1);
        FVector P3 = ControlPoint.Position;
        
        // Update the previous point's tangents if needed
        if (TangentModes[NewIndex - 1] == ETangentMode::Auto || 
            TangentModes[NewIndex - 1] == ETangentMode::AutoClamped)
        {
            UpdatePointTangents(NewIndex - 1, TangentModes[NewIndex - 1]);
        }
        
        // Get its outgoing tangent (may have been updated above)
        FVector OutTangentPrev = GetTangentOut(NewIndex - 1);
        
        // Calculate control points for the new segment
        FVector P1 = P0 + (OutTangentPrev / 3.0f);
        
        // For the incoming tangent of the new point
        FVector P2;
        
        if (ControlPoint.TangentMode == ETangentMode::User || 
            ControlPoint.TangentMode == ETangentMode::Broken)
        {
            // For user-defined tangents, use the provided tangent
            P2 = P3 - (ControlPoint.TangentIn / 3.0f);
        }
        else
        {
            // For other modes, we'll set up a reasonable default
            // The UpdatePointTangents call below will update it properly
            FVector DefaultTangent = (1.0f - Tension) * (P3 - P0);
            P2 = P3 - (DefaultTangent / 3.0f);
        }
        
        // Add the segment
        InternalSpline.AppendBezierSegment(P1, P2, P3);
        
        // Now update the tangents based on the tangent mode
        UpdatePointTangents(NewIndex, ControlPoint.TangentMode);
        
        // If this is auto mode, update tangents for adjacent points
        if (ControlPoint.TangentMode == ETangentMode::Auto || 
            ControlPoint.TangentMode == ETangentMode::AutoClamped)
        {
            // Update previous point's tangents again to ensure continuity
            if (TangentModes[NewIndex - 1] == ETangentMode::Auto || 
                TangentModes[NewIndex - 1] == ETangentMode::AutoClamped)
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
		Result.Position = GetPosition(Index);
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
		
		// Prevent removing if we'd end up with fewer than 2 points
        if (NumPoints <= 2)
        {
            UE_LOG(LogSpline, Warning, TEXT("Cannot remove point - spline must have at least 2 points."));
            return;
        }
		
		if (InternalSpline.RemoveSegment(Index))
		{
			// Remove associated auto tangent flag
			if (TangentModes.IsValidIndex(Index))
			{
				TangentModes.RemoveAt(Index);
			}
	        
			UpdateTangents();
		}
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

        const FVector OldPosition = GetPosition(Index);
        bool bPositionChanged = (OldPosition != ControlPoint.Position);
        
        // Store the tangent mode
        if (TangentModes.Num() <= Index)
        {
            TangentModes.AddZeroed(Index - TangentModes.Num() + 1);
        }
        TangentModes[Index] = ControlPoint.TangentMode;
        
        // Update position
        if (Index == 0)
        {
            // First point
            UpdateBezierControlPoint(Index * 4, ControlPoint.Position);
        }
        else if (Index == NumPoints - 1)
        {
            // Last point
            UpdateBezierControlPoint(Index * 4 - 1, ControlPoint.Position);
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
            ControlPoint.TangentMode != ETangentMode::Linear && 
            ControlPoint.TangentMode != ETangentMode::Constant)
        {
            SetTangentIn(Index, ControlPoint.TangentIn);
            SetTangentOut(Index, ControlPoint.TangentOut);
        }
        
        // Update tangents based on tangent mode
        UpdatePointTangents(Index, ControlPoint.TangentMode);
        
        // Update surrounding points if position changed and they're auto tangents
        if (bPositionChanged)
        {
            if (Index > 0 && (TangentModes[Index-1] == ETangentMode::Auto || 
                              TangentModes[Index-1] == ETangentMode::AutoClamped))
            {
                UpdatePointTangents(Index-1, TangentModes[Index-1]);
            }
            
            if (Index < NumPoints-1 && (TangentModes[Index+1] == ETangentMode::Auto ||
                                       TangentModes[Index+1] == ETangentMode::AutoClamped))
            {
                UpdatePointTangents(Index+1, TangentModes[Index+1]);
            }
        }
    }

    /** Gets position at parameter [0,1] */
    FVector GetPosition(float Parameter) const
    {
        return FVector(InternalSpline.Evaluate(Parameter));
    }
    
    /** Gets position of the specified point */
    FVector GetPosition(int32 Index) const
    {
    	const int32 NumKeys = InternalSpline.GetNumKeys();

    	if (NumKeys == 0 || Index < 0 || Index >= GetNumPoints())
    		return FVector::ZeroVector;
    
    	if (NumKeys == 1)
    	{
    		// Special case when we only have one point
    		if (Index == 0)
    			return FVector(InternalSpline.GetValueAt(0));
    		return FVector::ZeroVector;
    	}

    	// Regular case - convert from point index to bezier control point index
    	if (Index == 0)
    	{
    		// First point is P0 of first segment
    		return FVector(InternalSpline.GetValueAt(0));
    	}
    	else
    	{
    		// Other points are P3 of previous segments
    		const int32 ControlPointIndex = (Index - 1) * 4 + 3;
    		if (ControlPointIndex < NumKeys)
    			return FVector(InternalSpline.GetValueAt(ControlPointIndex));
    	}

    	return FVector::ZeroVector;
    }

    /** Gets tangent at parameter [0,1] */
    FVector GetTangent(float Parameter) const
    {
        return FVector(InternalSpline.EvaluateDerivative<1>(Parameter));
    }
    
    /** Gets incoming tangent for the specified point */
    FVector GetTangentIn(int32 Index) const
    {
        if (Index == 0)
        {
            // Special case for first point
            if (InternalSpline.IsClosedLoop() && InternalSpline.GetNumSegments() > 0)
            {
                // For closed loop, look at last segment
                const int32 LastSegment = InternalSpline.GetNumSegments() - 1;
                FVector P3 = FVector(InternalSpline.GetValueAt(LastSegment * 4 + 3));
                FVector P2 = FVector(InternalSpline.GetValueAt(LastSegment * 4 + 2));
                return 3.0f * (P3 - P2);
            }
            return FVector::ZeroVector;
        }
        
        // Normal case - get from previous segment's control points
        const int32 BezierIndex = (Index - 1) * 4;
        if (BezierIndex + 3 < InternalSpline.GetNumKeys())
        {
            FVector P3 = FVector(InternalSpline.GetValueAt(BezierIndex + 3));
            FVector P2 = FVector(InternalSpline.GetValueAt(BezierIndex + 2));
            return 3.0f * (P3 - P2);
        }
        return FVector::ZeroVector;
    }
    
    /** Gets outgoing tangent for the specified point */
    FVector GetTangentOut(int32 Index) const
    {
        const int32 NumPoints = GetNumPoints();
        if (Index == NumPoints - 1)
        {
            // Special case for last point
            if (InternalSpline.IsClosedLoop() && InternalSpline.GetNumSegments() > 0)
            {
                // For closed loop, look at first segment
                FVector P0 = FVector(InternalSpline.GetValueAt(0));
                FVector P1 = FVector(InternalSpline.GetValueAt(1));
                return 3.0f * (P1 - P0);
            }
            return FVector::ZeroVector;
        }
        
        // Normal case - get from next segment's control points
        const int32 BezierIndex = Index * 4;
        if (BezierIndex + 1 < InternalSpline.GetNumKeys())
        {
            FVector P0 = FVector(InternalSpline.GetValueAt(BezierIndex));
            FVector P1 = FVector(InternalSpline.GetValueAt(BezierIndex + 1));
            return 3.0f * (P1 - P0);
        }
        return FVector::ZeroVector;
    }

    /** Sets tangent in for the specified point */
    void SetTangentIn(int32 Index, const FVector& NewTangent)
    {
		if (Index < 0 || Index >= GetNumPoints())
		{
			return;
		}
		
        if (Index == 0)
        {
            // Special case for first point in closed loop
            if (InternalSpline.IsClosedLoop() && InternalSpline.GetNumSegments() > 0)
            {
                const int32 LastSegment = InternalSpline.GetNumSegments() - 1;
                FVector P3 = FVector(InternalSpline.GetValueAt(LastSegment * 4 + 3));
                FVector P2 = P3 - (NewTangent / 3.0f);
                UpdateBezierControlPoint(LastSegment * 4 + 2, P2);
            }
            return;
        }
        
        // Normal case - update previous segment's P2 control point
        const int32 BezierIndex = (Index - 1) * 4 + 2;
        if (BezierIndex < InternalSpline.GetNumKeys())
        {
            FVector P3 = FVector(InternalSpline.GetValueAt(BezierIndex + 1));
            FVector P2 = P3 - (NewTangent / 3.0f);
            UpdateBezierControlPoint(BezierIndex, P2);
        }
    }
    
    /** Sets tangent out for the specified point */
    void SetTangentOut(int32 Index, const FVector& NewTangent)
    {
        const int32 NumPoints = GetNumPoints();
        if (Index == NumPoints - 1)
        {
            // Special case for last point in closed loop
            if (InternalSpline.IsClosedLoop() && InternalSpline.GetNumSegments() > 0)
            {
                FVector P0 = FVector(InternalSpline.GetValueAt(0));
                FVector P1 = P0 + (NewTangent / 3.0f);
                UpdateBezierControlPoint(1, P1);
            }
            return;
        }
        
        // Normal case - update next segment's P1 control point
        const int32 BezierIndex = Index * 4 + 1;
        if (BezierIndex < InternalSpline.GetNumKeys())
        {
            FVector P0 = FVector(InternalSpline.GetValueAt(BezierIndex - 1));
            FVector P1 = P0 + (NewTangent / 3.0f);
            UpdateBezierControlPoint(BezierIndex, P1);
        }
    }

    /** Gets the number of points in the spline */
    int32 GetNumPoints() const
    {
    	const int32 NumKeys = InternalSpline.GetNumKeys();
    
    	if (NumKeys == 0)
    		return 0;
    	else if (NumKeys == 1)
    		return 1;  // Special case when we just have the first point
    	else
    		return InternalSpline.GetNumSegments() + 1;  // Regular case: segments + 1
    }

    /** Checks if a point's tangents are automatically computed */
    bool IsAutoTangent(int32 Index) const
    {
		return TangentModes.IsValidIndex(Index) && TangentModes[Index] == ETangentMode::Auto;
    }
    
	/**
	  * Sets the tangent mode for a specific point
	  * @param Index - Index of the point
	  * @param Mode - New tangent mode to set
	  */
	void SetPointTangentMode(int32 Index, ETangentMode Mode)
	{
		const int32 NumPoints = GetNumPoints();
		if (Index < 0 || Index >= NumPoints)
		{
			return;
		}
        
		// Ensure array is big enough
		if (TangentModes.Num() <= Index)
		{
			TangentModes.AddZeroed(Index - TangentModes.Num() + 1);
		}
        
		TangentModes[Index] = Mode;
        
		// Update tangents based on new mode
		UpdatePointTangents(Index, Mode);
	}

    template <typename AttrType>
    void CreateAttributeChannel(const FName& Name)
    {
        InternalSpline.CreateAttributeChannel<AttrType>(Name);
    }
    
    template <typename AttrType>
    AttrType EvaluateAttribute(FName Name, float Parameter) const
    {
        return InternalSpline.EvaluateAttribute<AttrType>(Name, Parameter);
    }

    template <typename AttrType>
    int32 AddAttributeValue(FName Name, const AttrType& Value, float Parameter)
    {
        return InternalSpline.AddAttributeValue<AttrType>(Name, Value, Parameter);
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
			if (TangentModes.IsValidIndex(i) && 
				(TangentModes[i] == ETangentMode::Auto || 
				 TangentModes[i] == ETangentMode::AutoClamped ||
				 TangentModes[i] == ETangentMode::Linear ||
				 TangentModes[i] == ETangentMode::Constant))
			{
				UpdatePointTangents(i, TangentModes[i]);
			}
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
	    if (Index < 0 || Index >= NumPoints)
	    {
	        return;
	    }

	    // Get the position of the current point
	    const FVector& Current = GetPosition(Index);
	    
	    // Get previous and next points (handling closed loop case)
	    const FVector& Prev = (Index > 0) ? GetPosition(Index-1) : 
	        (InternalSpline.IsClosedLoop() ? GetPosition(NumPoints-1) : Current);
	    
	    const FVector& Next = (Index < NumPoints-1) ? GetPosition(Index+1) :
	        (InternalSpline.IsClosedLoop() ? GetPosition(0) : Current);
	    
		// For User and Broken modes, we should preserve existing tangents
		// So we fetch the current tangents first and only overwrite if needed
		FVector InTangent = GetTangentIn(Index);
		FVector OutTangent = GetTangentOut(Index);

	    switch (Mode)
	    {
	    case ETangentMode::Auto:
	    case ETangentMode::AutoClamped:
	        {
	            // Compute smooth tangent based on surrounding points
	            FVector Tangent = (1.0f - Tension) * (Next - Prev);
	            
	            // Apply clamping for AutoClamped mode
	            if (Mode == ETangentMode::AutoClamped)
	            {
	                // Clamp tangent to prevent overshoot
	                const double PrevDistance = (Current - Prev).Size();
	                const double NextDistance = (Next - Current).Size();
	                
	                if (PrevDistance > 0.0 && NextDistance > 0.0)
	                {
	                    const double MaxTangentSize = FMath::Min(PrevDistance, NextDistance) * 1.0;
	                    const double TangentSize = Tangent.Size();
	                    
	                    if (TangentSize > MaxTangentSize && TangentSize > UE_KINDA_SMALL_NUMBER)
	                    {
	                        Tangent = Tangent * (MaxTangentSize / TangentSize);
	                    }
	                }
	            }
	            
	            InTangent = Tangent;
	            OutTangent = Tangent;
	        }
	        break;
	        
	    case ETangentMode::Linear:
	        {
	            // Compute tangents aligned with adjacent points
	            if (Index > 0 || InternalSpline.IsClosedLoop())
	            {
	                InTangent = Current - Prev;
	            }
	            else 
	            {
	                InTangent = FVector::ZeroVector;
	            }
	            
	            if (Index < NumPoints-1 || InternalSpline.IsClosedLoop())
	            {
	                OutTangent = Next - Current;
	            }
	            else
	            {
	                OutTangent = FVector::ZeroVector;
	            }
	        }
	        break;
	        
	    case ETangentMode::Constant:
	        {
	            // Zero tangents for constant interpolation
	            InTangent = FVector::ZeroVector;
	            OutTangent = FVector::ZeroVector;
	        }
	        break;
	        
	    case ETangentMode::Broken:
	    case ETangentMode::User:
	        // For User and Broken modes, we're keeping the existing tangents
	        // which we already fetched above, so no action needed here
	        break;
	        
	    case ETangentMode::Unknown:
	    default:
	        // Default to Auto mode if unknown
	        {
	            FVector Tangent = (1.0f - Tension) * (Next - Prev);
	            InTangent = Tangent;
	            OutTangent = Tangent;
	        }
	        break;
	    }
	    
	    // Apply the calculated tangents
	    SetTangentIn(Index, InTangent);
	    SetTangentOut(Index, OutTangent);
	}
    
    float FindNearest(const FVector& Point, float& OutSquaredDistance) const
    {
        // Delegate to internal spline
        return InternalSpline.FindNearest(Point, OutSquaredDistance);
    }

    float FindNearestOnSegment(const FVector& Point, int32 SegmentIndex, float& OutSquaredDistance) const
    {
        // Delegate to internal spline
        return InternalSpline.FindNearestOnSegment(Point, SegmentIndex, OutSquaredDistance);
    }

	void Reparameterize(EParameterizationPolicy Policy = EParameterizationPolicy::Centripetal)
    {
	    InternalSpline.Reparameterize(Policy);
    }
    
    /** Getter for internal spline */
    const FPolyBezierSpline3d& GetInternalSpline() const
    {
        return InternalSpline;
    }

private:
    /** Internal PolyBezier implementation */
    FPolyBezierSpline3d InternalSpline;
	
    /** Updates a Bezier control point in the internal spline */
    void UpdateBezierControlPoint(int32 Index, const FVector& NewValue)
    {
        if (Index < InternalSpline.GetNumKeys())
        {
            InternalSpline.UpdateValue(Index, NewValue);
        }
    }
};
} // end namespace UE::Geometry::Spline
} // end namespace UE::Geometry
} // end namespace UE