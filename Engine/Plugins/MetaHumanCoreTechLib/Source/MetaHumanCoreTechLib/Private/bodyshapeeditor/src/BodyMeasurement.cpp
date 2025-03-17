// Copyright Epic Games, Inc. All Rights Reserved.

#include <bodyshapeeditor/BodyMeasurement.h>
#include <carbon/io/JsonIO.h>
#include <nls/geometry/BarycentricCoordinates.h>
#include <nls/geometry/CatmullRom.h>
#include <nls/geometry/MeshTools.h>
#include <nls/geometry/Mesh.h>
#include <nls/math/Math.h>

#include <string>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

BodyMeasurement BodyMeasurement::CreateSemanticMeasurement(const std::string& name, const Eigen::VectorXf& weights)
{
    BodyMeasurement bodyMeasurement;
    bodyMeasurement.m_type = Semantic;
    bodyMeasurement.m_name = name;
    bodyMeasurement.m_weights = weights;
    bodyMeasurement.m_normal = { 0.0f, 0.0f, 0.0f };
    return bodyMeasurement;
}

std::vector<BodyMeasurement> BodyMeasurement::FromJSON(const JsonElement& json, const Eigen::Matrix3Xf& baseVertices)
{
    std::vector<BodyMeasurement> measurements;
    std::vector<std::string> possibleMeasurementKeys = {"contours", "measurements"};
    std::string measurementKey;
    const int numVertices = (int)baseVertices.cols();

    for (const auto& key : possibleMeasurementKeys)
    {
        if (json.Contains(key) && json[key].IsArray())
        {
            measurementKey = key;
        }
    }

    if (!measurementKey.empty())
    {
        for (const auto& item : json[measurementKey].Array())
        {
            if (!item.Contains("type"))
            {
                CARBON_CRITICAL("Invalid json file. Missing \"type\" key in one or more element.");
            }

            if (!item.Contains("name"))
            {
                CARBON_CRITICAL("Invalid json file. Missing \"name\" key in one or more element.");
            }

            BodyMeasurement result;

            const std::string type = item["type"].Get<std::string>();
            if (type == "Circumference")
            {
                result.m_type = BodyMeasurement::Circumference;
            }
            else if (type == "Axis")
            {
                result.m_type = BodyMeasurement::Axis;
            }
            else if (type == "SampledLine")
            {
                result.m_type = BodyMeasurement::SampledLine;
            }
            else if (type == "IndexedLine")
            {
                result.m_type = BodyMeasurement::IndexedLine;
            }
            else if (type == "Semantic")
            {
                result.m_type = BodyMeasurement::Semantic;
            }
            else
            {
                CARBON_CRITICAL("Invalid json file. Unknown \"type\" key in one or more element.");
            }

            result.m_name = item["name"].Get<std::string>();
            if (result.m_type != BodyMeasurement::Semantic)
            {
                result.m_vertexIDs = item["vertex"].Get<std::vector<int>>();
                if (result.m_type == BodyMeasurement::Axis && result.m_vertexIDs.size() != 2)
                {
                    CARBON_CRITICAL("axis measurement {} needs to contain two vertices", result.m_name);
                }
                for (int i = 0; i < (int)result.m_vertexIDs.size(); ++i)
                {
                    if (result.m_vertexIDs[i] >= numVertices)
                    {
                        CARBON_CRITICAL("invalid vertex id for measurement {} ({}): {} ({} of {})", result.m_name, type, result.m_vertexIDs[i], i, result.m_vertexIDs.size());
                    }
                    if (result.m_vertexIDs[i] < 0)
                    {
                        if (result.m_type == BodyMeasurement::Axis)
                        {
                            if (i == 0)
                            {
                                int lowPointIndex{};
                                baseVertices.row(1).minCoeff(&lowPointIndex);
                                result.m_vertexIDs[i] = lowPointIndex;
                            }
                            else
                            {
                                int highPointIndex{};
                                baseVertices.row(1).maxCoeff(&highPointIndex);
                                result.m_vertexIDs[i] = highPointIndex;
                            }
                        }
                        else
                        {
                            CARBON_CRITICAL("invalid vertex id for measurement {} ({}): {} ({} of {})", result.m_name, type, result.m_vertexIDs[i], i, result.m_vertexIDs.size());
                        }
                    }
                }
            }
            else
            {
                const std::vector<float> weights = item["weights"].Get<std::vector<float>>();
                result.m_weights = Eigen::Map<const Eigen::VectorXf>(weights.data(), weights.size());
            }
            std::vector<float> normal{ 0.0f, 0.0f, 0.0f };
            if (item.Contains("normal") && item["normal"].IsArray())
            {
                normal = item["normal"].Get<std::vector<float>>();
            }
            result.m_normal = { normal[0], normal[1], normal[2] };
            result.m_numVertices = numVertices;

            measurements.emplace_back(result);
        }
    }
    return measurements;
}

