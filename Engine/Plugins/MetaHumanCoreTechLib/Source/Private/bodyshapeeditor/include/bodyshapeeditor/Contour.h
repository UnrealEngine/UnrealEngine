// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "carbon/common/Defs.h"
#include "carbon/geometry/AABBTree.h"
#include "carbon/io/JsonIO.h"
#include "nls/geometry/BarycentricCoordinates.h"
#include "nls/geometry/Mesh.h"
#include "nls/math/Math.h"

#include "arrayview/ArrayView.h"
#include "arrayview/StringView.h"

#include <string>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

struct Contour
{
    enum type_t
    {
        Circumference, SampledLine, IndexedLine, Axis, Semantic
    };

    type_t type;
    std::string name;
    std::vector<int> vertexId;
    Vector<float> weights;
    Eigen::Vector3f normal;
    Eigen::Vector3f tangentX;
    Eigen::Vector3f tangentY;
    int numRays = 32;
    std::vector<BarycentricCoordinates<float>> BarycentricPoints;
    std::vector<float> ContourPoints;

    static inline std::vector<Contour> FromJSON(const TITAN_NAMESPACE::JsonElement& json)
    {
        std::vector<Contour> contours;
        if (json.Contains("contours") && json["contours"].IsArray())
        {
            for (const auto& item : json["contours"].Array())
            {
                if (!item.Contains("type"))
                {
                    CARBON_CRITICAL("Invalid json file. Missing \"type\" key in one or more element.");
                }

                if (!item.Contains("name"))
                {
                    CARBON_CRITICAL("Invalid json file. Missing \"name\" key in one or more element.");
                }

                Contour result;

                const std::string type = item["type"].Get<std::string>();
                if (type == "Circumference")
                {
                    result.type = Contour::Circumference;
                }
                else if (type == "Axis")
                {
                    result.type = Contour::Axis;
                }
                else if (type == "SampledLine")
                {
                    result.type = Contour::SampledLine;
                }
                else if (type == "IndexedLine")
                {
                    result.type = Contour::IndexedLine;
                }
                else if (type == "Semantic")
                {
                    result.type = Contour::Semantic;
                }
                else
                {
                    CARBON_CRITICAL("Invalid json file. Unknown \"type\" key in one or more element.");
                }

                result.name = item["name"].Get<std::string>();
                if (result.type != Contour::Semantic)
                {
                    result.vertexId = item["vertex"].Get<std::vector<int>>();
                }
                else
                {
                    const std::vector<float> weights = item["weights"].Get<std::vector<float>>();
                    result.weights = Eigen::Map<const Eigen::VectorXf>(weights.data(), weights.size());
                }
                result.numRays = 0;
                std::vector<float> normal{ 0.0f, 0.0f, 0.0f };
                if (item.Contains("rays") && item["rays"].IsInt())
                {
                    result.numRays = item["rays"].Get<int>();
                }
                if (item.Contains("normal") && item["normal"].IsArray())
                {
                    normal = item["normal"].Get<std::vector<float>>();
                }
                result.normal = { normal[0], normal[1], normal[2] };
                if (std::abs(result.normal.x()) > 0.8f)
                {
                    result.tangentX = result.normal.cross(Eigen::Vector3f::UnitY()).normalized();
                }
                else
                {
                    result.tangentX = result.normal.cross(Eigen::Vector3f::UnitX()).normalized();
                }
                result.tangentY = result.normal.cross(result.tangentX).normalized();

                contours.emplace_back(result);
            }
        }
        return contours;
    }

    static inline std::vector<Contour> FromJSON(const std::string& jsonString)
    {
        const TITAN_NAMESPACE::JsonElement json = TITAN_NAMESPACE::ReadJson(jsonString);
        return FromJSON(json);
    }

