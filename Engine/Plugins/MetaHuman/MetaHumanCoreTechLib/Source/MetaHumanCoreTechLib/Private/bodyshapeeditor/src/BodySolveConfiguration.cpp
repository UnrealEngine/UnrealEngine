// Copyright Epic Games, Inc. All Rights Reserved.

#include <bodyshapeeditor/BodySolveConfiguration.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

BodySolveConfiguration::BodySolveConfiguration()
    : body(CreateBodySolveConfig())
    , face(CreateFaceSolveConfig())
    , refinement(CreateRefinementConfig())
{}

BodySolveConfiguration::BodySolveConfiguration(Configuration b, Configuration f, Configuration r)
    : body(std::move(b))
    , face(std::move(f))
    , refinement(std::move(r))
{}

Configuration CreateBodySolveConfig()
{
    return Configuration("BodySolve", {
        {"iterations",       ConfigurationParameter(38, 1, 100)},
        // ICP weight schedule
        {"icp",              ConfigurationParameter(7.611f, 0.0f, 100.0f)},
        {"icpEnd",           ConfigurationParameter(100.0f, 0.0f, 100.0f)},
        {"icpCurve",         ConfigurationParameter(1, 0, 3)},
        // ICP tolerance schedule
        {"icpTol",           ConfigurationParameter(30.0f, 0.0f, 30.0f)},
        {"icpTolEnd",        ConfigurationParameter(10.0f, 0.0f, 30.0f)},
        {"icpTolCurve",      ConfigurationParameter(1, 0, 3)},
        // Normal compatibility threshold schedule
        {"normalCompat",      ConfigurationParameter(0.92f, 0.0f, 1.0f)},
        {"normalCompatEnd",   ConfigurationParameter(0.92f, 0.0f, 1.0f)},
        {"normalCompatCurve", ConfigurationParameter(0, 0, 3)},
        // Keypoint weight schedule
        {"keypoint",         ConfigurationParameter(0.1f, 0.0f, 200.0f)},
        {"keypointEnd",      ConfigurationParameter(0.1f, 0.0f, 200.0f)},
        {"keypointCurve",    ConfigurationParameter(0, 0, 3)},
        // Landmark2D weight schedule
        {"landmark2D",       ConfigurationParameter(0.754f, 0.0f, 1.0f)},
        {"landmark2DEnd",    ConfigurationParameter(0.754f, 0.0f, 1.0f)},
        {"landmark2DCurve",  ConfigurationParameter(0, 0, 3)},
        // Joint2D weight schedule
        {"joint2D",          ConfigurationParameter(0.01f, 0.0f, 1.0f)},
        {"joint2DEnd",       ConfigurationParameter(0.01f, 0.0f, 1.0f)},
        {"joint2DCurve",     ConfigurationParameter(0, 0, 3)},
        // Regularization weight schedules
        {"regGlobal",        ConfigurationParameter(0.682f, 0.0f, 10.0f)},
        {"regGlobalEnd",     ConfigurationParameter(0.671f, 0.0f, 10.0f)},
        {"regGlobalCurve",   ConfigurationParameter(2, 0, 3)},
        {"regLocal",         ConfigurationParameter(0.517f, 0.0f, 10.0f)},
        {"regLocalEnd",      ConfigurationParameter(0.299f, 0.0f, 10.0f)},
        {"regLocalCurve",    ConfigurationParameter(2, 0, 3)},
        {"regProportions",   ConfigurationParameter(0.517f, 0.0f, 10.0f)},
        {"regProportionsEnd",ConfigurationParameter(0.517f, 0.0f, 10.0f)},
        {"regProportionsCurve", ConfigurationParameter(0, 0, 3)},
        {"regPose",          ConfigurationParameter(2.238f, 0.0f, 10.0f)},
        {"regPoseEnd",       ConfigurationParameter(0.895f, 0.0f, 10.0f)},
        {"regPoseCurve",     ConfigurationParameter(2, 0, 3)},
        {"curveResampling",  ConfigurationParameter(5, 1, 10)},
        {"symmetry",         ConfigurationParameter(false)},
        {"logCostBreakdown", ConfigurationParameter(false)},
        // Neck seam blending
        {"seamLaplacian",    ConfigurationParameter(5.0f, 0.0f, 50.0f)},
        {"seamRings",        ConfigurationParameter(4, 0, 20)},
        {"seamIterations",   ConfigurationParameter(3, 0, 20)},
    });
}

