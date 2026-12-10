// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Name-based GUI-control selection.
//
// Control groups used to be stored as raw GUI-control INDICES. Rebuild the model
// with different mode counts and every index shifts, so every saved group silently
// points at the wrong controls — a group authored against a 15-global-mode model
// held indices 675-746, which are simply out of range on a 72-mode model, and the
// solver would have happily locked the wrong things.
//
// A ControlRule instead selects controls by NAME, and is resolved against whatever
// model is actually loaded. Nothing durable stores an index.
//
// The naming vocabulary the body model emits (BodyShapeModelBuilder) is:
//
//   global_<n>                   identity, cross-region global PCA mode
//   local_<part>_<mode>          identity, per-region shape mode
//   pose_rigid_root.t{x,y,z}     pose (rigid) — root translation
//   pose_rigid_pelvis.r{x,y,z}   pose (rigid) — pelvis rotation
//   pose_<joint>.<dof>           pose
//
// There is no "proportions" kind: it was removed, and bone-length variation is now
// just another `local_` shape mode. `rigid` is a subset of `pose`, reachable as
// `pose_rigid_*`.
//
// ClassifyControl mirrors BodyShapeEditor's own prefix test (the if/else chain that
// fills globalIndices / localIndices / poseIndices) INCLUDING its use of find()
// rather than a prefix compare. Whatever BSE decides a control is, is what the
// solver acts on, so divergence here would be worse than the bug this replaces.

#pragma once

#include <carbon/Common.h>
#include <carbon/io/JsonIO.h>

#include <cstddef>
#include <map>
#include <string>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

enum class ControlKind : int
{
    Any = 0,      //!< in a rule: matches every kind
    Global,
    Local,
    Pose,
    Unknown,      //!< classification result only: BSE would CARBON_CRITICAL on this
};

const char* ControlKindName(ControlKind k);
ControlKind ControlKindFromName(const std::string& s);

struct ControlInfo
{
    ControlKind kind = ControlKind::Unknown;
    std::string part;        //!< local: region name ("face_nose"); pose: remainder ("rigid_root.tx")
    int         mode = -1;   //!< local/global: trailing mode index, else -1
};

//! Classify one GUI control name. Never throws; unrecognised names come back Unknown
//! so callers can report them instead of dying mid-solve.
ControlInfo ClassifyControl(const std::string& name);

//! Glob match supporting '*' (any run) and '?' (single char). Case-sensitive.
bool GlobMatch(const std::string& pattern, const std::string& text);

//! One selector. A control matches when EVERY populated field matches; empty /
//! defaulted fields are wildcards. A group is the UNION of its rules.
struct ControlRule
{
    ControlKind kind = ControlKind::Any;
    //! Globs against ControlInfo::part (local: region; pose: joint remainder). Empty = any.
    std::vector<std::string> parts;
    //! Inclusive mode-index range; -1/-1 = any. Applies to local/global modes.
    int modeMin = -1;
    int modeMax = -1;
    //! Glob against the FULL control name. Escape hatch for anything the structured
    //! fields can't express (e.g. "pose_rigid_*"). Empty = any.
    std::string match;

    bool Matches(const std::string& name, const ControlInfo& info) const;
};

//! Resolution result. `perRuleCount` is parallel to the rule list: a rule matching 0
//! controls is the signature of a stale or mistyped selector and must be surfaced,
//! not swallowed.
struct ControlResolve
{
    std::vector<int> indices;
    std::vector<int> perRuleCount;
    int unknownControls = 0;   //!< names that classified as Unknown
};

ControlResolve ResolveControlRules(const std::vector<ControlRule>& rules,
                                   const std::vector<std::string>& controlNames);

//! "Active groups" mean ONLY these controls may move, so the locked set is the
//! complement of their union. Groups absent from `groups` are reported by name in
//! `missing` rather than silently ignored.
std::vector<int> LockedForRules(const std::map<std::string, std::vector<ControlRule>>& groups,
                                const std::vector<std::string>& activeGroups,
                                const std::vector<std::string>& controlNames,
                                std::vector<std::string>* missing = nullptr);

//! Build rules that select exactly the given control names (one `match` rule each).
//! Lets a name-list authored in the UI persist as an index-free definition.
std::vector<ControlRule> RulesFromControlNames(const std::vector<std::string>& names);

JsonElement ControlGroupRulesToJson(const std::map<std::string, std::vector<ControlRule>>& groups);
bool ControlGroupRulesFromJson(std::map<std::string, std::vector<ControlRule>>& groups, const JsonElement& json);

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
