// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if defined(TITAN_WITH_AUTORIGGING) && TITAN_WITH_AUTORIGGING

#include <rigcalibration/TemplateConstraintsWrapper.h>
#include <nls/solver/GaussNewtonSolver.h>
#include <nrr/deformation_models/DeformationModelVertex.h>
#include <nrr/TemplateConstraints.h>

#include <carbon/utils/TaskThreadPool.h>
#include <carbon/utils/Timer.h>

#include <numeric>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

// predefined distance constraint settings
TemplateConstraintsMetadata eyeLeftTemplate { "head_lod0_mesh", "eyeLeft_lod0_mesh", "eyeball_template_left", "collision"};
TemplateConstraintsMetadata eyeRightTemplate { "head_lod0_mesh", "eyeRight_lod0_mesh", "eyeball_template_right", "collision"};

std::vector<TemplateConstraintsMetadata> TemplateConstraintsMetadata::DefaultTemplateConstraintsMetadata()
{
    return std::vector<TemplateConstraintsMetadata> {
        eyeLeftTemplate,
        eyeRightTemplate
    };
}

template <class T>
void TemplateConstraintsParams<T>::SetFromConfiguration(const Configuration& config)
{
    if (config.HasParameter("weight"))
    {
        weight = config["weight"].template Value<T>();
    }
    else
    {
        LOG_WARNING("No weight parameter in config {}", config.Name());
    }
    if (config.HasParameter("numIterations"))
    {
        numIterations = config["numIterations"].template Value<int>();
    }
    else
    {
        LOG_WARNING("No numIterations parameter in config {}", config.Name());
    }
    if (config.HasParameter("vertexLaplacian"))
    {
        vertexLaplacian = config["vertexLaplacian"].template Value<T>();
    }
    else
    {
        LOG_WARNING("No vertexLaplacian parameter in config {}", config.Name());
    }
    if (config.HasParameter("vertexOffsetRegularization"))
    {
        vertexOffsetRegularization = config["vertexOffsetRegularization"].template Value<T>();
    }
    else
    {
        LOG_WARNING("No vertexOffsetRegularization parameter in config {}", config.Name());
    }
}

template <class T>
Configuration TemplateConstraintsParams<T>::ToConfiguration() const
{
    Configuration config = { std::string("Template Constraints Configuration"), {
                           { "weight", ConfigurationParameter(weight) },
                           { "vertexLaplacian", ConfigurationParameter(vertexLaplacian) },
                           { "numIterations", ConfigurationParameter(numIterations) },
                           { "vertexOffsetRegularization", ConfigurationParameter(vertexOffsetRegularization) }
                        } };
    return config;
}

template struct TemplateConstraintsParams<float>;
template struct TemplateConstraintsParams<double>;

template <class T>
struct TemplateConstraintsWrapper<T>::Private
{
    std::map<std::string, std::map<std::string, VertexWeights<T>>> perMeshMasks;
    std::vector <TemplateConstraints<T>> templateConstraints;

    Mesh<T> deformableMesh;
    std::string deformableMeshName;

    std::vector<Eigen::Matrix<T, 3, -1>> currentStaticTargets;

    std::vector<std::shared_ptr<const typename TemplateConstraints<T>::Data>> constraintsData;

};

template <class T>
TemplateConstraintsWrapper<T>::TemplateConstraintsWrapper()
    : m(new Private)
{
}

template <class T>
TemplateConstraintsWrapper<T>::~TemplateConstraintsWrapper()
{
}

