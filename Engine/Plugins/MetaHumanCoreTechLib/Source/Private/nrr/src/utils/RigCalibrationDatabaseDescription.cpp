// Copyright Epic Games, Inc. All Rights Reserved.

#include <nrr/utils/RigCalibrationDatabaseDescription.h>
#include <carbon/io/JsonIO.h>
#include <carbon/io/Utils.h>

#include <filesystem>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

bool RigCalibrationDatabaseDescription::Load(const std::string& inputFile)
{
    std::string jsonString = TITAN_NAMESPACE::ReadFile(inputFile);

    const JsonElement json = ReadJson(jsonString);
    const std::string dataDescriptionDirectory = std::filesystem::absolute(std::filesystem::path(inputFile)).parent_path().string();

    auto makeAbsolute = [&](const std::string& filename)
        {
            if (std::filesystem::path(filename).is_relative())
            {
                return dataDescriptionDirectory + "/" + filename;
            }
            else
            {
                return filename;
            }
        };

    if (json.Contains("identity_model_name"))
    {
        m_loadedIdentityModelName = json["identity_model_name"].String();
    }
    else
    {
        LOG_INFO("Pca model database description does not contain identity_model_name.");
        return false;
    }

    if (json.Contains("skinning_model_name"))
    {
        m_skinningModelName = json["skinning_model_name"].String();
    }
    else
    {
        LOG_INFO("Pca model database description does not contain skinning_model_name.");
    }

    if (json.Contains("expression_models"))
    {
        const JsonElement &jExpressions = json["expression_models"];
        for (auto &&[expressionName, expressionPath] : jExpressions.Map())
        {
            m_loadedModelNames.push_back(expressionName);
            m_loadedModelPaths.push_back(makeAbsolute(expressionPath.String()));
        }
    }
    else
    {
        LOG_INFO("Pca model database description does not contain expression_models.");
        return false;
    }

    const auto neutralNameIt = std::find(m_loadedModelNames.begin(), m_loadedModelNames.end(), m_loadedIdentityModelName);
    if (neutralNameIt == m_loadedModelNames.end())
    {
        LOG_INFO("expression_models do not contain {}", m_loadedIdentityModelName);
        return false;
    }

    if (!m_skinningModelName.empty())
    {
        const auto skinningNameIt = std::find(m_loadedModelNames.begin(), m_loadedModelNames.end(), m_skinningModelName);
        if (skinningNameIt == m_loadedModelNames.end())
        {
            LOG_INFO("expression_models do not contain {}", m_skinningModelName);
            return false;
        }
    }

    if (json.Contains("genecode"))
    {
        m_geneCodeMatrixPath = makeAbsolute(json["genecode"].String());
    }
    else
    {
        LOG_INFO("Pca model database description does not contain genecode.");
        return false;
    }

    if (json.Contains("archetype"))
    {
        m_archetypeDnaPath = makeAbsolute(json["archetype"].String());
    }
    else
    {
        LOG_INFO("Pca model database description does not contain genecode.");
        return false;
    }

    if (json.Contains("rdf"))
    {
        m_rigDefinitionPath = makeAbsolute(json["rdf"].String());
    }
    else
    {
        LOG_INFO("Pca model database description does not contain genecode.");
        return false;
    }

    if (json.Contains("calibration_configuration"))
    {
        m_calibrationConfigurationFile = makeAbsolute(json["calibration_configuration"].String());
    }
    else
    {
        LOG_INFO("Pca model database description does not contain calibration_configuration.");
    }

    if (json.Contains("neutral_fitting_configuration"))
    {
        m_neutralFittingConfigurationFile = makeAbsolute(json["neutral_fitting_configuration"].String());
    }
    else
    {
        LOG_INFO("Pca model database description does not contain neutral_fitting_configuration.");
    }

    return true;
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
