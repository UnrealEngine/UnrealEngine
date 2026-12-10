// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if defined(TITAN_WITH_AUTORIGGING) && TITAN_WITH_AUTORIGGING

#include <rigcalibration/CollisionRemover.h>
#include <nls/solver/GaussNewtonSolver.h>
#include <nrr/deformation_models/DeformationModelVertex.h>
#include <nrr/CollisionConstraints.h>

#include <carbon/utils/TaskThreadPool.h>
#include <carbon/utils/Timer.h>

#include <numeric>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

// predefined collision settings
CollisionMetadata lipsSelfCollision { "head_lod0_mesh", "head_lod0_mesh", "lip_collision_upper", "lip_collision_lower",
                                      CollisionType::SELF };
CollisionMetadata eyelidLeftSelfCollision { "head_lod0_mesh", "head_lod0_mesh", "eyelid_left_collision_lower", "eyelid_left_collision_upper",
                                            CollisionType::SELF };
CollisionMetadata eyelidRightSelfCollision { "head_lod0_mesh", "head_lod0_mesh", "eyelid_right_collision_lower", "eyelid_right_collision_upper",
                                             CollisionType::SELF };
CollisionMetadata teethStaticCollision { "head_lod0_mesh", "teeth_lod0_mesh", "teeth_collision_surface", "head_collision_interface",
                                         CollisionType::STATIC };

std::vector<CollisionMetadata> CollisionMetadata::DefaultCollisionMetadata() {
    return std::vector<CollisionMetadata> {
        lipsSelfCollision,
        eyelidLeftSelfCollision,
        eyelidRightSelfCollision,
        teethStaticCollision
    };
}

