// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/common/Defs.h>
#include <carbon/geometry/AABBTree.h>
#include <carbon/io/JsonIO.h>
#include <nls/geometry/BarycentricCoordinates.h>
#include <nls/geometry/Mesh.h>
#include <nls/geometry/MeshTools.h>

#include <arrayview/ArrayView.h>
#include <arrayview/StringView.h>

#include <string>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

class BodyMeasurement
{
public:
    enum type_t
    {
        Circumference, SampledLine, IndexedLine, Axis, Semantic
    };

    static std::vector<BodyMeasurement> FromJSON(const JsonElement& json, const Eigen::Matrix3Xf& baseVertices);
    static Eigen::VectorXf GetBodyMeasurements(const std::vector<BodyMeasurement>& measurements,
                                               const Eigen::Matrix<float, 3, -1>& mesh,
                                               const Eigen::VectorXf& RawControls);

    static void UpdateBodyMeasurementPoints(const std::shared_ptr<const Mesh<float>>& topology,
                                            const std::shared_ptr<const Mesh<float>>& mesh,
                                            std::vector<BodyMeasurement>& measurements);

    /**
     * Update all contour points (note that it is the callers responsibility to ensure that
     * @p tree needs to match @p vertices and @p triangles
     */
    static void UpdateBodyMeasurementPoints(std::vector<BodyMeasurement>& measurements,
                                            const std::shared_ptr<const Mesh<float>>& topology,
                                            const std::shared_ptr<const Mesh<float>>& currentMesh,
                                            const std::shared_ptr<MeshTools>& meshTools,
                                            TaskThreadPool* threadPool);

    static BodyMeasurement CreateSemanticMeasurement(const std::string& name, const Eigen::VectorXf& weights);

    Eigen::Matrix3Xf GetMeasurementPoints(const Eigen::Matrix3Xf& vertices, int resampling) const;

    type_t GetType() const { return m_type; }
    const std::string& GetName() const { return m_name; }
    const std::vector<int>& GetVertexIDs() const { return m_vertexIDs; }
    const Eigen::VectorXf& GetWeights() const { return m_weights; }
    const Eigen::Vector3f& GetNormal() const { return m_normal; }
    const std::vector<BarycentricCoordinates<float>>& GetBarycentricCoordinates() const { return m_barycentricCoordinates; }

private:
    type_t m_type;
    std::string m_name;
    std::vector<int> m_vertexIDs;
    Eigen::VectorXf m_weights;
    Eigen::Vector3f m_normal;
    int m_numVertices{};
    std::vector<BarycentricCoordinates<float>> m_barycentricCoordinates;

};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
