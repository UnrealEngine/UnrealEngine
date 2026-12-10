// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <bodyshapeeditor/ControlSelector.h>

#include <carbon/common/Log.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

const char* ControlKindName(ControlKind k)
{
    switch (k)
    {
        case ControlKind::Any:    return "any";
        case ControlKind::Global: return "global";
        case ControlKind::Local:  return "local";
        case ControlKind::Pose:   return "pose";
        default:                  return "unknown";
    }
}

ControlKind ControlKindFromName(const std::string& s)
{
    if (s == "global") return ControlKind::Global;
    if (s == "local")  return ControlKind::Local;
    if (s == "pose")   return ControlKind::Pose;
    if (s == "any" || s.empty()) return ControlKind::Any;
    return ControlKind::Unknown;
}

namespace {

//! Trailing "_<int>" of `s`, or -1; `stem` receives `s` without that suffix.
int SplitTrailingIndex(const std::string& s, std::string& stem)
{
    const std::size_t us = s.rfind('_');
    if (us == std::string::npos || us + 1 >= s.size()) { stem = s; return -1; }
    for (std::size_t i = us + 1; i < s.size(); ++i)
        if (s[i] < '0' || s[i] > '9') { stem = s; return -1; }
    // All digits, but an unbounded run of them overflows int and makes std::stoi throw
    // out_of_range. Anything that long is not a control index, so treat it as no suffix.
    constexpr std::size_t kMaxIndexDigits = 9;   // 999999999 fits in int
    if (s.size() - (us + 1) > kMaxIndexDigits) { stem = s; return -1; }
    stem = s.substr(0, us);
    return std::stoi(s.substr(us + 1));
}

}   // namespace

ControlInfo ClassifyControl(const std::string& name)
{
    ControlInfo out;
    // Order and the use of find() mirror BodyShapeEditor's own if/else chain.
    if (name.find("global_") != std::string::npos)
    {
        out.kind = ControlKind::Global;
        std::string stem;
        out.mode = SplitTrailingIndex(name, stem);
    }
    else if (const std::size_t lp = name.find("local_"); lp != std::string::npos)
    {
        out.kind = ControlKind::Local;
        std::string stem;
        out.mode = SplitTrailingIndex(name.substr(lp + 6), stem);   // "face_nose_4" -> "face_nose", 4
        out.part = stem;
    }
    else if (const std::size_t pp = name.find("pose_"); pp != std::string::npos)
    {
        out.kind = ControlKind::Pose;
        out.part = name.substr(pp + 5);
    }
    return out;
}

