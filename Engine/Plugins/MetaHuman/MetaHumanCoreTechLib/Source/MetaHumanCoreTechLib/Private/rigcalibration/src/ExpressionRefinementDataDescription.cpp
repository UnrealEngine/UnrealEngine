// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if defined(TITAN_WITH_AUTORIGGING) && TITAN_WITH_AUTORIGGING

#include <rigcalibration/ExpressionRefinementDataDescription.h>
#include <carbon/io/JsonIO.h>
#include <carbon/io/Utils.h>
#include <resourceloader/MetaHumanFileResourceLoader.h>

#include <filesystem>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

bool ExpressionRefinementDataDescription::Load(const std::string& inputFile)
{
    std::string jsonString = FMetaHumanFileResourceLoader::ReadTextFile(inputFile);

    const JsonElement json = ReadJson(jsonString);

    // The checks below read these, so a second Load must not see the first one's values.
    m_eyeLipsClosureConfigPath.clear();
    m_closures.reset();
    m_collisions.reset();
    m_templateConstraints.reset();
    m_jointFitting = JointFittingDescription {};

    // the directory, read as UTF-8 as the resource loader reads paths ("." for a bare file name: the resolver makes the
    // base absolute, and absolute("") throws with libstdc++)
    const std::filesystem::path descriptionPath(reinterpret_cast<const char8_t*>(inputFile.c_str()));
    const std::u8string descriptionDirectoryUtf8 = descriptionPath.has_parent_path() ? descriptionPath.parent_path().u8string() : std::u8string(u8".");
    const std::string dataDescriptionDirectory(descriptionDirectoryUtf8.begin(), descriptionDirectoryUtf8.end());

    // An empty name stays empty, so the missing-file checks below still see it (resolved, it would be the directory).
    // Every other name goes through the resolver, absolute ones too, which a host loader may map (e.g. a plugin's
    // logical Content path); the default resolver keeps them as they are. A host resolver returns nothing for a name it
    // cannot resolve (e.g. outside its mounts), which fails here, naming it, rather than as a missing file.
    auto makeAbsolute = [&](const std::string& filename)
        {
            if (filename.empty())
            {
                return filename;
            }
            std::string resolved = FMetaHumanFileResourceLoader::GetResolvedPathForFile(dataDescriptionDirectory, filename);
            if (resolved.empty())
            {
                CARBON_CRITICAL("expression refinement data description {}: cannot resolve the path \"{}\"", inputFile, filename);
            }
            return resolved;
        };

    if (json.Contains("up_vector"))
    {
        m_upVector = json["up_vector"].Get<std::tuple<float,float,float>>();
    }
    else
    {
        m_upVector = std::make_tuple(0.0f, 1.0f, 0.0f);
        LOG_INFO("No up_vector set, using default.");
    }

    if (json.Contains("joint_optimization_mask"))
    {
        const std::string maskName = json["joint_optimization_mask"]["mask_name"].String();
        const std::string meshName = json["joint_optimization_mask"]["mesh_name"].String();
        m_jointOptimizationMaskAndMeshName = std::make_pair(maskName, meshName);
    }
    else
    {
        LOG_ERROR("No m_jointOptimizationMaskName set");
        return false;
    }

    if (json.Contains("zippers"))
    {
        m_eyeLipsClosureConfigPath = makeAbsolute(json["zippers"].String());
    }

    auto readConfigurationSection = [&](const JsonElement& entry) -> std::optional<ConfigurationSectionDescription>
        {
            if (!entry.Contains("configuration"))
            {
                return std::nullopt;
            }
            const JsonElement& configuration = entry["configuration"];
            return ConfigurationSectionDescription { makeAbsolute(configuration["file"].String()), configuration["section"].String() };
        };
    auto readNames = [](const JsonElement& entry)
        {
            std::vector<std::string> names;
            if (entry.Contains("expressions"))
            {
                for (const auto& item : entry["expressions"].Array())
                {
                    names.push_back(item.String());
                }
            }
            return names;
        };

    auto readJointFitting = [](const JsonElement& item)
        {
            JointFittingDescription jointFitting;
            if (item.Contains("fix_rotation")) { jointFitting.fixRotation = item["fix_rotation"].Boolean(); }
            if (item.Contains("fix_translation")) { jointFitting.fixTranslation = item["fix_translation"].Boolean(); }
            if (item.Contains("rotation_regularization")) { jointFitting.rotationRegularization = item["rotation_regularization"].Get<float>(); }
            if (item.Contains("translation_regularization")) { jointFitting.translationRegularization = item["translation_regularization"].Get<float>(); }
            if (item.Contains("iterations")) { jointFitting.iterations = item["iterations"].Get<int>(); }
            if (item.Contains("strain_weight")) { jointFitting.strainWeight = item["strain_weight"].Get<float>(); }
            if (item.Contains("bending_weight")) { jointFitting.bendingWeight = item["bending_weight"].Get<float>(); }
            return jointFitting;
        };

    auto validJointFitting = [](const JointFittingDescription& jointFitting, const std::string& owner)
        {
            if (jointFitting.iterations && *jointFitting.iterations < 0)
            {
                LOG_ERROR("{}: joint_fitting iterations must not be negative.", owner);
                return false;
            }
            return true;
        };

    if (json.Contains("closures"))
    {
        std::vector<ClosureDescription> closures;
        for (const auto& item : json["closures"].Array())
        {
            ClosureDescription closure;
            closure.name = item["name"].String();
            closure.zippersFile = item.Contains("zippers_file") ? makeAbsolute(item["zippers_file"].String()) : m_eyeLipsClosureConfigPath;
            if (closure.zippersFile.empty())
            {
                LOG_ERROR("Refinement closure '{}' has no zippers_file and the description has no zippers file.", closure.name);
                return false;
            }
            for (const auto& zipper : item["zippers"].Array())
            {
                closure.zippers.push_back({ zipper["name"].String(), zipper["lower"].String(), zipper["upper"].String() });
            }
            closure.configuration = readConfigurationSection(item);
            if (item.Contains("joint_fitting_iterations"))
            {
                closure.jointFittingIterations = item["joint_fitting_iterations"].Get<int>();
                if (*closure.jointFittingIterations < 0)
                {
                    LOG_ERROR("Refinement closure '{}': joint_fitting_iterations must not be negative.", closure.name);
                    return false;
                }
            }
            if (item.Contains("joint_fitting"))
            {
                closure.jointFitting = readJointFitting(item["joint_fitting"]);
                if (!validJointFitting(closure.jointFitting, "Refinement closure '" + closure.name + "'"))
                {
                    return false;
                }
            }
            closure.expressions = readNames(item);
            closures.push_back(closure);
        }
        m_closures = closures;
    }

    if (json.Contains("collisions"))
    {
        std::vector<CollisionDescription> collisions;
        for (const auto& item : json["collisions"].Array())
        {
            CollisionDescription collision;
            collision.name = item["name"].String();
            for (const auto& pair : item["pairs"].Array())
            {
                collision.pairs.push_back({ pair["sourceMeshName"].String(),
                                            pair["targetMeshName"].String(),
                                            pair["sourceMaskName"].String(),
                                            pair["targetMaskName"].String(),
                                            pair["isSelfCollision"].Boolean() });
            }
            collision.configuration = readConfigurationSection(item);
            collision.expressions = readNames(item);
            collisions.push_back(collision);
        }
        m_collisions = collisions;
    }

    if (json.Contains("joint_fitting"))
    {
        m_jointFitting = readJointFitting(json["joint_fitting"]);
        if (!validJointFitting(m_jointFitting, "Refinement description"))
        {
            return false;
        }
    }

    if (json.Contains("template_constraints"))
    {
        const JsonElement& item = json["template_constraints"];
        m_templateConstraints = TemplateConstraintsDescription { readConfigurationSection(item), readNames(item) };
    }

    // The old keys are needed only for the lists the description does not give in the new format.
    if (json.Contains("expression_dependency"))
    {
        m_expressionDependencyPath = makeAbsolute(json["expression_dependency"].String());
    }
    else if (!(m_closures && m_collisions && m_templateConstraints))
    {
        LOG_INFO("Pca model database description does not contain expression_dependency.");
        return false;
    }

    if (!m_closures && m_eyeLipsClosureConfigPath.empty())
    {
        LOG_INFO("Pca model database description has neither closures nor zippers.");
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

    if (json.Contains("ignore_blendshapes"))
    {
        m_ignoreBlendshapes = json["ignore_blendshapes"].Boolean();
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
    else if (!m_collisions)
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
            m_fixedJoints[expressionName] = std::make_pair(sourceExpressionName, jointNames);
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

#endif // TITAN_WITH_AUTORIGGING
