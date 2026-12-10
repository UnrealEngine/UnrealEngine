// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <rigcalibration/TemplateConstraintsWrapper.h>
#include <rigcalibration/CollisionRemover.h>
#include <rigcalibration/ModelData.h>
#include <rigcalibration/ExpressionRefinementDataDescription.h>
#include <rigcalibration/ZipperClosureSolver.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

//! Deprecated: LIPS_CLOSURE and EYES_CLOSURE no longer mean anything to refinement, which works from the
//! generic closure and collision lists. Kept until the remaining UI use is removed.
enum class ExpressionRefinementType
{
    LIPS_CLOSURE,
    EYES_CLOSURE,
    COLLISION,
    TEMPLATE
};

//! One zipper: two vertex chains on the head mesh that a closure pulls together.
//! Each chain must be ordered along the zipper: the penetration offset uses the distance to the neighbouring
//! entries (see ZipperClosureSolver::DetermineTargetLine).
struct ZipperDefinition
{
    std::string name;
    std::vector<int> lower;
    std::vector<int> upper;
};

//! A closure: all its zippers are solved together in one pass, with one set of parameters.
struct ClosureDefinition
{
    std::string name;
    std::vector<ZipperDefinition> zippers;
    ZipperClosureParams params;
    //! Joint refits after the closure. A refit re-closes from rig-evaluated vertices, so it undoes whatever
    //! ran before it (sculpt deltas, template constraints, earlier closures).
    int jointFittingIterations = 0;
    //! The closure's "joint_fitting" block: replaces fields of ExpressionRefinementTemplate::jointFitting in the
    //! final joint fit of the expressions the closure is applied to.
    JointFittingDescription jointFitting;
    //! Whether the configuration sets lowerZipperMovementPercentage / joint_fitting_iterations. Caller defaults
    //! (ClosureDefaultsFor) only fill in the values it leaves unset. Code that builds a ClosureDefinition and sets
    //! one of those values must set its flag too, or a caller default replaces the value.
    bool configuresLowerZipperMovementPercentage = false;
    bool configuresJointFittingIterations = false;
};

//! A set of collision pairs solved together, with one set of parameters. Without parameters the solve is
//! skipped, but the entry still counts as a refinement for the final joint fit.
struct CollisionDefinition
{
    std::string name;
    std::vector<CollisionMetadata> pairs;
    std::optional<CollisionRemoverParams<float>> params;
};

//! Runtime values that replace a closure's configured ones, keyed by closure name. Built-in caller defaults go
//! through ClosureDefaultsFor first, so they only fill in values the configuration leaves unset.
struct ClosureOverride
{
    std::optional<float> lowerZipperMovementPercentage;
    std::optional<int> jointFittingIterations;
};
using ClosureOverrides = std::map<std::string, ClosureOverride>;

struct ExpressionRefinementSettings
{
    //! Names of the template closures and collisions applied to this expression. They run in template-list
    //! order, not in the order listed here.
    std::vector<std::string> closures;
    std::vector<std::string> collisions;
    bool applyTemplateConstraints = false;
    std::pair<std::string, std::vector<std::string>> fixedJoints;

    //! Deprecated: derived from the lists (SyncDeprecatedFlags) for readers outside titan. Refinement itself
    //! never reads them. closeLips/closeEyes mean a closure whose name starts with "lips"/"eye" is applied.
    bool closeEyes = false;
    bool closeLips = false;
    bool removeCollisions = false;

    bool IsForRefinement() const
    {
        return !closures.empty() || !collisions.empty() || applyTemplateConstraints;
    }

    void SyncDeprecatedFlags()
    {
        auto appliesClosureStartingWith = [&](const std::string& prefix)
            {
                return std::any_of(closures.begin(), closures.end(),
                                   [&](const std::string& name) { return name.rfind(prefix, 0) == 0; });
            };
        closeLips = appliesClosureStartingWith("lips");
        closeEyes = appliesClosureStartingWith("eye");
        removeCollisions = !collisions.empty();
    }
};

//! @return true if @p exprName is listed in the refinement configuration with at least one
//! refinement enabled.
//!
//! Shared so that the `refine_expression` default is computed identically by every calibration
//! entry point (I10). `RigState::IsInRefinementConfig` is the same predicate over the RigState's
//! own copy of the settings.
inline bool IsInRefinementConfig(
    const std::map<std::string, std::shared_ptr<ExpressionRefinementSettings>> &perExpressionSettings,
    const std::string &exprName)
{
    const auto it = perExpressionSettings.find(exprName);
    if (it == perExpressionSettings.end() || it->second == nullptr)
    {
        return false;
    }
    return it->second->IsForRefinement();
}

//! Default for a calibration target's `refine_expression` when the field is omitted.
//!
//! An exact fit reproduces the target verbatim; refining it afterwards would undo exactly what the
//! caller asked for, so exact always wins and returns false regardless of config membership. This
//! is not a convenience — §17.13.15 of design-rig-calibration-corrective.md records exactness being
//! destroyed by over-broad refinement before the rule was made explicit. Otherwise an expression is
//! refined if and only if the refinement configuration says it should be.
inline bool DefaultRefineExpression(
    const std::map<std::string, std::shared_ptr<ExpressionRefinementSettings>> &perExpressionSettings,
    const std::string &exprName,
    bool exactFitToTarget)
{
    return !exactFitToTarget && IsInRefinementConfig(perExpressionSettings, exprName);
}

