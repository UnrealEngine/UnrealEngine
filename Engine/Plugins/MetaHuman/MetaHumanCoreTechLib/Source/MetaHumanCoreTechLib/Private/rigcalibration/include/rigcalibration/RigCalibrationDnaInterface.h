// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <rig/RigGeometry.h>
#include <rigcalibration/ModelData.h>
#include <rigcalibration/ExpressionRefinement.h>
#include <rigcalibration/RigCalibration.h>
#include <nrr/VertexWeights.h>
#include <carbon/utils/TaskThreadPool.h>
#include <carbon/common/Pimpl.h>
#include <dnacalib/DNACalib.h>

#include <variant>
#include <set>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

class DnaOperations
{
public:
    enum class Type
    {
        Add = 0,
        Subtract
    };

    static void ApplyDna(dna::Reader* dna1,
                         dna::Reader* dna2,
                         const Type& operation,
                         dnac2::RigDefinitionReader* rdf1,
                         dnac2::RigDefinitionReader* rdf2,
                         dna::Writer* writer,
                         const std::shared_ptr<TaskThreadPool>& taskThreadPool);
    static void ApplyDnaExpressionsOnly(dna::Reader* dna1,
                                        dna::Reader* dna2,
                                        const Type& operation,
                                        dnac2::RigDefinitionReader* rdf1,
                                        dnac2::RigDefinitionReader* rdf2,
                                        dna::Writer* writer,
                                        const std::shared_ptr<TaskThreadPool>& taskThreadPool);
    static void Transform(float scale, const Affine<float, 3, 3>& transform, dna::Reader* inputReader, dna::Writer* outputWriter);
};


class RigCalibrationDnaInterfaceTools
{
public:
    static void UpdateBindPose(dna::Reader* dnaReader,
                               const std::map<std::string, Eigen::Matrix3Xf>& verticesPerMeshName,
                               const Eigen::Matrix3Xf bindPoseJointPositions,
                               const std::vector<std::string>& inactiveJoints,
                               dna::Writer* writer);

    static void UpdateSkinning(dna::Reader* dnaReader, const std::map<std::string, Eigen::MatrixXf>& skinningPerMeshName, dna::Writer* writer,
                               int maxInfluences);

    static void UpdateBindPoseJointsFromReference(dna::Reader* referenceDnaReader,
                                                  dna::Reader* currentDnaReader,
                                                  const std::vector<std::string>& jointNames,
                                                  dna::Writer* writer);

    static void UpdateExpressionJointsFromReference(dna::Reader *transformedRigDnaReader,
                                                    dna::Reader *transformedRigDnaReaderWithChangedBindPose,
                                                    const std::vector<std::string> &fixedJointNames,
                                                    const std::vector<std::string> &expressionNames,
                                                    dnac2::RigDefinitionBinaryStreamReader *rdfReader,
                                                    dna::Writer *writer);

    static void AddRBFControlsFromReference(dna::Reader* referenceDnaReader, dna::Reader* currentDnaReader, dna::Writer* writer);
};

class RigCalibrationDnaInterface
{
public:
    RigCalibrationDnaInterface();
    ~RigCalibrationDnaInterface();
    RigCalibrationDnaInterface(RigCalibrationDnaInterface&& other) = delete;
    RigCalibrationDnaInterface(const RigCalibrationDnaInterface& other) = delete;
    RigCalibrationDnaInterface& operator=(RigCalibrationDnaInterface&& other) = delete;
    RigCalibrationDnaInterface& operator=(const RigCalibrationDnaInterface& other) = delete;

    bool Init(dna::Reader* dnaReader, dnac2::RigDefinitionBinaryStreamReader* rdfReader, const std::shared_ptr<TaskThreadPool>& taskThreadPool);

    void SetPerRegionJointAndBlendshapeScale(const std::vector<VertexWeights<float>>& perRegionJointWeights,
                                             const std::map<int,
                                                            std::vector<VertexWeights<float>>>& perRegionBlendshapeWeights,
                                             const std::vector<float>& perRegionJointScale);

    void SetPrunningThreshold(float threshold);

    //! Meshes UpdateExpressions returns per expression, by name (e.g. the autorigging "driving_meshes"; see
    //! RigCalibration::JointsAndCBSCalculationInputs::meshNames). Empty (the default): the rig-type defaults.
    void SetOutputMeshNames(const std::vector<std::string>& meshNames);