Eigen::VectorXf BodyMeasurement::GetBodyMeasurements(const std::vector<BodyMeasurement>& measurements,
                                                     const Eigen::Matrix<float, 3, -1>& mesh,
                                                     const Eigen::VectorXf& RawControls)
{
    Eigen::VectorXf result = Eigen::VectorXf::Zero(measurements.size());

    for (size_t i = 0; i < measurements.size(); i++)
    {
        if ((measurements[i].m_type != Semantic) && (measurements[i].m_numVertices != (int)mesh.cols()))
        {
            CARBON_CRITICAL("mesh does not match measurements");
        }

        const auto& measurement = measurements[i];
        if (measurement.m_type == BodyMeasurement::Axis)
        {
            // axis measurement
            const float lowPoint = mesh(1, measurement.m_vertexIDs[0]);
            const float highPoint = mesh(1, measurement.m_vertexIDs[1]);
            result[i] = highPoint - lowPoint;
        }
        // TODO add actual weights
        else if (measurement.m_type == BodyMeasurement::Semantic)
        {
            CARBON_ASSERT(RawControls.size() >= measurement.m_weights.size(), "measurement.cpp semantic constrain has more weights then raw controls: {} vs {}", RawControls.size(), measurement.m_weights.size());
            result[i] = RawControls.head(measurement.m_weights.size()).dot(measurement.m_weights) / measurement.m_weights.squaredNorm();
        }
        else
        {
            for (int j = 0; j < static_cast<int>(measurement.m_barycentricCoordinates.size()) - 1; j++)
            {
                result[i] += (measurement.m_barycentricCoordinates[j + 1].Evaluate<3>(mesh) - measurement.m_barycentricCoordinates[j].Evaluate<3>(mesh)).norm();
            }
        }
    }
    return result;
}

void BodyMeasurement::UpdateBodyMeasurementPoints(const std::shared_ptr<const Mesh<float>>& topology, const std::shared_ptr<const Mesh<float>>& triangulatedMesh, std::vector<BodyMeasurement>& measurements)
{
    // go over all measurements and trace the rays necessary
    std::shared_ptr<TaskThreadPool> threadPool = TaskThreadPool::GlobalInstance(true);
    auto meshTool = std::make_shared<MeshTools>();
    UpdateBodyMeasurementPoints(measurements, topology, triangulatedMesh, meshTool, threadPool.get());
}

BarycentricCoordinates<float> ClosestFaceCoord(const std::shared_ptr<const Mesh<float>>& topology, const std::shared_ptr<const Mesh<float>>& mesh, const std::shared_ptr<MeshTools>& meshTools, int vtxId, const Eigen::Vector3f& origin)
{
    Eigen::Vector3i indices;
    Eigen::Vector3f weights;
    const auto& result = meshTools->ClosestFaceCoord(topology, mesh, origin, FaceCoord(vtxId));
    if (result.IsVertex())
    {
        indices = Eigen::Vector3i(result.indices[0], result.indices[0], result.indices[0]);
        weights = Eigen::Vector3f(result.weights[0], 0.0f, 0.0f);
    }
    else if (result.IsEdge())
    {
        indices = Eigen::Vector3i(result.indices[0], result.indices[1], result.indices[1]);
        weights = Eigen::Vector3f(result.weights[0], result.weights[1], 0.0f);
    }
    else if (result.IsTriangle())
    {
        indices = Eigen::Vector3i(result.indices[0], result.indices[1], result.indices[2]);
        weights = Eigen::Vector3f(result.weights[0], result.weights[1], result.weights[2]);
    }
    else
    {
        CARBON_CRITICAL("FaceCoord type not supported.");
    }
    return BarycentricCoordinates<float>(indices, weights);
}

