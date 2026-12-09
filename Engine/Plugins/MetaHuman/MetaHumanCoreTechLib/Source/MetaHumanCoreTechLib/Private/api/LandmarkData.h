// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Defs.h"

#include <map>
#include <string>
#include <vector>

namespace TITAN_API_NAMESPACE
{

/**
 * Simple class to pass landmark data to FaceTrackingAPI and ActCreationAPI.
 */
class FaceTrackingLandmarkData
{
public:
    TITAN_API FaceTrackingLandmarkData();
    TITAN_API ~FaceTrackingLandmarkData();
    TITAN_API FaceTrackingLandmarkData(const FaceTrackingLandmarkData& other);
    TITAN_API FaceTrackingLandmarkData& operator=(const FaceTrackingLandmarkData& other);
    TITAN_API void swap(FaceTrackingLandmarkData&);
    TITAN_API FaceTrackingLandmarkData(FaceTrackingLandmarkData&&);
    TITAN_API FaceTrackingLandmarkData& operator=(FaceTrackingLandmarkData&&);

    TITAN_API const std::vector<float>& ConfidenceData() const;
    TITAN_API const std::vector<float>& PointsData() const;

    TITAN_API int32_t NumPoints() const;
    TITAN_API int32_t PointsDimension() const;

    //! Create FaceTrackingLandmarkData from a float array and optional confidence data.
    static TITAN_API FaceTrackingLandmarkData Create(const float* PointsData, const float* ConfidenceData, int32_t NumPoints, int32_t Dim);

private:
    struct Private;
    Private* m{};
};

} // namespace TITAN_API_NAMESPACE
