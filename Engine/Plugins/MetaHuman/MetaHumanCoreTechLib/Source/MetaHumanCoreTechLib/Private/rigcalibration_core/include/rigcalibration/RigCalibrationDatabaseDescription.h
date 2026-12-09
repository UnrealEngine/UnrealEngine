// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <carbon/Common.h>
#include <carbon/common/Log.h>
#include <vector>
#include <string>
#include <array>
#include <map>
#include <optional>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

struct SymmetricModelConfig
{
    int mirrorAxis = 0;
    std::string keptSideSuffix = "_L";
    std::string meshSymmetryFile;

    std::string DroppedSideSuffix() const
    {
        if (keptSideSuffix == "_L")
        {
            return "_R";
        }
        return "_L";
    }

    bool IsKeptRegion(const std::string& regionName) const
    {
        const std::string dropped = DroppedSideSuffix();
        if (regionName.size() >= dropped.size())
        {
            return regionName.substr(regionName.size() - dropped.size()) != dropped;
        }
        return true;
    }

    static int AxisFromString(const std::string& s)
    {
        if (s == "X" || s == "x")
        {
            return 0;
        }
        if (s == "Y" || s == "y")
        {
            return 1;
        }
        if (s == "Z" || s == "z")
        {
            return 2;
        }
        CARBON_CRITICAL("Invalid mirror axis string: '{}'. Expected X, Y, or Z.", s);
    }

    static std::string AxisToString(int axis)
    {
        switch (axis)
        {
            case 0: return "X";
            case 1: return "Y";
            case 2: return "Z";
            default:
                CARBON_CRITICAL("Invalid mirror axis index: {}. Expected 0, 1, or 2.", axis);
        }
    }
};

class RigCalibrationDatabaseDescription
{
public:
    RigCalibrationDatabaseDescription() = default;
    ~RigCalibrationDatabaseDescription() = default;

    bool Load(const std::string &file, bool jointsAndBlends = true);

    const std::vector<std::string>& GetExpressionModelPaths() const { return m_loadedModelPaths; }

    const std::string& GetIdentityModelName() const { return m_loadedIdentityModelName; }

    const std::vector<std::string>& GetExpressionModelNames() const { return m_loadedModelNames; }

    const std::string& GetExpressionModelPath(const int it) const;

    const std::string& GetExpressionBlendshapeModelPath(const int it) const;

    const std::string& GetGeneCodeMatrixFilePath() const { return m_geneCodeMatrixPath; }

    const std::string& GetModelVersionIdentifer() const { return m_modelVersionIdentifier; }

    const std::string& GetRigDefinitionFilePath(bool withoutRbf) const;

    const std::string& GetArchetypeDnaFilePath(bool withoutRbf) const;

    const std::string& GetCalibrationConfigurationFile() const { return m_calibrationConfigurationFile; }

    const std::string& GetNeutralFittingConfigurationFile() const { return m_neutralFittingConfigurationFile; }

    const std::string& GetBlendshapeModelSuffix() const { return m_blendshapeModelSuffix; }

    const std::vector<int>& GetModelMeshIds() const { return m_modelMeshIds; }

    const std::vector<int>& GetSkinningMeshIds() const { return m_skinningMeshIds; }

    const std::string& GetSkinningModelFilePath() const { return m_skinningModelPath; }

    const std::string& GetSkinningModelName() const { return m_skinningModelName; }

    const std::string& GetStabilizationModelFilePath() const { return m_stabModelPath; }

    bool IsCorrectiveDatabase() const { return m_correctiveModels; }

    bool IsSymmetricModels() const { return m_symmetricConfig.has_value(); }
    const SymmetricModelConfig& GetSymmetricConfig() const
    {
        if (!m_symmetricConfig.has_value())
        {
            CARBON_CRITICAL("GetSymmetricConfig() called but no symmetric models config is loaded");
        }
        return m_symmetricConfig.value();
    }

private:
    std::vector<std::string> m_loadedModelPaths;
    std::vector<std::string> m_loadedBlendshapeModelPaths;
    std::string m_stabModelPath;
    std::string m_geneCodeMatrixPath;
    std::string m_skinningModelName;
    std::string m_skinningModelPath;
    std::vector<std::string> m_loadedModelNames;
    std::string m_loadedIdentityModelName;
    std::array<std::string, 2> m_archetypeDnaPath;
    std::array<std::string, 2> m_rigDefinitionPath;
    std::string m_calibrationConfigurationFile;
    std::string m_neutralFittingConfigurationFile;
    std::string m_blendshapeModelSuffix = "_bs";
    std::string m_modelVersionIdentifier;
    std::vector<int> m_modelMeshIds;
    std::vector<int> m_skinningMeshIds;
    bool m_correctiveModels = false;
    std::optional<SymmetricModelConfig> m_symmetricConfig;
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