    static inline Vector<float> GetContourMeasurements(const std::vector<Contour>& contours,
                                                       const Eigen::Matrix<float, 3, -1>& mesh,
                                                       av::ConstArrayView<float> RawControlsView = {})
    {
        Vector<float> result = Vector<float>::Zero(contours.size());
        Eigen::Map<const Eigen::VectorXf> RawControls { RawControlsView.data(), static_cast<Eigen::Index>(RawControlsView.size()) };
        const float minZVal = mesh.row(2).minCoeff();
        const float maxZVal = mesh.row(2).maxCoeff();

        for (size_t i = 0; i < contours.size(); i++)
        {
            const auto& contour = contours[i];
            if (contour.type == Contour::Axis)
            {
                // axis measurement
                float highPoint = maxZVal;
                float lowPoint = minZVal;
                if (contour.vertexId[0] != -1)
                {
                    lowPoint = mesh.row(2)[contour.vertexId[0]];
                }
                if (contour.vertexId[1] != -1)
                {
                    highPoint = mesh.row(2)[contour.vertexId[1]];
                }
                result[i] = highPoint - lowPoint;
            }
            // TODO add actual weights
            else if (contour.type == Contour::Semantic)
            {
                CARBON_ASSERT(RawControls.size() != contour.weights.size(), "Contour.cpp semantic constrain has more weights then raw controls");

                result[i] = RawControls.head(contour.weights.size()).dot(contour.weights) / contour.weights.squaredNorm();
            }
            else
            {
                for (int j = 0; j < static_cast<int>(contour.BarycentricPoints.size()) - 1; j++)
                {
                    result[i] += (contour.BarycentricPoints[j + 1].Evaluate<3>(mesh) - contour.BarycentricPoints[j].Evaluate<3>(mesh)).norm();
                }
            }
        }
        return result;
    }