Configuration CreateFaceSolveConfig()
{
    return Configuration("FaceSolve", {
        {"iterations",       ConfigurationParameter(3, 1, 20)},
        // ICP weight schedule
        {"icp",              ConfigurationParameter(0.008f, 0.0f, 100.0f)},
        {"icpEnd",           ConfigurationParameter(0.008f, 0.0f, 100.0f)},
        {"icpCurve",         ConfigurationParameter(0, 0, 3)},
        // ICP tolerance schedule
        {"icpTol",           ConfigurationParameter(30.0f, 0.0f, 30.0f)},
        {"icpTolEnd",        ConfigurationParameter(1.0f,  0.1f, 50.0f)},
        {"icpTolCurve",      ConfigurationParameter(1, 0, 3)},
        // Normal compatibility threshold schedule
        {"normalCompat",      ConfigurationParameter(0.8f, 0.0f, 1.0f)},
        {"normalCompatEnd",   ConfigurationParameter(0.8f, 0.0f, 1.0f)},
        {"normalCompatCurve", ConfigurationParameter(0, 0, 3)},
        // Keypoint weight schedule
        {"keypoint",         ConfigurationParameter(100.0f, 0.0f, 200.0f)},
        {"keypointEnd",      ConfigurationParameter(100.0f, 0.0f, 200.0f)},
        {"keypointCurve",    ConfigurationParameter(0, 0, 3)},
        // Landmark2D weight schedule
        {"landmark2D",       ConfigurationParameter(0.01f, 0.0f, 1.0f)},
        {"landmark2DEnd",    ConfigurationParameter(0.01f, 0.0f, 1.0f)},
        {"landmark2DCurve",  ConfigurationParameter(0, 0, 3)},
        // Regularization
        {"modelRegularization",    ConfigurationParameter(100.0f, 0.001f, 1000.0f)},
        {"modelRegularizationEnd", ConfigurationParameter(100.0f, 0.001f, 1000.0f)},
        {"modelRegularizationCurve", ConfigurationParameter(0, 0, 3)},
        {"patchSmoothness",        ConfigurationParameter(1.0f, 0.001f, 10.0f)},
        {"patchSmoothnessEnd",     ConfigurationParameter(1.0f, 0.001f, 10.0f)},
        {"patchSmoothnessCurve",   ConfigurationParameter(0, 0, 3)},
        {"lmDamping",        ConfigurationParameter(0.01f, 0.001f, 10.0f)},
        {"curveResampling",  ConfigurationParameter(5, 1, 10)},
        {"logCostBreakdown", ConfigurationParameter(false)},
        // Neck seam blending
        {"seamLaplacian",    ConfigurationParameter(5.0f, 0.0f, 50.0f)},
        {"seamRings",        ConfigurationParameter(4, 0, 20)},
        {"seamIterations",   ConfigurationParameter(3, 0, 20)},
    });
}

Configuration CreateRefinementConfig()
{
    return Configuration("Refinement", {
        {"iterations",       ConfigurationParameter(2, 0, 20)},
        // Constraints
        {"vertexWeight",     ConfigurationParameter(0.5f, 0.0f, 2.0f)},
        {"keypoint",         ConfigurationParameter(0.0f, 0.0f, 200.0f)},
        {"landmark2D",       ConfigurationParameter(0.0f, 0.0f, 1.0f)},
        // Regularization
        {"laplacian",        ConfigurationParameter(0.8f, 0.0f, 5.0f)},
        {"bending",          ConfigurationParameter(0.0f, 0.0f, 2.0f)},
        {"strain",           ConfigurationParameter(0.053f, 0.0f, 2.0f)},
        {"vertexOffsetReg",  ConfigurationParameter(0.0f, 0.0f, 1.0f)},
        {"vertexReg",        ConfigurationParameter(1e-4f, 1e-6f, 1e-1f)},
        {"anchorUnmasked",   ConfigurationParameter(0.0f, 0.0f, 10.0f)},
        {"icpTol",           ConfigurationParameter(0.0f, 0.0f, 30.0f)},
    });
}

JsonElement ControlGroupsToJson(const std::map<std::string, std::vector<int>>& groups)
{
    JsonElement result(JsonElement::JsonType::Object);
    for (const auto& [name, indices] : groups)
    {
        JsonElement arr(JsonElement::JsonType::Array);
        for (int idx : indices) arr.Append(JsonElement(idx));
        result.Insert(name, std::move(arr));
    }
    return result;
}

bool ControlGroupsFromJson(std::map<std::string, std::vector<int>>& groups, const JsonElement& json)
{
    if (!json.IsObject()) return false;
    for (const auto& [name, arr] : json.Map())
    {
        if (!arr.IsArray()) continue;
        std::vector<int> indices;
        for (const auto& idx : arr.Array())
            indices.push_back(idx.Get<int>());
        groups[name] = std::move(indices);
    }
    return true;
}