struct ExpressionRefinementTemplate
{
    //! Applied in list order to the expressions that name them.
    std::vector<ClosureDefinition> closures;
    std::vector<CollisionDefinition> collisions;
    std::optional<TemplateConstraintsParams<float>> templateParams;
    std::map<std::string, std::map<std::string, VertexWeights<float>>> templateWeights;
    std::map<std::string, std::map<std::string, VertexWeights<float>>> collisionWeights;
    std::vector<TemplateConstraintsMetadata> templateData;
    Eigen::VectorXf jointOptimizationWeights;
    Eigen::Vector3f upVector;
    std::map<std::string, std::tuple<std::string, std::vector<int>, std::vector<std::vector<float>>>> deltaTransferData;
    std::shared_ptr<RigGeometry<float>> templateDnaRigGeometry;
    bool ignoreBlendshapes = false;
    //! Values for the joint fit that follows refinement (the description's "joint_fitting" block). A closure's
    //! own block replaces fields of it for the expressions the closure is applied to (JointFittingFor).
    JointFittingDescription jointFitting;
};

//! The joint fitting values for @p expressionName, refined with @p appliedClosures: the template's block, with the
//! fields set by the applied closures' blocks replacing it. Fails when two applied closures set a field differently.
JointFittingDescription JointFittingFor(const ExpressionRefinementTemplate& refinementTemplate,
                                        const std::vector<std::string>& appliedClosures,
                                        const std::string& expressionName);

//! @p defaults reduced to the closures of @p refinementTemplate and to the values those closures do not
//! configure, so that a caller's built-in defaults never replace a configured value. Pass the result as (or merge it
//! below) the explicit overrides. A default joint refit is checked like any other (CheckClosureRefitOrder): it is an
//! error for a closure that runs after another one.
ClosureOverrides ClosureDefaultsFor(const ExpressionRefinementTemplate& refinementTemplate, const ClosureOverrides& defaults);

//! Fails when, on any expression of @p expressionSettings, a closure that refits joints (configured, or through
//! @p closureOverrides) runs after another closure: the refit would undo it. Calibration calls this once
//! before refining; ExpressionRefinement::Refine repeats the check per call.
void CheckClosureRefitOrder(const ExpressionRefinementTemplate& refinementTemplate,
                            const std::map<std::string, std::shared_ptr<ExpressionRefinementSettings>>& expressionSettings,
                            const ClosureOverrides& closureOverrides);

class ExpressionRefinementData
{
public:
    static const std::pair<std::shared_ptr<ExpressionRefinementTemplate>, std::map<std::string, std::shared_ptr<ExpressionRefinementSettings>>> Load(
        const ExpressionRefinementDataDescription& refinementData);
};


class ExpressionRefinement
{

public:

static void Refine(const std::shared_ptr<RigGeometry<float>> &rigGeometry,
                   const std::pair<std::vector<std::string>, Eigen::VectorXf> &sourceJointsInput,
                   const std::shared_ptr<ExpressionRefinementSettings> &settings,
                   const std::shared_ptr<ExpressionRefinementTemplate> &templateData,
                   Eigen::VectorXf &jointDeltas,
                   std::map<std::string, Eigen::Matrix3Xf> &blendshapeDeltas,
                   std::map<std::string, Eigen::Matrix<float, 3, -1>> &sculptDeltas,
                   const ClosureOverrides &closureOverrides,
                   const Eigen::VectorXf *sculptDeltaMask = nullptr,
                   const bool fixRotationForJointsFitting = true);

//! Deprecated: forwards to the overload above, with @p additionaLipsCloserJointsFittingIterations as the
//! joint-fitting default of the closure named "lips" (a configured joint_fitting_iterations wins).
//! Note: a call passing {} as the eighth argument resolves to this overload (a pointer beats ClosureOverrides);
//! pass ClosureOverrides {} to reach the one above.
static void Refine(const std::shared_ptr<RigGeometry<float>> &rigGeometry,
                   const std::pair<std::vector<std::string>, Eigen::VectorXf> &sourceJointsInput,
                   const std::shared_ptr<ExpressionRefinementSettings> &settings,
                   const std::shared_ptr<ExpressionRefinementTemplate> &templateData,
                   Eigen::VectorXf &jointDeltas,
                   std::map<std::string, Eigen::Matrix3Xf> &blendshapeDeltas,
                   std::map<std::string, Eigen::Matrix<float, 3, -1>> &sculptDeltas,
                   const Eigen::VectorXf *sculptDeltaMask = nullptr,
                   const int additionaLipsCloserJointsFittingIterations = 0,
                   const bool fixRotationForJointsFitting = true);

static void Refine(const std::shared_ptr<RigGeometry<float>>& rigGeometry,
                   const std::pair<std::vector<std::string>, Eigen::VectorXf>& sourceJointsInput,
                   const std::map<std::string,
                                  Eigen::Matrix<float, 3,
                                                -1>>& sculptDeltas,
                   Eigen::VectorXf& jointDeltas,
                   std::map<std::string, Eigen::Matrix3Xf>& blendshapeDeltas,
                   const Eigen::VectorXf& jointOptimWeights,
                   bool ignoreBlendshapes);
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
