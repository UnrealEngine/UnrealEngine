// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Defs.h"

#include "OpenCVCamera.h"

namespace TITAN_API_NAMESPACE
{

class CameraUndistortion
{
public:
    TITAN_API CameraUndistortion();
    TITAN_API ~CameraUndistortion();
    CameraUndistortion(CameraUndistortion&&) = delete;
    CameraUndistortion(const CameraUndistortion&) = delete;
    CameraUndistortion& operator=(CameraUndistortion&&) = delete;
    CameraUndistortion& operator=(const CameraUndistortion&) = delete;

    /**
     * Initialize camera undistortion.
     * @returns True if initialization is successful, False otherwise.
     */
    TITAN_API bool Init();

    /**
     * Remove all cameras.
     */
    TITAN_API void Reset();

    /**
     * Add a camera with name @p InCameraName and camera parameters @p InCameraParameters
     */
    TITAN_API void AddCamera(const char* InCameraName, const OpenCVCamera& InCameraParameters);

    /**
     * Undistorts the image @p InImageData using the parameters of camera @p InCameraName and saves it to @p OutImageData.
     * The images need have format RGBA uint8, though each channel is interpolated independently including the alpha channel.
     * @returns True if image was undistorted, False if @p InCameraName was not added via AddCamera().
     */
    TITAN_API bool UndistortImage(const char* InCameraName, const unsigned char* InImageData, unsigned char* OutImageData);

    /**
     * Undistort the @p InNumPoints number of points @p InPointsData using the parameters of camera @p InCameraName and outputs it to @p OutPointsData
     * @returns True if the points were undistorted, False if @p InCameraName was not added via AddCamera().
     */
    TITAN_API bool UndistortPoints(const char* InCameraName, int32_t InNumPoints, const float* InPointsData, float* OutPointsData) const;

private:
    struct Private;
    Private* m;
};

} // namespace TITAN_API_NAMESPACE
