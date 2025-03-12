// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/common/Defs.h>
#include <carbon/geometry/AABBTree.h>
#include <carbon/io/JsonIO.h>
#include <nls/geometry/BarycentricCoordinates.h>
#include <nls/geometry/Mesh.h>

#include <arrayview/ArrayView.h>
#include <arrayview/StringView.h>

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
    Eigen::VectorXf weights;
    Eigen::Vector3f normal;
    Eigen::Vector3f tangentX;
    Eigen::Vector3f tangentZ;
    int numRays = 32;
    std::vector<BarycentricCoordinates<float>> BarycentricPoints;
    std::vector<float> ContourPoints;

    static std::vector<Contour> FromJSON(const JsonElement& json);
    static std::vector<Contour> FromJSON(const std::string& jsonString);
    static Eigen::VectorXf GetContourMeasurements(const std::vector<Contour>& contours,
                                                  const Eigen::Matrix<float, 3, -1>& mesh,
                                                  av::ConstArrayView<float> GuiControlsView = {});

    static void UpdateContourPoints(const Mesh<float>& triangulatedMesh,
                                    std::vector<Contour>& contours);

    /**
     * Update all contour points (note that it is the callers responsibility to ensure that
     * @p tree needs to match @p vertices and @p triangles
     */
    static void UpdateContourPoints(std::vector<Contour>& contours,
                                    const Eigen::Matrix3Xf& vertices,
                                    const Eigen::Matrix3Xf& normals,
                                    const Eigen::Matrix3Xi& triangles,
                                    const AABBTree<float>& tree,
                                    TaskThreadPool* threadPool);
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