void BodyMeasurement::UpdateBodyMeasurementPoints(std::vector<BodyMeasurement>& measurements,
                                                  const std::shared_ptr<const Mesh<float>>& topology,
                                                  const std::shared_ptr<const Mesh<float>>& mesh,
                                                  const std::shared_ptr<MeshTools>& meshTools,
                                                  TaskThreadPool* threadPool)
{
    auto updateMeasurements = [&](int start, int end) {
        for (int ci = start; ci < end; ++ci)
        {
            auto& measurement = measurements[ci];
            measurement.m_barycentricCoordinates.clear();

            measurement.m_barycentricCoordinates.reserve(measurement.m_vertexIDs.size());
            if (measurement.m_type == BodyMeasurement::Circumference)
            {
                // circumference constraint
                const Eigen::Vector3f& pointOnPlane = mesh->Vertices().col(measurement.m_vertexIDs[0]);
                for (int j = 0; j < (int)measurement.m_vertexIDs.size(); j++)
                {
                    Eigen::Vector3f res = mesh->Vertices().col(measurement.m_vertexIDs[j]);
                    float d = (res - pointOnPlane).dot(measurement.m_normal);
                    res = res - d * measurement.m_normal;

                    measurement.m_barycentricCoordinates.push_back(ClosestFaceCoord(topology, mesh, meshTools, measurement.m_vertexIDs[j], res));
                }

                // close the loop
                if (!measurement.m_barycentricCoordinates.empty())
                {
                    measurement.m_barycentricCoordinates.push_back(measurement.m_barycentricCoordinates.front());
                }
            }
            else if (measurement.m_type == BodyMeasurement::IndexedLine)
            {
                // it's a non sampling constraint
                for (size_t i = 0; i < measurement.m_vertexIDs.size(); i++)
                {
                    // TODO bake this we don't need to add em every time
                    measurement.m_barycentricCoordinates.push_back(BarycentricCoordinates<float>({ measurement.m_vertexIDs[i], measurement.m_vertexIDs[i],
                                                                                        measurement.m_vertexIDs[i] },
                                                                                        { 1, 0, 0 }));
                }

                const Eigen::Vector3f direction = (mesh->Vertices().col(measurement.m_vertexIDs[1]) - mesh->Vertices().col(measurement.m_vertexIDs[0])).normalized();
                const Eigen::Vector3f n0 = mesh->VertexNormals().col(measurement.m_vertexIDs[0]);
                const Eigen::Vector3f n1 = mesh->VertexNormals().col(measurement.m_vertexIDs[1]);
                const Eigen::Vector3f tangent = direction.cross((n0 + n1).normalized()).normalized();
                auto& points = measurement.m_barycentricCoordinates;
                if (points.size() > 2u)
                {
                    auto v0 = points[0u].Evaluate<3>(mesh->Vertices());
                    auto v1 = points[1u].Evaluate<3>(mesh->Vertices());
                    auto v2 = points[2u].Evaluate<3>(mesh->Vertices());
                    size_t i = 1;                     // i is alway middle point
                    while (i + 2u < points.size())
                    {
                        v2 = points[i + 1].Evaluate<3>(mesh->Vertices());
                        const Eigen::Vector3f e0 = (v1 - v0).normalized();
                        const Eigen::Vector3f e1 = (v2 - v1).normalized();
                        if (e0.cross(e1).dot(tangent) < 0.0f)
                        {
                            // Convex, pick next point and repeat
                            i++;
                            v0 = v1;
                            v1 = v2;
                        }
                        else
                        {
                            // Concave, remove middle point
                            points.erase(points.begin() + i);
                            v1 = v2;
                        }
                    }
                }
            }
            else if (measurement.m_type == BodyMeasurement::SampledLine)
            {
                const int numSegments = 32;
                const int raysPerSection = numSegments / (static_cast<int>(measurement.m_vertexIDs.size()) - 1);
                for (size_t i = 1; i < measurement.m_vertexIDs.size(); i++)
                {
                    const Eigen::Vector3f direction = (mesh->Vertices().col(measurement.m_vertexIDs[i]) - mesh->Vertices().col(measurement.m_vertexIDs[i - 1])).normalized();
                    Eigen::Vector3f n0 = measurement.m_normal;
                    Eigen::Vector3f n1 = measurement.m_normal;
                    if (n0.squaredNorm() == 0.0f)
                    {
                        n0 = mesh->VertexNormals().col(measurement.m_vertexIDs[i - 1]);
                        n1 = mesh->VertexNormals().col(measurement.m_vertexIDs[i]);
                    }
                    const Eigen::Vector3f tangent = direction.cross((n0 + n1).normalized()).normalized();

                    // shoot out rays in even steps from o1 to o2, interpolating the direction
                    const Eigen::Vector3f& o1 = mesh->Vertices().col(measurement.m_vertexIDs[i - 1]);
                    const Eigen::Vector3f& o2 = mesh->Vertices().col(measurement.m_vertexIDs[i]);
                    for (int j = 0; j < raysPerSection; j++)
                    {
                        const float t = (float)j / (float)(raysPerSection - 1);
                        const Eigen::Vector3f origin = o1 + t * (o2 - o1);

                        measurement.m_barycentricCoordinates.push_back(ClosestFaceCoord(topology, mesh, meshTools, measurement.m_vertexIDs[i], origin));
                    }
                    auto& points = measurement.m_barycentricCoordinates;
                    if (points.size() > 2u)
                    {
                        auto v0 = points[0u].Evaluate<3>(mesh->Vertices());
                        auto v1 = points[1u].Evaluate<3>(mesh->Vertices());
                        auto v2 = points[2u].Evaluate<3>(mesh->Vertices());
                        size_t index = 1;                     // index is alway middle point
                        while (index + 2u < points.size())
                        {
                            v2 = points[index + 1].Evaluate<3>(mesh->Vertices());
                            const Eigen::Vector3f e0 = (v1 - v0).normalized();
                            const Eigen::Vector3f e1 = (v2 - v1).normalized();
                            if (e0.cross(e1).dot(tangent) < 0.0f)
                            {
                                // Convex, pick next point and repeat
                                index++;
                                v0 = v1;
                                v1 = v2;
                            }
                            else
                            {
                                // Concave, remove middle point
                                points.erase(points.begin() + index);
                                v1 = v2;
                            }
                        }
                    }
                }
            }
        }
    };
    if (threadPool) threadPool->AddTaskRangeAndWait((int)measurements.size(), updateMeasurements, 1);
    else updateMeasurements(0, (int)measurements.size());
}

Eigen::Matrix3Xf BodyMeasurement::GetMeasurementPoints(const Eigen::Matrix3Xf& vertices, int resampling) const
{
    Eigen::Matrix3Xf measurementPoints;

    if (GetType() == BodyMeasurement::Axis)
    {
        measurementPoints = Eigen::Matrix3Xf::Zero(3, 2);
        measurementPoints(1, 0) = vertices(1, m_vertexIDs[0]);
        measurementPoints(1, 1) = vertices(1, m_vertexIDs[1]);
    }
    else
    {
        measurementPoints.resize(3, m_barycentricCoordinates.size());
        for (size_t j = 0; j < m_barycentricCoordinates.size(); j++)
        {
            measurementPoints.col(j) = m_barycentricCoordinates[j].Evaluate<3>(vertices);
        }

        if (GetType() == BodyMeasurement::Circumference && resampling > 0)
        {
            CatmullRom<float, 3> catmullRom;
            catmullRom.Set(measurementPoints.leftCols(measurementPoints.cols() - 1), resampling, true);
            measurementPoints = catmullRom.SampledPoints().ControlPoints();
        }
    }
    return measurementPoints;
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