template <class T>
void CollisionRemoverParams<T>::SetFromConfiguration(const Configuration& config)
{
    if (config.HasParameter("collisionWeight"))
    {
        collisionWeight = config["collisionWeight"].template Value<T>();
    }
    else
    {
        LOG_WARNING("No collisionWeight parameter in config {}", config.Name());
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
Configuration CollisionRemoverParams<T>::ToConfiguration() const
{
    Configuration config = { std::string("Collision Remover Configuration"), {
                           { "collisionWeight", ConfigurationParameter(collisionWeight) },
                           { "vertexLaplacian", ConfigurationParameter(vertexLaplacian) },
                           { "numIterations", ConfigurationParameter(numIterations) },
                           { "vertexOffsetRegularization", ConfigurationParameter(vertexOffsetRegularization) }
                        } };
    return config;
}

template struct CollisionRemoverParams<float>;
template struct CollisionRemoverParams<double>;

template <class T>
struct CollisionRemover<T>::Private
{
    std::map<std::string, std::map<std::string, VertexWeights<T>>> collisionWeights;
    std::vector<CollisionConstraints<T>> staticCollisions;
    std::vector<CollisionConstraints<T>> selfCollisions;

    Mesh<T> deformableMesh;
    std::string deformableMeshName;

    std::vector<Eigen::Matrix<T, 3, -1>> staticCollisionVertices;

};

template <class T>
CollisionRemover<T>::CollisionRemover()
    : m(new Private)
{
}

template <class T>
CollisionRemover<T>::~CollisionRemover()
{
}

template <class T>
void CollisionRemover<T>::SetupCollisionMeshes(const std::map<std::string, Mesh<T>>& collisionMeshes,
                                               const std::string& deformableMeshName,
                                               const std::vector<CollisionMetadata>& collisionData,
                                               const std::map<std::string,
                                               std::map<std::string, VertexWeights<T>>>& masks)
{
    // A second setup replaces the first one rather than adding to it.
    m->staticCollisions.clear();
    m->selfCollisions.clear();
    m->staticCollisionVertices.clear();
    m->deformableMeshName = deformableMeshName;

    // Taken from the named mesh, not from the first collision pair: that pair may be skipped below
    // (missing mesh, masks or mask), which used to leave the deformable mesh empty.
    const auto deformableMeshIt = collisionMeshes.find(deformableMeshName);
    if (deformableMeshIt == collisionMeshes.end())
    {
        CARBON_CRITICAL("Collision removal: no mesh \"{}\" to deform.", deformableMeshName);
    }
    m->deformableMesh = deformableMeshIt->second;

    for (int i = 0; i < (int)collisionData.size(); ++i)
    {
        auto sourceMeshIt = collisionMeshes.find(collisionData[i].sourceMeshName);
        auto targetMeshIt = collisionMeshes.find(collisionData[i].targetMeshName);

        if (m->deformableMeshName != collisionData[i].sourceMeshName)
        {
            CARBON_CRITICAL("Collision constraints must have the same target mesh.");
        }

        if (sourceMeshIt == collisionMeshes.end())
        {
            LOG_INFO("Missing mesh {} in collision calculation", collisionData[i].sourceMeshName);
            continue;
        }
        if (targetMeshIt == collisionMeshes.end())
        {
            LOG_INFO("Missing mesh {} in collision calculation", collisionData[i].targetMeshName);
            continue;
        }

        const auto& sourceMesh = sourceMeshIt->second;
        const auto& targetMesh = targetMeshIt->second;

        auto sourceMeshMasksIt = masks.find(collisionData[i].sourceMeshName);
        auto targetMeshMasksIt = masks.find(collisionData[i].targetMeshName);

        if (sourceMeshMasksIt == masks.end())
        {
            LOG_INFO("Missing masks for mesh {} in collision calculation", collisionData[i].sourceMeshName);
            continue;
        }
        if (targetMeshMasksIt == masks.end())
        {
            LOG_INFO("Missing masks for mesh {} in collision calculation", collisionData[i].targetMeshName);
            continue;
        }

        auto sourceMeshMasks = sourceMeshMasksIt->second;
        auto targetMeshMasks = targetMeshMasksIt->second;

        std::vector<int> sourceMask, targetMask;

        if (collisionData[i].sourceMaskName.empty())
        {
            sourceMask.resize(sourceMesh.NumVertices());
            std::iota(sourceMask.begin(), sourceMask.end(), 0);
        }
        else
        {
            auto sourceMaskIt = sourceMeshMasks.find(collisionData[i].sourceMaskName);
            if (sourceMaskIt == sourceMeshMasks.end())
            {
                LOG_INFO("Missing mask {} in collision calculation", collisionData[i].sourceMaskName);
                continue;
            }
            sourceMask = sourceMaskIt->second.NonzeroVertices();
        }
        if (collisionData[i].targetMaskName.empty())
        {
            targetMask.resize(targetMesh.NumVertices());
            std::iota(targetMask.begin(), targetMask.end(), 0);
        }
        else
        {
            auto targetMaskIt = targetMeshMasks.find(collisionData[i].targetMaskName);
            if (targetMaskIt == targetMeshMasks.end())
            {
                LOG_INFO("Missing mask {} in collision calculation", collisionData[i].targetMaskName);
                continue;
            }
            targetMask = targetMaskIt->second.NonzeroVertices();
        }

        if (collisionData[i].type == CollisionType::SELF)
        {
            m->selfCollisions.emplace_back(CollisionConstraints<T>());
            m->selfCollisions.back().SetSourceTopology(sourceMesh, sourceMask);
            m->selfCollisions.back().SetTargetTopology(targetMesh, targetMask);
        }
        else if (collisionData[i].type == CollisionType::STATIC)
        {
            m->staticCollisions.emplace_back(CollisionConstraints<T>());
            m->staticCollisions.back().SetSourceTopology(sourceMesh, sourceMask);
            m->staticCollisions.back().SetTargetTopology(targetMesh, targetMask);
            m->staticCollisionVertices.emplace_back(targetMesh.Vertices());
        }
        else
        {
            LOG_WARNING("CollisionType not implemented. Skipping.");
            continue;
        }
    }
}

template <class T>
Eigen::Matrix<T, 3, -1> CollisionRemover<T>::RemoveCollisions(const CollisionRemoverParams<T>& solverParams) const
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

    const T collisionWeight = solverParams.collisionWeight;

    std::vector<std::shared_ptr<const typename CollisionConstraints<T>::Data>> selfCollisionConstraintsData;
    std::vector<std::shared_ptr<const typename CollisionConstraints<T>::Data>> staticCollisionConstraintsData;

    std::function<DiffData<T>(Context<T>*)> evaluationFunction = [&](Context<T>* context) {
            Cost<T> cost;

            const auto [stabilizedVertices, _] = deformationModelVertex.EvaluateBothStabilizedAndTransformedVertices(context);

            selfCollisionConstraintsData.clear();
            for (size_t j = 0; j < m->selfCollisions.size(); ++j)
            {
                selfCollisionConstraintsData.push_back(m->selfCollisions[j].CalculateCollisions(stabilizedVertices.Matrix(),
                                                                                                stabilizedVertices.Matrix()));
            }
            staticCollisionConstraintsData.clear();
            for (size_t j = 0; j < m->staticCollisions.size(); ++j)
            {
                staticCollisionConstraintsData.push_back(m->staticCollisions[j].CalculateCollisions(stabilizedVertices.Matrix(),
                                                                                                    m->staticCollisionVertices[j]));
            }

            for (size_t j = 0; j < selfCollisionConstraintsData.size(); ++j)
            {
                if (selfCollisionConstraintsData[j])
                {
                    cost.Add(selfCollisionConstraintsData[j]->Evaluate(stabilizedVertices, stabilizedVertices),
                             collisionWeight);
                }
            }
            for (size_t j = 0; j < staticCollisionConstraintsData.size(); ++j)
            {
                if (staticCollisionConstraintsData[j])
                {
                    cost.Add(staticCollisionConstraintsData[j]->Evaluate(stabilizedVertices, m->staticCollisionVertices[j]),
                             collisionWeight);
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

template class CollisionRemover<float>;
template class CollisionRemover<double>;

CARBON_NAMESPACE_END(TITAN_NAMESPACE)

#endif // TITAN_WITH_AUTORIGGING