template <class T>
void TemplateConstraintsWrapper<T>::Init(const std::map<std::string, Mesh<T>>& currentMeshes,
                                         const std::map<std::string, Mesh<T>>& templateMeshes,
                                         const std::string& deformableMeshName,
                                         const std::vector<TemplateConstraintsMetadata>& metadata,
                                         const std::map<std::string,
                                         std::map<std::string, VertexWeights<T>>>& masks)
{
    m->deformableMeshName = deformableMeshName;

    for (int i = 0; i < (int)metadata.size(); ++i)
    {
        auto sourceCurrentMeshIt = currentMeshes.find(metadata[i].sourceMeshName);
        auto targetCurrentMeshIt = currentMeshes.find(metadata[i].targetMeshName);

        auto sourceTemplateMeshIt = templateMeshes.find(metadata[i].sourceMeshName);
        auto targetTemplateMeshIt = templateMeshes.find(metadata[i].targetMeshName);

        if (m->deformableMeshName != metadata[i].sourceMeshName)
        {
            CARBON_CRITICAL("Template constraints must have the same target mesh.");
        }

        if (sourceCurrentMeshIt == currentMeshes.end())
        {
            LOG_INFO("Missing mesh {} in template calculation", metadata[i].sourceMeshName);
            continue;
        }
        if (targetCurrentMeshIt == currentMeshes.end())
        {
            LOG_INFO("Missing mesh {} in template calculation", metadata[i].targetMeshName);
            continue;
        }

        if (sourceTemplateMeshIt == templateMeshes.end())
        {
            LOG_INFO("Missing mesh {} in template calculation", metadata[i].sourceMeshName);
            continue;
        }
        if (targetTemplateMeshIt == templateMeshes.end())
        {
            LOG_INFO("Missing mesh {} in template calculation", metadata[i].targetMeshName);
            continue;
        }

        const auto& sourceCurrentMesh = sourceCurrentMeshIt->second;
        const auto& targetCurrentMesh = targetCurrentMeshIt->second;

        const auto& sourceTemplateMesh = sourceTemplateMeshIt->second;
        const auto& targetTemplateMesh = targetTemplateMeshIt->second;

        if (i == 0)
        {
            m->deformableMesh = sourceCurrentMesh;
        }

        auto sourceMeshMasksIt = masks.find(metadata[i].sourceMeshName);
        auto targetMeshMasksIt = masks.find(metadata[i].targetMeshName);

        if (sourceMeshMasksIt == masks.end())
        {
            LOG_INFO("Missing masks for mesh {} in template calculation", metadata[i].sourceMeshName);
            continue;
        }
        if (targetMeshMasksIt == masks.end())
        {
            LOG_INFO("Missing masks for mesh {} in template calculation", metadata[i].targetMeshName);
            continue;
        }

        auto sourceMeshMasks = sourceMeshMasksIt->second;
        auto targetMeshMasks = targetMeshMasksIt->second;

        std::vector<int> sourceMask, targetMask;

        if (metadata[i].sourceMaskName.empty())
        {
            sourceMask.resize(sourceCurrentMesh.NumVertices());
            std::iota(sourceMask.begin(), sourceMask.end(), 0);
        }
        else
        {
            auto sourceMaskIt = sourceMeshMasks.find(metadata[i].sourceMaskName);
            if (sourceMaskIt == sourceMeshMasks.end())
            {
                LOG_INFO("Missing mask {} in template calculation", metadata[i].sourceMaskName);
                continue;
            }
            sourceMask = sourceMaskIt->second.NonzeroVertices();
        }
        if (metadata[i].targetMaskName.empty())
        {
            targetMask.resize(targetCurrentMesh.NumVertices());
            std::iota(targetMask.begin(), targetMask.end(), 0);
        }
        else
        {
            auto targetMaskIt = targetMeshMasks.find(metadata[i].targetMaskName);
            if (targetMaskIt == targetMeshMasks.end())
            {
                LOG_INFO("Missing mask {} in template calculation", metadata[i].targetMaskName);
                continue;
            }
            targetMask = targetMaskIt->second.NonzeroVertices();
        }

        m->templateConstraints.emplace_back(TemplateConstraints<T>());
        m->templateConstraints.back().SetSourceTopology(sourceCurrentMesh, sourceMask);
        m->templateConstraints.back().SetTargetTopology(targetCurrentMesh, targetMask);
        m->currentStaticTargets.emplace_back(targetCurrentMesh.Vertices());
        m->constraintsData.emplace_back(m->templateConstraints.back().SetupCorrespondences(sourceTemplateMesh.Vertices(),
                                                                                           targetTemplateMesh.Vertices()));
    }
}

template <class T>
Eigen::Matrix<T, 3, -1> TemplateConstraintsWrapper<T>::Evaluate(const TemplateConstraintsParams<T>& solverParams) const
{
    // initialize output with the current deformation mesh
    Eigen::Matrix<T, 3, -1> outputDeformableMeshVertices = m->deformableMesh.Vertices();

    DeformationModelVertex<T> deformationModelVertex;
    deformationModelVertex.SetMeshTopology(m->deformableMesh);
    deformationModelVertex.SetRestVertices(outputDeformableMeshVertices);
    deformationModelVertex.SetRigidTransformation(Affine<T, 3, 3>());

    Configuration config = deformationModelVertex.GetConfiguration();
    config["optimizePose"].Set(false);
    config["vertexOffsetRegularization"] = solverParams.vertexOffsetRegularization;
    config["vertexLaplacian"] = solverParams.vertexLaplacian;
    deformationModelVertex.SetConfiguration(config);

    const T weight = solverParams.weight;


    std::function<DiffData<T>(Context<T>*)> evaluationFunction = [&](Context<T>* context) {
            Cost<T> cost;

            const auto [stabilizedVertices, _] = deformationModelVertex.EvaluateBothStabilizedAndTransformedVertices(context);

            for (size_t j = 0; j < (size_t)m->constraintsData.size(); ++j)
            {
                if (m->constraintsData[j])
                {
                    cost.Add(m->constraintsData[j]->Evaluate(stabilizedVertices, m->currentStaticTargets[j]),
                             weight);
                }
            }

            cost.Add(deformationModelVertex.EvaluateModelConstraints(context), T(1));

            return cost.CostToDiffData();
        };

    GaussNewtonSolver<T> solver;
    // LMSolver<T> solver;
    const T startEnergy = evaluationFunction(nullptr).Value().squaredNorm();
    if (solver.Solve(evaluationFunction, solverParams.numIterations))
    {
        const T finalEnergy = evaluationFunction(nullptr).Value().squaredNorm();
        LOG_INFO("energy changed from {} to {}", startEnergy, finalEnergy);
        if (startEnergy > finalEnergy)
        {
            // update the deformed output with estimated offsets
            outputDeformableMeshVertices += deformationModelVertex.VertexOffsets();
        }
    }

    return outputDeformableMeshVertices;
}

template class TemplateConstraintsWrapper<float>;
template class TemplateConstraintsWrapper<double>;

CARBON_NAMESPACE_END(TITAN_NAMESPACE)

#endif // TITAN_WITH_AUTORIGGING
