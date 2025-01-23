// Copyright Epic Games, Inc. All Rights Reserved.

#include <nrr/utils/NeckDeformationDescription.h>
#include <carbon/io/JsonIO.h>
#include <carbon/io/Utils.h>

#include <filesystem>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

bool NeckDeformationDescription::Load(const std::string& inputFile)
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

    if (json.Contains("neck_deformations"))
    {
        const JsonElement& jsonNeckDefConfig = json["neck_deformations"];

        std::filesystem::path ref_dna = makeAbsolute(jsonNeckDefConfig["ref_dna"].String());
        if (std::filesystem::exists(ref_dna)) {
            m_refNeckDeformDna = ref_dna.string();
        }
        else {
            LOG_INFO("Ref dna path doesn't exist or is not valid: {}", ref_dna.string());
            return false;
        }
        
        std::filesystem::path ref_rdf = makeAbsolute(jsonNeckDefConfig["ref_rdf"].String());
        if (std::filesystem::exists(ref_rdf))
        {
            m_refRdf = ref_rdf.string();
        }
        else {
            LOG_INFO("Ref RDF file path doesn't exist or is not valid: {}", ref_rdf.string());
            return false;
        }

        if (jsonNeckDefConfig["joint_names"].Array().size() != 0) { 
            m_defaultJointNames.clear();

            for (const auto& item : jsonNeckDefConfig["joint_names"].Array()) {
                m_defaultJointNames.push_back(item.Get<std::string>());
            }
        }
    }
    else
    {
        LOG_INFO("Neck deformation configuration not found inside of the database description: {}", inputFile);
        return false;
    }

    return true;
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
