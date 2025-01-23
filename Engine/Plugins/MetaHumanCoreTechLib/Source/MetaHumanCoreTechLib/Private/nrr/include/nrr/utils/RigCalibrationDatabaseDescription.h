// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/Common.h>
#include <vector>
#include <string>
#include <map>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

class RigCalibrationDatabaseDescription
{
public:
    RigCalibrationDatabaseDescription() = default;
    ~RigCalibrationDatabaseDescription() = default;

    bool Load(const std::string &file);

    const std::vector<std::string>& GetExpressionModelPaths() const { return m_loadedModelPaths; }

    const std::string& GetIdentityModelName() const { return m_loadedIdentityModelName; }

    const std::vector<std::string>& GetExpressionModelNames() const { return m_loadedModelNames; }

    const std::string& GetExpressionModelPath(const int it) const { return m_loadedModelPaths[it]; }

    const std::string& GetGeneCodeMatrixFilePath() const { return m_geneCodeMatrixPath; }

    const std::string& GetSkinningModelName() const { return m_skinningModelName; }

    const std::string& GetRigDefinitionFilePath() const { return m_rigDefinitionPath; }

    const std::string& GetArchetypeDnaFilePath() const { return m_archetypeDnaPath; }

    const std::string& GetCalibrationConfigurationFile() const { return m_calibrationConfigurationFile; }

    const std::string& GetNeutralFittingConfigurationFile() const { return m_neutralFittingConfigurationFile; }

private:
    std::vector<std::string> m_loadedModelPaths;
    std::string m_geneCodeMatrixPath;
    std::string m_skinningModelName;
    std::string m_loadedJointsModelPath;
    std::string m_loadedBlendshapesModelPath;
    std::vector<std::string> m_loadedModelNames;
    std::string m_loadedIdentityModelName;
    std::string m_archetypeDnaPath;
    std::string m_rigDefinitionPath;
    std::string m_calibrationConfigurationFile;
    std::string m_neutralFittingConfigurationFile;
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
