// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BSpline.h"

/**
 * Cubic Bezier spline implementation as a specialization of B-spline
 * with degree 3 and appropriate knot multiplicity
 */
template<typename ScalarType, int32 Dimensions>
class TCubicBezierSpline : public TBSpline<ScalarType, Dimensions, 3>  // Explicitly specify degree 3
{
	using Base = TBSpline<ScalarType, Dimensions, 3>;

public:
    using typename Base::FValue;

    TCubicBezierSpline()
        : Base()
    {
		// Configure base B-spline for Bezier behavior
		this->SetKnotGenerationMode(EBSplineKnotMode::Uniform);
		this->SetClampedEnds(true);  // This gives us the Bezier end behavior
    }
	
	virtual TSharedPtr<TSplineBase<ScalarType, Dimensions>> CreateNewInstance() const override
    {
    	return MakeShared<TCubicBezierSpline>();
    }
};

// Common type definitions
using FCubicBezierSpline2f = TCubicBezierSpline<float, 2>;
using FCubicBezierSpline3f = TCubicBezierSpline<float, 3>;
using FCubicBezierSpline2d = TCubicBezierSpline<double, 2>;
using FCubicBezierSpline3d = TCubicBezierSpline<double, 3>;