    static inline void UpdateContourPoints(const Mesh<float>& triangulatedMesh, std::vector<Contour>& contours)
    {
        // go over all contours and trace the rays necessary
        const Eigen::Ref<const Eigen::Matrix3Xf> vertices = triangulatedMesh.Vertices();
        const Eigen::Ref<const Eigen::Matrix3Xf> normals = triangulatedMesh.VertexNormals();

        // create intersection tree for current mesh
        TITAN_NAMESPACE::AABBTree<float> tree(vertices.transpose(),
                                              triangulatedMesh.Triangles().transpose());
        {
            std::shared_ptr<TITAN_NAMESPACE::TaskThreadPool> threadPool = TITAN_NAMESPACE::TaskThreadPool::GlobalInstance(true);

            auto updateContours = [&](int start, int end) {
                    for (int ci = start; ci < end; ++ci)
                    {
                        auto& contour = contours[ci];
                        contour.BarycentricPoints.clear();

                        contour.BarycentricPoints.reserve(contour.numRays);
                        if (contour.type == Contour::Circumference)
                        {
                            // circumference constraint
                            const Eigen::Vector3f vn = normals.col(contour.vertexId[0]);
                            const Eigen::Vector3f vnn = (vn - vn.dot(contour.normal) * contour.normal).normalized();

                            // first shoot a ray in the vertex normal direction to find a center point
                            const auto [initial_fi, initial_bc, initial_distance] = tree.intersectRay(vertices.col(contour.vertexId[0]) - vnn * 0.01f, -vnn);
                            const Eigen::Vector3f origin = vertices.col(contour.vertexId[0]) - vnn * (0.005f + initial_distance * 0.5f);

                            // find all intersections
                            for (int j = 0; j < contour.numRays; j++)
                            {
                                const float angle = (float)j / (float)(contour.numRays) * CARBON_PI * 2.0f;
                                const Eigen::Vector3f direction = std::cos(angle) * contour.tangentY - std::sin(angle) * contour.tangentX;
                                const auto [fi, bc, distance] = tree.intersectRay(origin, direction);
                                if (fi < 0)
                                {
                                    continue;
                                }
                                contour.BarycentricPoints.push_back(BarycentricCoordinates<float>(triangulatedMesh.Triangles().col(fi), bc));
                            }

                            // close the loop
                            if (!contour.BarycentricPoints.empty())
                            {
                                contour.BarycentricPoints.push_back(contour.BarycentricPoints.front());
                            }

                            auto& points = contour.BarycentricPoints;
                            if (points.size() > 2u)
                            {
                                auto v0 = points[0u].Evaluate<3>(vertices);
                                auto v1 = points[1u].Evaluate<3>(vertices);
                                auto v2 = points[2u].Evaluate<3>(vertices);
                                size_t i = 1;                     // i is alway middle point
                                while (i + 2u < points.size())
                                {
                                    v2 = points[i + 1].Evaluate<3>(vertices);
                                    const Eigen::Vector3f e0 = (v1 - v0).normalized();
                                    const Eigen::Vector3f e1 = (v2 - v1).normalized();
                                    if (e0.cross(e1).dot(contour.normal) > 0.0f)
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
                        else if (contour.type == Contour::IndexedLine)
                        {
                            // it's a non sampling constraint
                            for (size_t i = 0; i < contour.vertexId.size(); i++)
                            {
                                // TODO bake this we don't need to add em every time
                                contour.BarycentricPoints.push_back(BarycentricCoordinates<float>({ contour.vertexId[i], contour.vertexId[i],
                                                                                                    contour.vertexId[i] },
                                                                                                  { 1, 0, 0 }));
                            }

                            const Eigen::Vector3f direction = (vertices.col(contour.vertexId[1]) - vertices.col(contour.vertexId[0])).normalized();
                            const Eigen::Vector3f n0 = normals.col(contour.vertexId[0]);
                            const Eigen::Vector3f n1 = normals.col(contour.vertexId[1]);
                            const Eigen::Vector3f tangent = direction.cross((n0 + n1).normalized()).normalized();
                            auto& points = contour.BarycentricPoints;
                            if (points.size() > 2u)
                            {
                                auto v0 = points[0u].Evaluate<3>(vertices);
                                auto v1 = points[1u].Evaluate<3>(vertices);
                                auto v2 = points[2u].Evaluate<3>(vertices);
                                size_t i = 1;                     // i is alway middle point
                                while (i + 2u < points.size())
                                {
                                    v2 = points[i + 1].Evaluate<3>(vertices);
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
                        else if (contour.type == Contour::SampledLine)
                        {
                            // otherwise it's a directional constraint
                            const int raysPerSection = contour.numRays / (static_cast<int>(contour.vertexId.size()) - 1);
                            for (size_t i = 1; i < contour.vertexId.size(); i++)
                            {
                                const Eigen::Vector3f direction = (vertices.col(contour.vertexId[i]) - vertices.col(contour.vertexId[i - 1])).normalized();
                                Eigen::Vector3f n0 = contour.normal;
                                Eigen::Vector3f n1 = contour.normal;
                                if (n0.squaredNorm() == 0.0f)
                                {
                                    n0 = normals.col(contour.vertexId[i - 1]);
                                    n1 = normals.col(contour.vertexId[i]);
                                }
                                const Eigen::Vector3f tangent = direction.cross((n0 + n1).normalized()).normalized();
                                const Eigen::Vector3f n = direction.cross(tangent);

                                // shoot out rays in even steps from o1 to o2, interpolating the direction
                                const Eigen::Vector3f& o1 = vertices.col(contour.vertexId[i - 1]);
                                const Eigen::Vector3f& o2 = vertices.col(contour.vertexId[i]);
                                for (int j = 0; j < raysPerSection; j++)
                                {
                                    const float t = (float)j / (float)(raysPerSection - 1);
                                    const Eigen::Vector3f origin = o1 + t * (o2 - o1);
                                    const auto [fi, bc, distance] = tree.intersectRayBidirectional(origin, n);
                                    if (fi < 0)
                                    {
                                        continue;
                                    }
                                    contour.BarycentricPoints.push_back(BarycentricCoordinates<float>(triangulatedMesh.Triangles().col(fi), bc));
                                }
                                auto& points = contour.BarycentricPoints;
                                if (points.size() > 2u)
                                {
                                    auto v0 = points[0u].Evaluate<3>(vertices);
                                    auto v1 = points[1u].Evaluate<3>(vertices);
                                    auto v2 = points[2u].Evaluate<3>(vertices);
                                    size_t index = 1;                     // index is alway middle point
                                    while (index + 2u < points.size())
                                    {
                                        v2 = points[index + 1].Evaluate<3>(vertices);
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

            threadPool->AddTaskRangeAndWait((int)contours.size(), updateContours);
        }
    }
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
