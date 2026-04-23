// Copyright Epic Games, Inc. All Rights Reserved.

#include <bodyshapeeditor/PipelineBundle.h>
#include <bodyshapeeditor/BodyShapeEditor.h>

#include <carbon/common/Log.h>
#include <carbon/io/JsonIO.h>
#include <carbon/io/Utils.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

namespace {

constexpr uint32_t kMaskMagic   = 0x31424C4D;  // 'MLB1' little-endian
constexpr uint32_t kMaskVersion = 1;

std::string MaskSidecarPath(const std::string& jsonPath)
{
    return std::filesystem::path(jsonPath).replace_extension(".masks.bin").string();
}

bool WriteMaskBinary(const std::string& path, const std::map<std::string, VertexWeights<float>>& masks)
{
#ifdef _MSC_VER
    FILE* f = nullptr; fopen_s(&f, path.c_str(), "wb");
#else
    FILE* f = std::fopen(path.c_str(), "wb");
#endif
    if (!f) { LOG_WARNING("PipelineBundle:WriteMaskBinary: cannot open {}", path); return false; }
    const uint32_t magic   = kMaskMagic;
    const uint32_t version = kMaskVersion;
    const uint32_t n       = static_cast<uint32_t>(masks.size());
    std::fwrite(&magic,   sizeof(uint32_t), 1, f);
    std::fwrite(&version, sizeof(uint32_t), 1, f);
    std::fwrite(&n,       sizeof(uint32_t), 1, f);
    for (const auto& [name, w] : masks)
    {
        const uint32_t nameLen = static_cast<uint32_t>(name.size());
        std::fwrite(&nameLen, sizeof(uint32_t), 1, f);
        if (nameLen) std::fwrite(name.data(), 1, nameLen, f);
        const uint32_t count = static_cast<uint32_t>(w.NumVertices());
        std::fwrite(&count, sizeof(uint32_t), 1, f);
        if (count) std::fwrite(w.Weights().data(), sizeof(float), count, f);
    }
    std::fclose(f);
    return true;
}

bool ReadMaskBinary(const std::string& path, std::map<std::string, VertexWeights<float>>& out)
{
#ifdef _MSC_VER
    FILE* f = nullptr; fopen_s(&f, path.c_str(), "rb");
#else
    FILE* f = std::fopen(path.c_str(), "rb");
#endif
    if (!f) return false;
    uint32_t magic = 0, version = 0, n = 0;
    if (std::fread(&magic,   sizeof(uint32_t), 1, f) != 1 ||
        std::fread(&version, sizeof(uint32_t), 1, f) != 1 ||
        std::fread(&n,       sizeof(uint32_t), 1, f) != 1 ||
        magic != kMaskMagic)
    {
        std::fclose(f);
        LOG_WARNING("PipelineBundle:ReadMaskBinary: bad header in {}", path);
        return false;
    }
    for (uint32_t i = 0; i < n; ++i)
    {
        uint32_t nameLen = 0;
        if (std::fread(&nameLen, sizeof(uint32_t), 1, f) != 1) { std::fclose(f); return false; }
        std::string name(nameLen, '\0');
        if (nameLen && std::fread(name.data(), 1, nameLen, f) != nameLen) { std::fclose(f); return false; }
        uint32_t count = 0;
        if (std::fread(&count, sizeof(uint32_t), 1, f) != 1) { std::fclose(f); return false; }
        Eigen::VectorXf weights(count);
        if (count && std::fread(weights.data(), sizeof(float), count, f) != count) { std::fclose(f); return false; }
        out[name] = VertexWeights<float>(weights);
    }
    std::fclose(f);
    LOG_INFO("PipelineBundle:ReadMaskBinary: read {} masks from {} (version {})", (int)n, path, (int)version);
    return true;
}

// Pad smaller-than-target masks (e.g. head-only weights) up to the canonical
// body vertex count so Combine at solve time can union masks that originate
// from different meshes without hitting Eigen size-mismatch errors.
VertexWeights<float> PadToFull(VertexWeights<float> w, int fullN)
{
    if (fullN <= 0 || w.NumVertices() >= fullN) return w;
    Eigen::VectorXf padded = Eigen::VectorXf::Zero(fullN);
    padded.head(w.NumVertices()) = w.Weights();
    return VertexWeights<float>(padded);
}

int DeriveVertexCount(const BodyShapeEditor* bse)
{
    if (!bse) return 0;
    const auto partNames = bse->GetPartWeightNames();
    int maxN = 0;
    for (const auto& n : partNames)
        if (const auto* pw = bse->GetPartWeight(n))
            maxN = std::max(maxN, (int)pw->Weights().size());
    return maxN;
}

}  // namespace

