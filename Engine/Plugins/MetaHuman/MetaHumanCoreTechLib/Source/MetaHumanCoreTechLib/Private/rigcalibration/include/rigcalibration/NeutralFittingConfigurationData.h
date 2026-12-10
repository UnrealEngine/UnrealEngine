// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <nrr/IdentityBlendModel.h>
#include <rigcalibration/RigCalibrationDatabaseDescription.h>
#include <rigcalibration/RigCalibrationTools.h>

#include <string>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

class NeutralFittingConfigurationData
{
public:
    static const std::shared_ptr<NeutralPoseFittingParams<float>> Load(const RigCalibrationDatabaseDescription& modelHandler);
};
CARBON_NAMESPACE_END(TITAN_NAMESPACE)
