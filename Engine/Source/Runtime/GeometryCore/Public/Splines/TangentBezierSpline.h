// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Splines/PolyBezierSpline.h"

using namespace UE::Geometry::Spline;

/**
 * A spline that provides tangent-based control over curve shape while using 
 * piecewise Bezier curves internally for evaluation. Supports both manual
 * tangent control and automatic tangent computation.
 */
struct FTangentBezierSpline
{
    /** Tension parameter for auto-computed tangents [0,1] */
    float Tension;

    /** Whether tangents should be computed automatically for each point */
    TArray<bool> AutoTangents;

    FTangentBezierSpline()
	    : Tension(0.0f)
		
    {
    }

    /**  Copy constructor */
    FTangentBezierSpline(const FTangentBezierSpline& Other)
	    : Tension(Other.Tension)
	    , AutoTangents(Other.AutoTangents)
	    , InternalSpline(Other.InternalSpline)
    {
    }

    /**  Copy assignment */
    FTangentBezierSpline& operator=(const FTangentBezierSpline& Other)
    {
        if (this != &Other)
        {
            Tension = Other.Tension;
            AutoTangents = Other.AutoTangents;
            InternalSpline = Other.InternalSpline;
        }
        return *this;
    }

    bool Serialize(FArchive& Ar)
    {
        Ar << Tension;
        Ar << AutoTangents;
        Ar << InternalSpline;
                
        return true;
    }

    friend FArchive& operator<<(FArchive& Ar, FTangentBezierSpline& Spline)
    {
        Spline.Serialize(Ar);
        return Ar;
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
	            InternalSpline.AddBezierSegment(P0, P1, P2, P3, false);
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
	    UpdateAutoTangents();
    }
    
    /** 
     * Adds a new point to the spline
     * @param Position - Location of the new point
     * @param InTangent - Direction and magnitude of the arriving tangent
     * @param OutTangent - Direction and magnitude of the leaving tangent
     * @param bAutoComputeTangents - Whether to automatically compute tangents based on surrounding points
     */
    void AddPoint(const FVector& Position, 
                 const FVector& InTangent = FVector::ZeroVector,
                 const FVector& OutTangent = FVector::ZeroVector,
                 bool bAutoComputeTangents = true)
    {
        const int32 NewIndex = GetNumPoints();
        
        // Store auto tangent flag
        if (AutoTangents.Num() <= NewIndex)
        {
            AutoTangents.AddZeroed(NewIndex - AutoTangents.Num() + 1);
        }
        AutoTangents[NewIndex] = bAutoComputeTangents;
        
    	if (InternalSpline.GetNumKeys() == 0)
	    {
	        // First point - just store it directly
	        InternalSpline.AddValue(FVector(Position), 0.0f);
	        return;
	    }
	    
	    if (InternalSpline.GetNumKeys() == 1)
	    {
	        // We have exactly one point stored - this is our second point
	        // Get the first point, then clear to start building segments
	        FVector P0 = FVector(InternalSpline.GetValueAt(0));
	        FVector P3 = Position;
	        
	        InternalSpline.Clear();
	        
	        // Calculate control points
	        FVector P1, P2;
	        if (bAutoComputeTangents)
	        {
	            // For first segment with auto tangents, use simple interpolation
	            FVector AutoTangent = (1.0f - Tension) * (P3 - P0);
	            P1 = P0 + (AutoTangent / 3.0f);
	            P2 = P3 - (AutoTangent / 3.0f);
	        }
	        else
	        {
	            // Use provided tangents
	            P1 = P0 + (OutTangent / 3.0f); // Need to save first point's OutTangent
	            P2 = P3 - (InTangent / 3.0f);
	        }
	        
	        // Add the first segment
	        InternalSpline.AddBezierSegment(P0, P1, P2, P3);
	    }
	    else
	    {
	        // Normal case - add segment to existing spline
	        FVector P0 = GetPosition(NewIndex - 1);
	        FVector P3 = Position;
	        
	        FVector P1, P2;
	        if (bAutoComputeTangents)
	        {
	            // Calculate auto tangent
	            FVector AutoTangent;
	            if (NewIndex == 1)
	            {
	                // Simple case for first segment
	                AutoTangent = (1.0f - Tension) * (P3 - P0);
	            }
	            else
	            {
	                // Use previous point for better tangent
	                FVector PrevPos = GetPosition(NewIndex - 2);
	                AutoTangent = (1.0f - Tension) * (P3 - PrevPos);
	            }
	            
	            // Update previous point's out tangent if auto
	            if (IsAutoTangent(NewIndex - 1))
	            {
	                SetTangentOut(NewIndex - 1, AutoTangent);
	            }
	            
	            P1 = P0 + (GetTangentOut(NewIndex - 1) / 3.0f);
	            P2 = P3 - (AutoTangent / 3.0f);
	        }
	        else
	        {
	            // Use provided tangents
	            P1 = P0 + (GetTangentOut(NewIndex - 1) / 3.0f);
	            P2 = P3 - (InTangent / 3.0f);
	        }
	        
	        // Add the segment
	        InternalSpline.AddBezierSegment(P0, P1, P2, P3);
	    }
	    
	    // Update auto tangents for consistency
	    if (bAutoComputeTangents)
	    {
	        UpdateAutoTangents();
	    }
    }