bool SavePipelineBundle(const std::string& jsonPath, const PipelineBundle& bundle)
{
    if (jsonPath.empty()) return false;
    std::filesystem::create_directories(std::filesystem::path(jsonPath).parent_path());

    JsonElement root(JsonElement::JsonType::Object);

    // pipelines (new format: {active, pipelines: {presets via StepToJson}})
    JsonElement pipelinesSection(JsonElement::JsonType::Object);
    pipelinesSection.Insert("active", JsonElement(bundle.activePipeline));
    pipelinesSection.Insert("pipelines", PipelinePresetsToJson(bundle.pipelines));
    root.Insert("pipelines", std::move(pipelinesSection));

    // controlGroups
    if (!bundle.controlGroups.empty())
        root.Insert("controlGroups", ControlGroupsToJson(bundle.controlGroups));

    // maskGroups (tiny metadata; actual weights go to sidecar)
    if (!bundle.maskGroups.empty())
    {
        JsonElement mg(JsonElement::JsonType::Object);
        for (const auto& [name, entries] : bundle.maskGroups)
        {
            JsonElement arr(JsonElement::JsonType::Array);
            for (const auto& e : entries) arr.Append(JsonElement(e));
            mg.Insert(name, std::move(arr));
        }
        root.Insert("maskGroups", std::move(mg));
    }

    // masks: binary sidecar by default; mark the storage in JSON so loaders know to look for it.
    if (!bundle.masks.empty())
    {
        WriteMaskBinary(MaskSidecarPath(jsonPath), bundle.masks);
        root.Insert("masksStorage", JsonElement(std::string("binary")));
    }

    WriteFile(jsonPath, WriteJson(root, 1));
    return true;
}

bool LoadPipelineBundle(const std::string& jsonPath, BodyShapeEditor* bse, PipelineBundle& bundle)
{
    bundle = PipelineBundle{};
    if (jsonPath.empty() || !std::filesystem::exists(jsonPath)) return false;

    const JsonElement root = ReadJson(ReadFile(jsonPath));
    if (!root.IsObject()) return false;

    // pipelines — accept both the titan_apps wrapper ({active, pipelines}) and a
    // flat shape where `pipelines` is directly the preset map.
    if (root.Contains("pipelines"))
    {
        const auto& p = root["pipelines"];
        if (p.IsObject() && p.Contains("pipelines"))
        {
            PipelinePresetsFromJson(bundle.pipelines, p["pipelines"]);
            if (p.Contains("active") && p["active"].IsString())
                bundle.activePipeline = p["active"].String();
        }
        else if (p.IsObject())
        {
            PipelinePresetsFromJson(bundle.pipelines, p);
        }
    }
    else if (root.Contains("stepPipelines"))
    {
        // Legacy scan-fitting migration path. Caller that needs the full legacy
        // migrator (config preset table, mask name list, etc.) should keep using
        // MigrateStepPipelinesJson; here we just pull the bare steps so the
        // bundle is usable.
        LOG_INFO("PipelineBundle:Load: encountered 'stepPipelines' (legacy) — skipping; use MigrateStepPipelinesJson if you need that format");
    }

    // controlGroups
    if (root.Contains("controlGroups") && root["controlGroups"].IsObject())
        ControlGroupsFromJson(bundle.controlGroups, root["controlGroups"]);

    // maskGroups (metadata)
    if (root.Contains("maskGroups") && root["maskGroups"].IsObject())
    {
        for (const auto& [name, arr] : root["maskGroups"].Map())
        {
            if (!arr.IsArray()) continue;
            std::vector<std::string> entries;
            for (const auto& e : arr.Array())
                if (e.IsString()) entries.push_back(e.String());
            bundle.maskGroups[name] = std::move(entries);
        }
    }

    // masks: prefer binary sidecar; fall back to JSON-embedded (legacy) if present.
    bool gotMasks = false;
    const std::string binPath = MaskSidecarPath(jsonPath);
    if (std::filesystem::exists(binPath))
        gotMasks = ReadMaskBinary(binPath, bundle.masks);

    if (!gotMasks)
    {
        const JsonElement* maskJson = nullptr;
        if (root.Contains("masks") && root["masks"].IsObject())           maskJson = &root["masks"];
        else if (root.Contains("externalMasks") && root["externalMasks"].IsObject())
                                                                          maskJson = &root["externalMasks"];
        if (maskJson)
        {
            const int numVerts = DeriveVertexCount(bse);
            for (const auto& [name, _] : maskJson->Map())
            {
                VertexWeights<float> vw;
                vw.Load(*maskJson, name, numVerts);
                bundle.masks[name] = std::move(vw);
            }
        }
    }

    // Ingest BSE part weights — mirrors MaskLibrary::AttachBSE on the app side
    // so a step's maskNames can reference part-weight names (e.g. "body",
    // "head") interchangeably with user-authored masks.
    if (bse)
    {
        const int fullN = DeriveVertexCount(bse);
        for (auto& [_, w] : bundle.masks)
            if ((int)w.NumVertices() < fullN)
                w = PadToFull(std::move(w), fullN);
        for (const auto& n : bse->GetPartWeightNames())
        {
            if (bundle.masks.count(n)) continue;  // user-authored mask wins
            if (const auto* pw = bse->GetPartWeight(n))
                bundle.masks[n] = PadToFull(*pw, fullN);
        }
    }

    LOG_INFO("PipelineBundle:Load: {} pipelines, {} controlGroups, {} masks, active='{}'",
             (int)bundle.pipelines.size(), (int)bundle.controlGroups.size(),
             (int)bundle.masks.size(), bundle.activePipeline);
    return true;
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