JsonElement SolveConfigurationToJson(const BodySolveConfiguration& cfg)
{
    JsonElement j(JsonElement::JsonType::Object);
    j.Insert("body", cfg.body.ToJson());
    j.Insert("face", cfg.face.ToJson());
    j.Insert("refinement", cfg.refinement.ToJson());
    return j;
}

bool SolveConfigurationFromJson(BodySolveConfiguration& cfg, const JsonElement& json)
{
    if (!json.IsObject()) return false;
    std::vector<std::string> unused, unknown;
    if (json.Contains("body")) cfg.body.FromJson(json["body"], unused, unknown);
    if (json.Contains("face")) cfg.face.FromJson(json["face"], unused, unknown);
    if (json.Contains("refinement")) cfg.refinement.FromJson(json["refinement"], unused, unknown);
    return true;
}

JsonElement PipelineToJson(const std::vector<SolveStep>& steps)
{
    JsonElement arr(JsonElement::JsonType::Array);
    for (const auto& step : steps)
    {
        JsonElement s(JsonElement::JsonType::Object);
        s.Insert("name", JsonElement(step.name));
        s.Insert("config", JsonElement(step.configPreset));
        s.Insert("enabled", JsonElement(step.enabled));
        s.Insert("runScale", JsonElement(step.runScale));
        s.Insert("runBody", JsonElement(step.runBody));
        s.Insert("runFace", JsonElement(step.runFace));
        s.Insert("runRefine", JsonElement(step.runRefine));
        if (!step.maskName.empty())
            s.Insert("maskName", JsonElement(step.maskName));
        if (!step.targetMeshName.empty())
            s.Insert("targetMesh", JsonElement(step.targetMeshName));
        JsonElement cgroups(JsonElement::JsonType::Array);
        for (const auto& c : step.controlGroupNames) cgroups.Append(JsonElement(c));
        s.Insert("controlGroups", std::move(cgroups));
        if (!step.initialControls.empty())
        {
            JsonElement controls(JsonElement::JsonType::Object);
            for (const auto& [name, value] : step.initialControls)
                controls.Insert(name, JsonElement(static_cast<double>(value)));
            s.Insert("initialControls", std::move(controls));
        }
        arr.Append(std::move(s));
    }
    return arr;
}

bool PipelineFromJson(std::vector<SolveStep>& steps, const JsonElement& json)
{
    if (!json.IsArray()) return false;
    steps.clear();
    for (const auto& s : json.Array())
    {
        SolveStep step;
        if (s.Contains("name")) step.name = s["name"].String();
        if (s.Contains("config")) step.configPreset = s["config"].String();
        if (s.Contains("enabled")) step.enabled = s["enabled"].Boolean();
        if (s.Contains("runScale")) step.runScale = s["runScale"].Boolean();
        if (s.Contains("runBody")) step.runBody = s["runBody"].Boolean();
        if (s.Contains("runFace")) step.runFace = s["runFace"].Boolean();
        if (s.Contains("runRefine")) step.runRefine = s["runRefine"].Boolean();
        if (s.Contains("maskName") && !s["maskName"].String().empty())
            step.maskName = s["maskName"].String();
        else if (s.Contains("masks") && s["masks"].IsArray() && !s["masks"].Array().empty())
        {
            const auto& masksArray = s["masks"].Array();
            step.maskName = masksArray[0].String();
            if (masksArray.size() > 1)
                LOG_WARNING("Step had {} masks in old format; only '{}' is kept (single-mask refactor)", masksArray.size(), step.maskName);
        }
        if (s.Contains("targetMesh") && !s["targetMesh"].String().empty())
            step.targetMeshName = s["targetMesh"].String();
        if (s.Contains("controlGroups") && s["controlGroups"].IsArray())
            for (const auto& c : s["controlGroups"].Array()) step.controlGroupNames.push_back(c.String());
        if (s.Contains("initialControls") && s["initialControls"].IsObject())
            for (const auto& [name, val] : s["initialControls"].Map())
                step.initialControls[name] = val.Get<float>();
        steps.push_back(std::move(step));
    }
    return true;
}

JsonElement PipelinePresetsToJson(const std::map<std::string, std::vector<SolveStep>>& pipelines)
{
    JsonElement result(JsonElement::JsonType::Object);
    for (const auto& [name, steps] : pipelines)
        result.Insert(name, PipelineToJson(steps));
    return result;
}

bool PipelinePresetsFromJson(std::map<std::string, std::vector<SolveStep>>& pipelines, const JsonElement& json)
{
    if (!json.IsObject()) return false;
    for (const auto& [name, stepsJson] : json.Map())
    {
        std::vector<SolveStep> steps;
        if (PipelineFromJson(steps, stepsJson))
            pipelines[name] = std::move(steps);
    }
    return true;
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