    std::map<std::string, std::map<std::string, Eigen::Matrix3Xf>> UpdateExpressions(const std::shared_ptr<ModelData>& rigCalibData,
                                                                                     const std::map<std::string,
                                                                                                    Eigen::VectorXf>& jointDeltas,
                                                                                     const std::map<std::string,
                                                                                                    std::map<std::string, Eigen::Matrix3Xf>>& blendshapeDeltas,
                                                                                     const std::map<std::string, std::map<std::string,
                                                                                                                          Eigen::Matrix3Xf>>& sculptDeltas,
                                                                                     const std::map<std::string,
                                                                                                    std::shared_ptr<ExpressionRefinementSettings>>& refinementSettings,
                                                                                     const std::shared_ptr<ExpressionRefinementTemplate>& refinementTemplate,
                                                                                     const std::vector<std::string>& fittedExpressions,
                                                                                     RigCalibration::RigCalibrationMode rigCalibMode = RigCalibration::RigCalibrationMode::ALL_EXPRESSIONS,
                                                                                     std::map<std::string, bool>* refineFittedExpressions = nullptr,
                                                                                     std::map<std::string, Eigen::VectorXf>* allTargetFittingMasks = nullptr);

    std::map<std::string, std::map<std::string, Eigen::Matrix3Xf>> UpdateExpressions(const std::shared_ptr<ModelData>& rigCalibdata,
                                                                                     const std::map<std::string,
                                                                                                    Eigen::VectorXf>& currentParams,
                                                                                     const std::map<std::string,
                                                                                                    std::shared_ptr<ExpressionRefinementSettings>>& refinementSettings,
                                                                                     const std::shared_ptr<ExpressionRefinementTemplate>& refinementTemplate,
                                                                                     bool forceUpdate = false,
                                                                                     std::shared_ptr<std::vector<std::string>> fittedExpressions = nullptr,
                                                                                     const RigCalibration::RigCalibrationMode rigCalibMode = RigCalibration::RigCalibrationMode::ALL_EXPRESSIONS,
                                                                                     std::map<std::string, bool>* refineFittedExpressions = nullptr,
                                                                                     std::map<std::string, Eigen::VectorXf>* allTargetFittingMasks = nullptr);

    void UpdateExpressions(const std::shared_ptr<ModelData>& rigCalibdata,
                           const std::map<std::string, Eigen::VectorXf>& currentParams,
                           const SparseMatrix<float>& currJointMatrix,
                           const std::map<std::string, std::map<std::string, float>>& expressionToControlsMap,
                           const std::shared_ptr<RigLogic<float>> rigLogic,
                           const std::map<std::string, std::shared_ptr<ExpressionRefinementSettings>>& refinementSettings,
                           const std::shared_ptr<ExpressionRefinementTemplate>& refinementTemplate);

    void SetExpression(const std::string& expressionName,
                       const Eigen::VectorXf& jointDeltas,
                       const std::map<std::string, Eigen::Matrix3Xf>& blendshapeDeltas,
                       const std::map<std::string, Eigen::Matrix3Xf>& sculptDeltas);

    void SetSculptDeltas(const std::string& expressionName, const std::map<std::string, Eigen::Matrix3Xf>& sculptDeltas);

    void RemoveExpression(const std::string& expressionName);

    bool WriteToDna(dna::Writer* writer, float scale, const Affine<float, 3, 3>& transform);

    bool WriteToDna(dna::Writer* writer);

    void SetPredefinedInfluencedExpressions(std::map<std::string, std::vector<std::string>>* upstream,
                                            std::map<std::string, std::vector<std::string>>* downstream);

private:
    struct Private;
    TITAN_NAMESPACE::Pimpl<Private> m;
};

// class that can be used to create a layered hierarchy of expressions
class ExpressionsDependencyHierarchy
{
private:
    struct Node
    {
        std::string m_name;
        std::set<std::shared_ptr<Node>> m_dependents;
        std::set<std::shared_ptr<Node>> m_parents;
        int m_layer = -1;
    };

public:
    ExpressionsDependencyHierarchy()
    {
        // it seems reasonable to reserve 20 layers as the max level of PSD matrix
        m_nodeLayers.reserve(20);
    }

