// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <carbon/common/Pimpl.h>
#include <carbon/utils/TaskThreadPool.h>
#include <nls/geometry/Mesh.h>
#include <nrr/VertexWeights.h>

#include <nls/math/Math.h>
#include <nls/utils/Configuration.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

enum class CollisionType
{
    STATIC,
    SELF
};

struct CollisionMetadata
{
    std::string sourceMeshName;
    std::string targetMeshName;
    std::string sourceMaskName;
    std::string targetMaskName;
    CollisionType type;

    static std::vector<CollisionMetadata> DefaultCollisionMetadata();
};

template <class T>
struct CollisionRemoverParams
{
    T vertexOffsetRegularization { T(0.01) };
    T vertexLaplacian { T(50.0) };
    T collisionWeight { T(1.0) };

    int numIterations { 3 };

    //! @set the parameters from Titan Configuration structure
    void SetFromConfiguration(const Configuration& config);

    //! @"export" the parameters to Titan Configuration structure
    Configuration ToConfiguration() const;
};

template <class T>
class CollisionRemover
{
public:
    CollisionRemover();
    ~CollisionRemover();

    CollisionRemover(CollisionRemover&&) = delete;
    CollisionRemover(CollisionRemover&) = delete;
    CollisionRemover& operator=(CollisionRemover&&) = delete;
    CollisionRemover& operator=(const CollisionRemover&) = delete;

    void SetupCollisionMeshes(const std::map<std::string, Mesh<T>>& collisionMeshes,
                              const std::string& deformableMeshName,
                              const std::vector<CollisionMetadata>& collisionData,
                              const std::map<std::string,
                                  std::map<std::string, VertexWeights<T>>>& masks);

    Eigen::Matrix<T, 3, -1> RemoveCollisions(const CollisionRemoverParams<T>& solverParams) const;

private:
    struct Private;
    TITAN_NAMESPACE::Pimpl<Private> m;
};
CARBON_NAMESPACE_END(TITAN_NAMESPACE)
