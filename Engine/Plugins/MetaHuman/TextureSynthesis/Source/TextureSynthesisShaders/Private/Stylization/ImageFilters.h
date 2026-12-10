// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Stylization/StylizationTypes.h"

/**
 * Separable image filters with OpenCV's reflected border. Ports gaussian_blur and _box_mean (guided.py) of the
 * Stylization App, which call cv2.GaussianBlur and cv2.boxFilter with cv2.BORDER_REFLECT. Shader:
 * Shaders/Private/Stylization/ImageFilters.usf.
 */
namespace UE::TextureSynthesis::Stylization
{
/** A symmetric kernel of 2 Radius + 1 weights. */
struct FGaussianKernel
{
	int32 Radius = 0;
	TArray<float> Weights;
};

/**
 * The kernel cv2.GaussianBlur(image, (0, 0), sigma) uses for a float image: size cvRound(sigma * 8 + 1) | 1, weights
 * exp(-x^2 / (2 sigma^2)) computed in double and normalized to sum 1, as cv2.getGaussianKernel. Equal to OpenCV 5.0.0
 * for sigma 0.5, 2, 14.2 and 19.3. Sigma must be positive.
 */
FGaussianKernel BuildOpenCVGaussianKernel(double Sigma);

/** cv2.GaussianBlur with BORDER_REFLECT on the xyz channels. Sigma 0 returns the input itself, as gaussian_blur does. */
FRDGImage AddGaussianBlurPasses(FRDGBuilder& GraphBuilder, const FRDGImage& Input, double Sigma, const TCHAR* Name);

/** Normalized cv2.boxFilter with BORDER_REFLECT and a (2 Radius + 1) square window. Each pass divides by 2 Radius + 1. */
FRDGImage AddBoxMeanPasses(FRDGBuilder& GraphBuilder, const FRDGImage& Input, int32 Radius, const TCHAR* Name);
}
