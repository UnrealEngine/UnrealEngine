// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <carbon/Common.h>
#include <vector>
#include <string>
#include <map>
#include <optional>
#include <tuple>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

//! A named section of a solver configuration file. @c section is the full key in the file.
struct ConfigurationSectionDescription
{
    std::string file;
    std::string section;
};

//! One zipper of a closure: keys of the lower and upper vertex lists in the closure's zippers file.
struct ZipperDescription
{
    std::string name;
    std::string lowerKey;
    std::string upperKey;
};

//! The "joint_fitting" block: values for the joint fit that follows refinement. Each field maps to the
//! JointsFittingParams member of the same meaning; an absent field keeps the value used without the block.
struct JointFittingDescription
{
    std::optional<bool> fixRotation;
    std::optional<bool> fixTranslation;
    std::optional<float> rotationRegularization;
    std::optional<float> translationRegularization;
    std::optional<int> iterations;
    std::optional<float> strainWeight;
    std::optional<float> bendingWeight;
};

//! An entry of the "closures" list.
struct ClosureDescription
{
    std::string name;
    //! Absolute path; the description's "zippers" file when the entry does not name one.
    std::string zippersFile;
    std::vector<ZipperDescription> zippers;
    //! Absent: the ZipperClosureParams defaults.
    std::optional<ConfigurationSectionDescription> configuration;
    //! Absent: no refit, unless a caller default supplies one (ClosureDefaultsFor).
    std::optional<int> jointFittingIterations;
    //! The entry's "joint_fitting" block. Its fields replace the description-level ones in the final joint fit
    //! of the closure's expressions; absent fields keep the description-level values.
    JointFittingDescription jointFitting;
    std::vector<std::string> expressions;
};

//! An entry of the "collisions" list. Pairs are (source mesh, target mesh, source mask, target mask, self).
struct CollisionDescription
{
    std::string name;
    std::vector<std::tuple<std::string, std::string, std::string, std::string, bool>> pairs;
    //! Absent: the collision is not solved (it still counts as a refinement for the final joint fit).
    std::optional<ConfigurationSectionDescription> configuration;
    std::vector<std::string> expressions;
};

//! The "template_constraints" entry.
struct TemplateConstraintsDescription
{
    //! Absent: template constraints are not solved.
    std::optional<ConfigurationSectionDescription> configuration;
    std::vector<std::string> expressions;
};

class ExpressionRefinementDataDescription
{
public:
    ExpressionRefinementDataDescription() = default;
    ~ExpressionRefinementDataDescription() = default;

    bool Load(const std::string &file);

    const std::string& GetEyeLipsClosureConfigPath() const { return m_eyeLipsClosureConfigPath; }

    const std::string& GetExpressionDependencyConfigPath() const { return m_expressionDependencyPath; }

    const std::map<std::string, std::string>& GetRefinementMasks() const { return m_refinementMasks; }

    const std::string& GetTemplateDnaPath() const { return m_templateDnaFilename; }

    const std::string& GetTemplateConfigurationFile() const { return m_templateConfigurationFile; }

    const std::string& GetCollisionConfigurationFile() const { return m_collisionConfigurationFile; }

    const std::string& GetLipsClosureConfigurationFile() const { return m_lipsClosureConfigurationFile; }

    const std::string& GetEyeClosureConfigurationFile() const { return m_eyeClosureConfigurationFile; }

    const std::vector<std::tuple<std::string, std::string, std::string, std::string, bool>> GetCollisionData() const { return m_collisionData; }

    const std::vector<std::tuple<std::string, std::string, std::string, std::string>> GetTemplateData() const { return m_templateData; }

    const std::tuple<float,float,float>& GetUpVector() const { return m_upVector; }

    const std::map<std::string, std::pair<std::string, std::vector<std::string>>> &GetFixedJoints() const { return m_fixedJoints; }

    const bool &GetIgnoreBlendshapes() const { return m_ignoreBlendshapes; }

    const std::pair<std::string, std::string> &GetJointOptimizationMaskAndMeshName() const { return m_jointOptimizationMaskAndMeshName; }

    //! New-format lists. Each one that is absent falls back to the old keys (expression_dependency, zippers,
    //! *_configuration, collision_settings) independently of the others.
    const std::optional<std::vector<ClosureDescription>> &GetClosures() const { return m_closures; }

    const std::optional<std::vector<CollisionDescription>> &GetCollisions() const { return m_collisions; }

    const std::optional<TemplateConstraintsDescription> &GetTemplateConstraints() const { return m_templateConstraints; }

    const JointFittingDescription &GetJointFitting() const { return m_jointFitting; }

private:
    std::string m_expressionDependencyPath;
    std::string m_eyeLipsClosureConfigPath;
    std::string m_templateDnaFilename;
    std::pair<std::string, std::string> m_jointOptimizationMaskAndMeshName;

    std::vector<std::tuple<std::string, std::string, std::string, std::string, bool>> m_collisionData;
    std::vector<std::tuple<std::string, std::string, std::string, std::string>> m_templateData;
    std::string m_templateConfigurationFile;
    std::string m_collisionConfigurationFile;
    std::string m_lipsClosureConfigurationFile;
    std::string m_eyeClosureConfigurationFile;

    std::tuple<float,float,float> m_upVector;

    std::map<std::string, std::string> m_refinementMasks;

    std::map<std::string, std::pair<std::string, std::vector<std::string>>> m_fixedJoints;

    std::optional<std::vector<ClosureDescription>> m_closures;
    std::optional<std::vector<CollisionDescription>> m_collisions;
    std::optional<TemplateConstraintsDescription> m_templateConstraints;

    JointFittingDescription m_jointFitting;

    // B30: initialised here because Load() assigns this only inside
    // `if (json.Contains("ignore_blendshapes"))` with no else, and the constructor is `= default`.
    // A configuration that omits the key therefore left the member holding whatever byte occupied
    // that storage - undefined behaviour, and in the autorig path the object is a stack local. False
    // is the documented intent: ExpressionRefinementTemplate::ignoreBlendshapes carries the same
    // default, but ExpressionRefinement.cpp overwrites that unconditionally from this description, so
    // the initialiser was on the struct that did not need it and missing from the class that did.
    bool m_ignoreBlendshapes = false;

};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