    /** Removes a point from the spline */
    void RemovePoint(int32 Index)
    {
        const int32 NumPoints = GetNumPoints();
        if (Index < 0 || Index >= NumPoints)
        {
            return;
        }
        
        // Remove associated auto tangent flag
        if (AutoTangents.IsValidIndex(Index))
        {
            AutoTangents.RemoveAt(Index);
        }
        InternalSpline.RemoveSegment(Index);
        UpdateAutoTangents();
    }

    /** 
     * Modifies an existing point
     * @param Index - Index of the point to modify
     * @param NewPosition - New position for the point
     * @param NewTangentIn - New arriving tangent
     * @param NewTangentOut - New leaving tangent
     */
    void ModifyPoint(int32 Index, 
                    const FVector& NewPosition,
                    const FVector& NewTangentIn = FVector::ZeroVector,
                    const FVector& NewTangentOut = FVector::ZeroVector)
    {
        const int32 NumPoints = GetNumPoints();
        if (Index < 0 || Index >= NumPoints)
        {
            return;
        }
        
        const bool bAutoTangent = IsAutoTangent(Index);
        
        // Update position and tangents
        if (Index == 0)
        {
            // First point
            UpdateBezierControlPoint(Index * 4, NewPosition);
            
            if (NumPoints > 1 && !bAutoTangent)
            {
                // Update outgoing control point
                FVector P1 = NewPosition + (NewTangentOut / 3.0f);
                UpdateBezierControlPoint(Index * 4 + 1, P1);
            }
        }
        else if (Index == NumPoints - 1)
        {
            // Last point
            UpdateBezierControlPoint(Index * 4 - 1, NewPosition);
            
            if (!bAutoTangent)
            {
                // Update incoming control point
                FVector P2 = NewPosition - (NewTangentIn / 3.0f);
                UpdateBezierControlPoint(Index * 4 - 2, P2);
            }
        }
        else
        {
            // Middle point - affects two segments
            
            // Update the point in the previous segment
            UpdateBezierControlPoint((Index - 1) * 4 + 3, NewPosition);
            
            // Update the point in the next segment
            UpdateBezierControlPoint(Index * 4, NewPosition);
            
            if (!bAutoTangent)
            {
                // Update control points for tangents
                FVector P2 = NewPosition - (NewTangentIn / 3.0f);
                FVector P1 = NewPosition + (NewTangentOut / 3.0f);
                
                UpdateBezierControlPoint((Index - 1) * 4 + 2, P2);
                UpdateBezierControlPoint(Index * 4 + 1, P1);
            }
        }
        
        // Update auto tangents if needed
        if (bAutoTangent)
        {
            UpdateAutoTangents();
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
        return (AutoTangents.IsValidIndex(Index) && AutoTangents[Index]);
    }
    
    /** Sets whether a point's tangents should be automatically computed */
    void SetPointAutoTangents(int32 Index, bool bAuto)
    {
        if (Index < 0 || Index >= GetNumPoints())
        {
            return;
        }
        
        // Ensure array is big enough
        if (AutoTangents.Num() <= Index)
        {
            AutoTangents.AddZeroed(Index - AutoTangents.Num() + 1);
        }
        
        AutoTangents[Index] = bAuto;
        
        // Update tangents if needed
        if (bAuto)
        {
            UpdateAutoTangents();
        }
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

    /** Updates auto-computed tangents based on surrounding points */
    void UpdateAutoTangents()
    {
        const int32 NumPoints = GetNumPoints();
        if (NumPoints < 2)
        {
            return;
        }

        // Update auto tangents for each point
        for (int32 i = 0; i < NumPoints; ++i)
        {
            if (!IsAutoTangent(i))
            {
                continue;
            }

            // Get previous and next points (handling closed loop case)
            const FVector& Prev = (i > 0) ? GetPosition(i-1) : 
                (InternalSpline.IsClosedLoop() ? GetPosition(NumPoints-1) : GetPosition(i));
            
            const FVector& Next = (i < NumPoints-1) ? GetPosition(i+1) :
                (InternalSpline.IsClosedLoop() ? GetPosition(0) : GetPosition(i));

            // Current point position
            const FVector& Current = GetPosition(i);

            // Compute tangents based on surrounding points
            const FVector Tangent = (1.0f - Tension) * (Next - Prev);
            
            // Update tangents
            SetTangentIn(i, Tangent);
            SetTangentOut(i, Tangent);
        }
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