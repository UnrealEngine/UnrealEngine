// Copyright Epic Games, Inc. All Rights Reserved.

#include <nrr/utils/ExpressionRefinementDataDescription.h>
#include <carbon/io/JsonIO.h>
#include <carbon/io/Utils.h>

#include <filesystem>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

bool ExpressionRefinementDataDescription::Load(const std::string& inputFile)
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

    if (json.Contains("up_vector"))
    {
        m_upVector = json["up_vector"].Get<std::tuple<float,float,float>>();
    }
    else
    {
        m_upVector = std::make_tuple(0.0f, 1.0f, 0.0f);
        LOG_WARNING("No up_vector set, using default.");
    }

    if (json.Contains("joint_optimization_mask"))
    {
        const std::string maskName = json["joint_optimization_mask"]["mask_name"].String();
        const std::string meshName = json["joint_optimization_mask"]["mesh_name"].String();
        m_jointOptimizationMaskAndMeshName = std::make_pair(maskName, meshName);
    }
    else
    {
        LOG_WARNING("No m_jointOptimizationMaskName set");
        return false;
    }

    if (json.Contains("expression_dependency"))
    {
        m_expressionDependencyPath = makeAbsolute(json["expression_dependency"].String());
    }
    else
    {
        LOG_INFO("Pca model database description does not contain expression_dependency.");
        return false;
    }

    if (json.Contains("template_dna"))
    {
        m_templateDnaFilename = makeAbsolute(json["template_dna"].String());
    }
    else
    {
        LOG_INFO("Pca model database description does not contain template_dna.");
        return false;
    }

    if (json.Contains("zippers"))
    {
        m_eyeLipsClosureConfigPath = makeAbsolute(json["zippers"].String());
    }
    else
    {
        LOG_INFO("Pca model database description does not contain lips_eye_closure_config.");
        return false;
    }

    if (json.Contains("ignore_blendshapes"))
    {
        m_ignoreBlendshapes = json["ignore_blendshapes"].Boolean();
    }
    else
    {
        LOG_INFO("Pca model database description does not contain ignore_blendshapes.");
    }

    if (json.Contains("refinement_masks"))
    {
        const JsonElement& jMasks = json["refinement_masks"];
        for (auto&& [maskName, maskPath] : jMasks.Map())
        {
            m_refinementMasks[maskName] = makeAbsolute(maskPath.String());
        }
    }
    else
    {
        LOG_INFO("Pca model database description does not contain refinement_masks.");
        return false;
    }

    if (json.Contains("collision_settings"))
    {
        for (auto& item : json["collision_settings"].Array())
        {
            auto sourceMeshName = item["sourceMeshName"].Get<std::string>();
            auto targetMeshName = item["targetMeshName"].Get<std::string>();
            auto sourceMaskName = item["sourceMaskName"].Get<std::string>();
            auto targetMaskName = item["targetMaskName"].Get<std::string>();
            auto isSelfCollision = item["isSelfCollision"].Boolean();
            m_collisionData.push_back({ sourceMeshName, targetMeshName, sourceMaskName, targetMaskName, isSelfCollision });
        }
    }
    else
    {
        LOG_WARNING("Using default MH expression refinement collision settings..");
    }
    if (json.Contains("template_settings"))
    {
        for (auto& item : json["template_settings"].Array())
        {
            auto sourceMeshName = item["sourceMeshName"].Get<std::string>();
            auto targetMeshName = item["targetMeshName"].Get<std::string>();
            auto sourceMaskName = item["sourceMaskName"].Get<std::string>();
            auto targetMaskName = item["targetMaskName"].Get<std::string>();
            m_templateData.push_back({ sourceMeshName, targetMeshName, sourceMaskName, targetMaskName });
        }
    }
    else
    {
        LOG_WARNING("Using default MH expression refinement template settings..");
    }

    if (json.Contains("fixed_joints"))
    {
        const JsonElement& jFixedJoints = json["fixed_joints"];
        for (auto&& [expressionName, fixedJointsInfo] : jFixedJoints.Map())
        {
            const auto sourceExpressionName = fixedJointsInfo["source_name"].String();
            std::vector<std::string> jointNames;
            for (auto& item : fixedJointsInfo["joint_names"].Array())
            {
                auto jointName = item.Get<std::string>();
                jointNames.push_back(jointName);
            }
            m_fixedJoints[expressionName] = std::make_pair(expressionName, jointNames);
        }
    }
    else
    {
        LOG_ERROR("Refinement description does not contain fixed_joints.");
        return false;
    }

    if (json.Contains("template_configuration"))
    {
        const std::string file = makeAbsolute(json["template_configuration"].String());
        m_templateConfigurationFile = file;
    }

    if (json.Contains("collision_configuration"))
    {
        const std::string file = makeAbsolute(json["collision_configuration"].String());
        m_collisionConfigurationFile = file;
    }

    if (json.Contains("lips_closure_configuration"))
    {
        const std::string file = makeAbsolute(json["lips_closure_configuration"].String());
        m_lipsClosureConfigurationFile = file;
    }

    if (json.Contains("eyes_closure_configuration"))
    {
        const std::string file = makeAbsolute(json["eyes_closure_configuration"].String());
        m_eyeClosureConfigurationFile = file;
    }

    return true;
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
