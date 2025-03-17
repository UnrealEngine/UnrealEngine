// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <rigcalibration/ModelData.h>
#include <nls/utils/Configuration.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

struct RigCalibrationParams
{
    //! @regularization
    float regularization { 0.5f };

    void SetFromConfiguration(const Configuration& config);

    Configuration ToConfiguration() const;
};

class RigCalibration
{
public:
    static std::map<std::string, Eigen::VectorXf> CalibrateExpressionsAndSkinning(const std::shared_ptr<ModelData>& data,
                                                                                  const std::map<std::string,
                                                                                                 Eigen::VectorXf>& currentParams,
                                                                                  RigCalibrationParams params,
                                                                                  bool linearize = false);
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
