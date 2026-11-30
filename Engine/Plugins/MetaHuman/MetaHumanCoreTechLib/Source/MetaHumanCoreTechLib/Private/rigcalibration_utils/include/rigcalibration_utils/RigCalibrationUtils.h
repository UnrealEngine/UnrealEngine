// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/io/JsonIO.h>
#include <nrr/RegionBlendModel.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

TITAN_NAMESPACE::JsonElement WeightsToJson(const std::shared_ptr<const RegionBlendModel<float>>& model,
                                        const Eigen::VectorXf& weights,
                                        float influencesThresh = 1.5f);

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
