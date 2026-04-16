// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <nls/utils/ConfigurationParameter.h>
#include <nls/math/Math.h>
#include <carbon/io/JsonIO.h>

#include <string>
#include <map>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

struct BodySolveConfiguration {
    Configuration body;
    Configuration face;
    Configuration refinement;
    Eigen::VectorXf vertexMask;
    Eigen::VectorXf jointMask;
    Eigen::VectorXf faceIcpMask;
    Eigen::VectorXf targetVertexMask;

    BodySolveConfiguration();
    BodySolveConfiguration(Configuration body, Configuration face, Configuration refinement);
};

struct SolveStep {
    std::string name;
    std::string configPreset;
    std::string maskName;
    std::string targetMeshName;  // which named scan to use ("head", "body", "combined", or "" for default)
    std::vector<std::string> controlGroupNames;
    std::map<std::string, float> initialControls;
    bool runScale = false;
    bool runBody = true;
    bool runFace = false;
    bool runRefine = false;
    bool enabled = true;
};

Configuration CreateBodySolveConfig();
Configuration CreateFaceSolveConfig();
Configuration CreateRefinementConfig();

JsonElement SolveConfigurationToJson(const BodySolveConfiguration& cfg);
bool SolveConfigurationFromJson(BodySolveConfiguration& cfg, const JsonElement& json);

JsonElement ControlGroupsToJson(const std::map<std::string, std::vector<int>>& groups);
bool ControlGroupsFromJson(std::map<std::string, std::vector<int>>& groups, const JsonElement& json);

JsonElement PipelineToJson(const std::vector<SolveStep>& steps);
bool PipelineFromJson(std::vector<SolveStep>& steps, const JsonElement& json);

JsonElement PipelinePresetsToJson(const std::map<std::string, std::vector<SolveStep>>& pipelines);
bool PipelinePresetsFromJson(std::map<std::string, std::vector<SolveStep>>& pipelines, const JsonElement& json);

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