    void AddExpression(const std::string& expression, const std::string& parent)
    {
        if (expression == parent)
        {
            CARBON_CRITICAL("ExpressionsDependencyHierarchy: Expression and parent name are the same: {}", expression);
        }

        std::shared_ptr<Node> pExpression = GetOrCreateNode(expression);
        std::shared_ptr<Node> pParent = GetOrCreateNode(parent);


        pParent->m_dependents.insert(pExpression);
        pExpression->m_parents.insert(pExpression);

        // add parent to top tier if it was just created
        if (pParent->m_parents.empty() == true)
        {
            // add to tier zero
            if ((int)m_nodeLayers.empty())
            {
                m_nodeLayers.push_back({});
            }

            pParent->m_layer = 0;
            m_nodeLayers[pParent->m_layer].insert(pParent);
        }

        if (pExpression->m_layer == -1)
        {
            // add to tier zero
            if ((int)m_nodeLayers.empty())
            {
                m_nodeLayers.push_back({});
            }

            pExpression->m_layer = 0;
            m_nodeLayers[pExpression->m_layer].insert(pExpression);
        }

        // change tier of the expression
        UpdateLayers(pExpression, pParent);
    }

    void AddExpression(const std::string& expression)
    {
        if (NodeExists(expression) == true)
        {
            CARBON_CRITICAL("ExpressionsDependencyHierarchy: expression already exists: {}", expression);
        }

        // this expression has no parent, so put it into layer 0
        std::shared_ptr<Node> pExpression = GetOrCreateNode(expression);

        // add to tier zero
        if ((int)m_nodeLayers.empty())
        {
            m_nodeLayers.push_back({});
        }

        pExpression->m_layer = 0;
        m_nodeLayers[pExpression->m_layer].insert(pExpression);
    }

    std::vector<std::string> GetLayerExpressions(int layer)
    {
        if ((int)m_nodeLayers.size() < layer + 1)
        {
            CARBON_CRITICAL("ExpressionsDependencyHierarchy: Size of the layers hierarchy is {}, but tier = {} was requested",
                            m_nodeLayers.size(),
                            layer);
        }

        std::vector<std::string> expressions(m_nodeLayers[layer].size());

        int cntr = 0;
        for (auto it = m_nodeLayers[layer].begin(); it != m_nodeLayers[layer].end(); ++it)
        {
            expressions[cntr++] = (*it)->m_name;
        }

        return expressions;
    }

    int GetNumLayers() { return (int)m_nodeLayers.size(); }

    std::vector<std::string> GetDependents(std::string expression)
    {
        auto pExpression = GetNode(expression);

        if (pExpression == nullptr)
        {
            LOG_WARNING("ExpressionsDependencyHierarchy: expression {} is not in the hierarchy", expression);

            return {};
        }

        if (pExpression->m_dependents.empty() == true)
        {
            return {};
        }

        std::vector<std::string> allDependents;

        for (auto it = pExpression->m_dependents.begin(); it != pExpression->m_dependents.end(); ++it)
        {
            allDependents.push_back((*it)->m_name);
        }

        for (auto it = pExpression->m_dependents.begin(); it != pExpression->m_dependents.end(); ++it)
        {
            auto dependents = GetDependents((*it)->m_name);
            allDependents.insert(allDependents.end(), dependents.begin(), dependents.end());
        }

        return allDependents;
    }

    bool HasExpression(std::string expression) { return NodeExists(expression); }

private:
    void UpdateLayers(std::shared_ptr<Node> pExpression, std::shared_ptr<Node> pParent)
    {
        if (pExpression->m_layer <= pParent->m_layer)
        {
            int newTier = pParent->m_layer + 1;

            if ((int)m_nodeLayers.size() < newTier + 1)
            {
                m_nodeLayers.resize(newTier + 1);
            }

            m_nodeLayers[pExpression->m_layer].erase(pExpression);
            pExpression->m_layer = newTier;
            m_nodeLayers[pExpression->m_layer].insert(pExpression);

            for (auto it = pExpression->m_dependents.begin(); it != pExpression->m_dependents.end(); ++it)
            {
                UpdateLayers(*it, pExpression);
            }
        }
    }

    bool NodeExists(const std::string& name)
    {
        if (m_nodes.find(name) == m_nodes.end())
        {
            return false;
        }
        else
        {
            return true;
        }
    }

    std::shared_ptr<Node> GetNode(const std::string& name)
    {
        if (NodeExists(name))
        {
            return m_nodes[name];
        }
        else
        {
            return nullptr;
        }
    }

    std::shared_ptr<Node> GetOrCreateNode(const std::string& name)
    {
        if (NodeExists(name) == false)
        {
            return AddNewNode(name);
        }
        else
        {
            return GetNode(name);
        }
    }

    std::shared_ptr<Node> AddNewNode(const std::string& name)
    {
        m_nodes[name] = std::make_shared<Node>();
        m_nodes[name]->m_name = name;

        return m_nodes[name];
    }

    // data structures
    std::map<std::string, std::shared_ptr<Node>> m_nodes;
    std::vector<std::set<std::shared_ptr<Node>>> m_nodeLayers;
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