bool GlobMatch(const std::string& pattern, const std::string& text)
{
    // Iterative with backtracking: no recursion, no allocation.
    std::size_t p = 0, t = 0, star = std::string::npos, mark = 0;
    while (t < text.size())
    {
        if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) { ++p; ++t; }
        else if (p < pattern.size() && pattern[p] == '*') { star = p++; mark = t; }
        else if (star != std::string::npos) { p = star + 1; t = ++mark; }
        else return false;
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

bool ControlRule::Matches(const std::string& name, const ControlInfo& info) const
{
    if (kind != ControlKind::Any && info.kind != kind) return false;

    if (!parts.empty())
    {
        bool any = false;
        for (const auto& g : parts)
            if (GlobMatch(g, info.part)) { any = true; break; }
        if (!any) return false;
    }

    // A mode range only constrains controls that actually carry a mode index.
    if (modeMin >= 0 || modeMax >= 0)
    {
        if (info.mode < 0) return false;
        if (modeMin >= 0 && info.mode < modeMin) return false;
        if (modeMax >= 0 && info.mode > modeMax) return false;
    }

    if (!match.empty() && !GlobMatch(match, name)) return false;
    return true;
}

ControlResolve ResolveControlRules(const std::vector<ControlRule>& rules,
                                   const std::vector<std::string>& controlNames)
{
    ControlResolve out;
    out.perRuleCount.assign(rules.size(), 0);
    if (rules.empty()) return out;

    for (int i = 0; i < (int)controlNames.size(); ++i)
    {
        const ControlInfo info = ClassifyControl(controlNames[(std::size_t)i]);
        if (info.kind == ControlKind::Unknown) { ++out.unknownControls; }

        bool hit = false;
        for (std::size_t r = 0; r < rules.size(); ++r)
        {
            if (!rules[r].Matches(controlNames[(std::size_t)i], info)) continue;
            ++out.perRuleCount[r];
            hit = true;   // keep counting the other rules so per-rule stats stay honest
        }
        if (hit) out.indices.push_back(i);
    }
    return out;
}

std::vector<int> LockedForRules(const std::map<std::string, std::vector<ControlRule>>& groups,
                                const std::vector<std::string>& activeGroups,
                                const std::vector<std::string>& controlNames,
                                std::vector<std::string>* missing)
{
    // No active groups means nothing is pinned, so nothing is locked.
    if (activeGroups.empty() || controlNames.empty()) return {};

    std::vector<bool> free_(controlNames.size(), false);
    for (const auto& g : activeGroups)
    {
        auto it = groups.find(g);
        if (it == groups.end())
        {
            if (missing) missing->push_back(g);
            LOG_WARNING("ControlSelector: active group '{}' not found", g);
            continue;
        }
        const ControlResolve res = ResolveControlRules(it->second, controlNames);
        for (std::size_t r = 0; r < res.perRuleCount.size(); ++r)
            if (res.perRuleCount[r] == 0)
                LOG_WARNING("ControlSelector: group '{}' rule {} matched 0 controls", g, (int)r);
        if (res.indices.empty())
            LOG_WARNING("ControlSelector: group '{}' resolved to 0 controls", g);
        for (int idx : res.indices) free_[(std::size_t)idx] = true;
    }

    std::vector<int> locked;
    for (int i = 0; i < (int)controlNames.size(); ++i)
        if (!free_[(std::size_t)i]) locked.push_back(i);
    return locked;
}

std::vector<ControlRule> RulesFromControlNames(const std::vector<std::string>& names)
{
    std::vector<ControlRule> rules;
    rules.reserve(names.size());
    for (const auto& n : names) { ControlRule r; r.match = n; rules.push_back(std::move(r)); }
    return rules;
}

JsonElement ControlGroupRulesToJson(const std::map<std::string, std::vector<ControlRule>>& groups)
{
    JsonElement root(JsonElement::JsonType::Object);
    for (const auto& [name, rules] : groups)
    {
        JsonElement arr(JsonElement::JsonType::Array);
        for (const auto& r : rules)
        {
            JsonElement o(JsonElement::JsonType::Object);
            o.Insert("kind", JsonElement(std::string(ControlKindName(r.kind))));
            if (!r.parts.empty())
            {
                JsonElement ps(JsonElement::JsonType::Array);
                for (const auto& p : r.parts) ps.Append(JsonElement(p));
                o.Insert("parts", std::move(ps));
            }
            if (r.modeMin >= 0) o.Insert("modeMin", JsonElement(r.modeMin));
            if (r.modeMax >= 0) o.Insert("modeMax", JsonElement(r.modeMax));
            if (!r.match.empty()) o.Insert("match", JsonElement(r.match));
            arr.Append(std::move(o));
        }
        root.Insert(name, std::move(arr));
    }
    return root;
}

bool ControlGroupRulesFromJson(std::map<std::string, std::vector<ControlRule>>& groups, const JsonElement& json)
{
    if (!json.IsObject()) return false;
    for (const auto& [name, arr] : json.Map())
    {
        if (!arr.IsArray()) continue;
        std::vector<ControlRule> rules;
        for (const auto& o : arr.Array())
        {
            if (!o.IsObject()) continue;
            ControlRule r;
            if (o.Contains("kind") && o["kind"].IsString()) r.kind = ControlKindFromName(o["kind"].String());
            if (o.Contains("parts") && o["parts"].IsArray())
                for (const auto& p : o["parts"].Array())
                    if (p.IsString()) r.parts.push_back(p.String());
            if (o.Contains("modeMin")) r.modeMin = o["modeMin"].Value<int>();
            if (o.Contains("modeMax")) r.modeMax = o["modeMax"].Value<int>();
            if (o.Contains("match") && o["match"].IsString()) r.match = o["match"].String();
            rules.push_back(std::move(r));
        }
        groups[name] = std::move(rules);
    }
    return true;
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
