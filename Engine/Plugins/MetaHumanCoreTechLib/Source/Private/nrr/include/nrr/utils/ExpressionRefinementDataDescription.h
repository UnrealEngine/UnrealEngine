// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/Common.h>
#include <vector>
#include <string>
#include <map>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

class ExpressionRefinementDataDescription
{
public:
    ExpressionRefinementDataDescription() = default;
    ~ExpressionRefinementDataDescription() = default;

    bool Load(const std::string &file);

    const std::string& GetEyeLipsClosureConfigPath() const { return m_eyeLipsClosureConfigPath; }

    const std::string& GetExpressionDependencyConfigPath() const { return m_expressionDependencyPath; }

    const std::map<std::string, std::string>& GetRefinementMasks() const { return m_refinementMasks; }

    const std::string& GetTemplateDnaPath() const { return m_templateDnaFilename; }

    const std::string& GetTemplateConfigurationFile() const { return m_templateConfigurationFile; }

    const std::string& GetCollisionConfigurationFile() const { return m_collisionConfigurationFile; }

    const std::string& GetLipsClosureConfigurationFile() const { return m_lipsClosureConfigurationFile; }

    const std::string& GetEyeClosureConfigurationFile() const { return m_eyeClosureConfigurationFile; }

    const std::vector<std::tuple<std::string, std::string, std::string, std::string, bool>> GetCollisionData() const { return m_collisionData; }

    const std::vector<std::tuple<std::string, std::string, std::string, std::string>> GetTemplateData() const { return m_templateData; }

    const std::tuple<float,float,float>& GetUpVector() const { return m_upVector; }

    const std::map<std::string, std::pair<std::string, std::vector<std::string>>> &GetFixedJoints() const { return m_fixedJoints; }

    const bool &GetIgnoreBlendshapes() const { return m_ignoreBlendshapes; }

    const std::pair<std::string, std::string> &GetJointOptimizationMaskAndMeshName() const { return m_jointOptimizationMaskAndMeshName; }

private:
    std::string m_expressionDependencyPath;
    std::string m_eyeLipsClosureConfigPath;
    std::string m_templateDnaFilename;
    std::pair<std::string, std::string> m_jointOptimizationMaskAndMeshName;

    std::vector<std::tuple<std::string, std::string, std::string, std::string, bool>> m_collisionData;
    std::vector<std::tuple<std::string, std::string, std::string, std::string>> m_templateData;
    std::string m_templateConfigurationFile;
    std::string m_collisionConfigurationFile;
    std::string m_lipsClosureConfigurationFile;
    std::string m_eyeClosureConfigurationFile;

    std::tuple<float,float,float> m_upVector;

    std::map<std::string, std::string> m_refinementMasks;

    std::map<std::string, std::pair<std::string, std::vector<std::string>>> m_fixedJoints;

    bool m_ignoreBlendshapes;

};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
