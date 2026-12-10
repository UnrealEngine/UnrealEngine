// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if defined(TITAN_WITH_AUTORIGGING) && TITAN_WITH_AUTORIGGING

#include <rigcalibration/HighFrequencyDatabaseDescription.h>
#include <carbon/io/JsonIO.h>
#include <carbon/io/Utils.h>
#include <resourceloader/MetaHumanFileResourceLoader.h>

#include <filesystem>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

bool HighFrequencyDatabaseDescription::Load(const std::string& inputFile)
{
    std::string jsonString = FMetaHumanFileResourceLoader::ReadTextFile(inputFile);

    const JsonElement json = ReadJson(jsonString);
    // the directory, read as UTF-8 as the resource loader reads paths ("." for a bare file name: the resolver makes the
    // base absolute, and absolute("") throws with libstdc++)
    const std::filesystem::path descriptionPath(reinterpret_cast<const char8_t*>(inputFile.c_str()));
    const std::u8string descriptionDirectoryUtf8 = descriptionPath.has_parent_path() ? descriptionPath.parent_path().u8string() : std::u8string(u8".");
    const std::string dataDescriptionDirectory(descriptionDirectoryUtf8.begin(), descriptionDirectoryUtf8.end());

    // absolute names too, which a host loader may map (e.g. a plugin's logical Content path); the default resolver keeps
    // them as they are. A host resolver returns nothing for a name it cannot resolve (e.g. outside its mounts), which
    // fails here, naming it, rather than as an empty path when the DNA is requested.
    auto makeAbsolute = [&](const std::string& filename)
        {
            std::string resolved = FMetaHumanFileResourceLoader::GetResolvedPathForFile(dataDescriptionDirectory, filename);
            if (resolved.empty())
            {
                CARBON_CRITICAL("high frequency database description {}: cannot resolve the path \"{}\"", inputFile, filename);
            }
            return resolved;
        };


    if (!json.Contains("hf_dnas"))
    {
        LOG_ERROR("High frequency database description does not contain hf_dnas.");
        return false;
    }

    auto readList = [&](const JsonElement& array, std::vector<std::string>& out)
        {
            for (auto&& item : array.Array())
            {
                out.push_back(makeAbsolute(item.Get<std::string>()));
            }
        };

    readList(json["hf_dnas"], m_orderedHfDnaPaths[0]);

    // The joints-only set is a NEW sibling key rather than a change to the shape of "hf_dnas", so that a
    // database carrying it still loads in an older binary: unknown keys are ignored, and the full set is
    // read exactly as before. That lets the data and the binary roll out independently.
    if (json.Contains("hf_dnas_joints_only"))
    {
        readList(json["hf_dnas_joints_only"], m_orderedHfDnaPaths[1]);

        // The index selects the character, so a caller asking for id N must get the same person from
        // either list. Differing lengths mean they cannot correspond, and silently using the shorter one
        // would produce a plausible rig built from the wrong face.
        if (m_orderedHfDnaPaths[1].size() != m_orderedHfDnaPaths[0].size())
        {
            LOG_ERROR("High frequency database description lists {} joints-only DNAs but {} full DNAs. "
                      "The index selects the character, so the two lists must correspond one to one.",
                      m_orderedHfDnaPaths[1].size(),
                      m_orderedHfDnaPaths[0].size());
            return false;
        }
    }

    return true;
}

const std::vector<std::string>& HighFrequencyDatabaseDescription::GetOrderedHighFrequencyDnaPaths(bool withBlendshapes) const
{
    return m_orderedHfDnaPaths[withBlendshapes ? 0 : 1];
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)

#endif // TITAN_WITH_AUTORIGGING
