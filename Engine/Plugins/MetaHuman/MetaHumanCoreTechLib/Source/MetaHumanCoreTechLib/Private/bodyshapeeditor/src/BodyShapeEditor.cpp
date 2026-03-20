// Copyright Epic Games, Inc. All Rights Reserved.

#include <bodyshapeeditor/BodyShapeEditor.h>
#include <bodyshapeeditor/BodyMeasurement.h>
#include <bodyshapeeditor/SerializationHelper.h>
#include <bodyshapeeditor/BodyJointEstimator.h>
#include <rig/RigLogic.h>
#include <rig/TwistSwingLogic.h>
#include <trio/Stream.h>
#include <Eigen/src/Core/Map.h>
#include <arrayview/ArrayView.h>
#include <carbon/Algorithm.h>
#include <carbon/common/Log.h>
#include <carbon/utils/ObjectPool.h>
#include <carbon/utils/StringReplace.h>
#include <carbon/utils/StringUtils.h>
#include <carbon/utils/Timer.h>
#include <filesystem>
#include <optional>
#include <regex>
#include <terse/archives/binary/InputArchive.h>
#include <terse/archives/binary/OutputArchive.h>
#include <rig/BodyGeometry.h>
#include <rig/BodyLogic.h>
#include <rig/RBFLogic.h>
#include <rig/SymmetricControls.h>
#include <rig/SkinningWeightUtils.h>
#include <carbon/common/Defs.h>
#include <nls/Context.h>
#include <nls/Cost.h>
#include <nrr/deformation_models/DeformationModelVertex.h>
#include <nrr/ICPConstraints.h>
#include <nrr/CollisionConstraints.h>
#include <nls/geometry/EulerAngles.h>
#include <nls/geometry/Procrustes.h>
#include <nls/geometry/Quaternion.h>
#include <nls/BoundedVectorVariable.h>
#include <nls/solver/GaussNewtonSolver.h>
#include <nls/DiffData.h>
#include <nls/math/Math.h>
#include <nls/math/ParallelBLAS.h>
#include <nls/VectorVariable.h>
#include <nls/functions/LimitConstraintFunction.h>
#include <nls/functions/ProjectionConstraintFunction.h>
#include <nls/functions/AxisConstraintFunction.h>
#include <nls/functions/LengthConstraintFunction.h>
#include <nls/functions/SubtractFunction.h>
#include <nls/functions/PointPointConstraintFunction.h>
#include <nls/geometry/Mesh.h>
#include <nls/geometry/TriangleBending.h>
#include <nls/geometry/VertexLaplacian.h>
#include <nrr/landmarks/LandmarkConstraints2D.h>

#include <Eigen/src/Core/Matrix.h>
#include <carbon/io/JsonIO.h>


#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

namespace
{
struct SparseMatrixPCA
{
    SparseMatrix<float> mean;
    std::vector<Eigen::MatrixXf> mods;
    std::vector<std::vector<int>> rowsPerPart;
    std::vector<std::vector<int>> colIndicesPerRow;
    Eigen::MatrixXf globalToMods;


    int pcaModCount()
    {
        int i = 0;
        for (const auto& m : mods)
        {
            i += m.cols();
        }
        return i;
    }

    int numColsForRows(const std::vector<int>& rows)
    {
        int totalCols = 0;
        for (int ri : rows)
        {
            totalCols += static_cast<int>(colIndicesPerRow[ri].size());
        }
        return totalCols;
    }

    void ReadFromDNA(const dna::Reader* reader, std::string model_name)
    {
        auto modelStr64 = reader->getMetaDataValue(model_name.c_str());
        if (modelStr64.size() == 0u)
        {
            return;
        }
        auto modelStr = TITAN_NAMESPACE::Base64Decode(std::string { modelStr64.begin(), modelStr64.end() });
        auto stream = pma::makeScoped<trio::MemoryStream>(modelStr.size());
        stream->open();
        stream->write(modelStr.data(), modelStr.size());
        stream->seek(0);
        modelStr.clear();
        terse::BinaryInputArchive<trio::MemoryStream> archive { stream.get() };

        std::vector<std::uint32_t> rows;
        std::vector<std::uint32_t> cols;
        std::vector<float> values;

        SparseMatrix<float>::Index colCount;
        SparseMatrix<float>::Index rowCount;
        archive(colCount);
        archive(rowCount);
        archive(rows);
        archive(cols);
        archive(values);
        CARBON_ASSERT(rows.size() == cols.size(), "Model matrix has wrong entries");
        CARBON_ASSERT(rows.size() == values.size(), "Model matrix has wrong entries");
        std::vector<Eigen::Triplet<float>> triplets;
        triplets.reserve(values.size());
        for (size_t j = 0; j < rows.size(); j++)
        {
            triplets.push_back(Eigen::Triplet<float>(rows[j], cols[j], values[j]));
        }
        mean.resize(rowCount, colCount);
        mean.setFromTriplets(triplets.begin(), triplets.end());

        auto archiveDynMatrix = [&](Eigen::MatrixXf& matrix)
        {
            Eigen::MatrixXf::Index colCount;
            Eigen::MatrixXf::Index rowCount;
            archive(colCount);
            archive(rowCount);
            std::vector<float> values;
            archive(values);
            matrix = Eigen::Map<Eigen::MatrixXf> { values.data(), rowCount, colCount };
        };

        decltype(mods)::size_type modCount;
        archive(modCount);

        mods.resize(modCount);
        for (std::size_t mi = 0u; mi < modCount; ++mi)
        {
            archiveDynMatrix(mods[mi]);
        }

        archive(rowsPerPart);
        archive(colIndicesPerRow);
        archiveDynMatrix(globalToMods);
    }

    void WriteToStream(trio::BoundedIOStream* stream)
    {
        terse::BinaryOutputArchive<trio::BoundedIOStream> archive { stream };
        std::string serializationVersion = ("0.0.2");
        archive(serializationVersion);
        std::vector<std::uint32_t> rows;
        std::vector<std::uint32_t> cols;
        std::vector<float> values;
        for (int k = 0; k < mean.outerSize(); ++k)
        {
            for (SparseMatrix<float>::InnerIterator it(mean, k); it; ++it)
            {
                rows.push_back(it.row());
                cols.push_back(it.col());
                values.push_back(it.value());
            }
        }
        archive(mean.cols());
        archive(mean.rows());
        archive(rows);
        archive(cols);
        archive(values);
        archive(mods.size());
        for (const auto& mod : mods)
        {
            archive(mod.cols());
            archive(mod.rows());
            archive(std::vector<float>(mod.data(), mod.data() + mod.size()));
        }

        archive(rowsPerPart);
        archive(colIndicesPerRow);
        archive(globalToMods.cols());
        archive(globalToMods.rows());
        archive(std::vector<float>(globalToMods.data(), globalToMods.data() + globalToMods.size()));
    }

    void ReadFromStream(trio::BoundedIOStream* stream)
    {
        terse::BinaryInputArchive<trio::BoundedIOStream> archive { stream };
        std::string serializationVersion;
        archive(serializationVersion);

        if (serializationVersion != "0.0.2")
        {
            CARBON_CRITICAL("Serialization version mismatch: expected 0.0.2, got {}", serializationVersion.c_str());
        }

        std::vector<std::uint32_t> rows;
        std::vector<std::uint32_t> cols;
        std::vector<float> values;

        SparseMatrix<float>::Index colCount;
        SparseMatrix<float>::Index rowCount;
        archive(colCount);
        archive(rowCount);
        archive(rows);
        archive(cols);
        archive(values);
        CARBON_ASSERT(rows.size() == cols.size(), "Model matrix has wrong entries");
        std::vector<Eigen::Triplet<float>> triplets;
        triplets.reserve(values.size());
        CARBON_ASSERT(rows.size() == values.size(), "Model matrix has wrong entries");
        for (size_t j = 0; j < rows.size(); j++)
        {
            triplets.push_back(Eigen::Triplet<float>(rows[j], cols[j], values[j]));
        }
        {
            mean.resize(rowCount, colCount);
            mean.setFromTriplets(triplets.begin(), triplets.end());
        }

        auto archiveDynMatrix = [&](Eigen::MatrixXf& matrix)
        {
            Eigen::MatrixXf::Index colCount;
            Eigen::MatrixXf::Index rowCount;
            archive(colCount);
            archive(rowCount);
            std::vector<float> values;
            archive(values);
            matrix = Eigen::Map<Eigen::MatrixXf> { values.data(), rowCount, colCount };
        };

        decltype(mods)::size_type modCount;
        archive(modCount);

        mods.resize(modCount);
        for (std::size_t mi = 0u; mi < modCount; ++mi)
        {
            archiveDynMatrix(mods[mi]);
        }

        archive(rowsPerPart);
        archive(colIndicesPerRow);
        archiveDynMatrix(globalToMods);
    }

    SparseMatrix<float> calculateResult(const Eigen::VectorXf& global)
    {
        auto pcaCoeffAllRegions = globalToMods * global;
        std::size_t inputOffset = 0;
        auto result = mean;
        for (int ri = 0; ri < mods.size(); ++ri)
        {
            const auto& mod = mods[ri];
            auto pcaCoeff = pcaCoeffAllRegions.middleRows(inputOffset, mod.cols()).transpose().array();
            Eigen::VectorXf regionResult = mod.col(0) * pcaCoeff[0];

            for (int mi = 1; mi < mod.cols(); ++mi)
            {
                regionResult += mod.col(mi) * pcaCoeff[mi];
            }

            inputOffset += mod.cols();

            int jOffset = 0;
            for (int i = 0; i < rowsPerPart[ri].size(); ++i)
            {
                const auto rowIndex = rowsPerPart[ri][i];
                for (std::uint16_t j = 0; j < colIndicesPerRow[rowIndex].size(); ++j)
                {
                    const auto ji = colIndicesPerRow[rowIndex][j];
                    result.coeffRef(rowIndex, ji) += regionResult[jOffset];
                    jOffset++;
                }
            }
        }
        return result;
    }
};

template <typename T>
std::shared_ptr<BodyLogic<T>> PoseLogicFromString(const std::vector<std::string>& lines,
    const std::shared_ptr<BodyLogic<T>>& rl,
    const std::shared_ptr<BodyGeometry<T>>& bg,
    const std::vector<int>& coreJoints,
    const std::string controlNamePrefix = "pose_")
{
    // create a copy of the input logic
    std::shared_ptr<BodyLogic<T>> logic = rl->Clone();

    // dof lookup table
    static const std::array<std::string, 6> dofNames = { "tx", "ty", "tz", "rx", "ry", "rz" };
    auto getDofIndex = [&](const std::string& name)
    {
        for (int id = 0; id < 6; id++)
        {
            if (dofNames[id] == name)
            {
                return id;
            }
        }
        return -1;
    };

    // regex splitting line up into [parameter name] [limit min] [limit max] [limit weight] [joint group]
    std::regex parameterEx("(\\S*)\\s*\\[\\s*([+-]?[0-9]*[.]?[0-9]+)\\s*,\\s*([+-]?[0-9]*[.]?[0-9]+),\\s*([+-]?[0-9]*[.]?[0-9]+)\\s*\\]\\s*->\\s*(.*)");
    std::regex jointEx("\\s*([+-]?[0-9]*[.]?[0-9]+)\\s*\\*\\s*(\\w*).([tr][xyz])\\s*,*");

    // go through all lines of the string
    std::smatch res;

    std::vector<Eigen::Triplet<T>> jointTriplets;

    SparseMatrix<T> jointMatrix = logic->GetJointMatrix(0);
    auto replaceAllLR = [](std::string s, char side)
    {
        const std::string from = "_LR";
        const std::string to(1, side);
        size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::string::npos)
        {
            s.replace(pos + 1, from.length() - 1, to);
            pos += to.length();
        }
        return s;
    };

    struct DriverControlDef {
        std::pair<T, T> bounds;
        std::vector<std::tuple<int, int, T>> jointMappings; // jointId, dofId, weight
    };
    std::map<std::string, DriverControlDef> driverControlDefs;

    const auto parseLine = [&](const std::string& line)
    {
        if (std::regex_search(line, res, parameterEx) && (res.size() == 6))
        {
            std::string controlName = res[1].str();
            const T limitMin = static_cast<T>(std::stod(res[2]));
            const T limitMax = static_cast<T>(std::stod(res[3]));
            const std::string jointData = res[5];

            if (controlName.starts_with("pelvis") || controlName.starts_with("root"))
            {
                std::string name = controlNamePrefix + "rigid_" + controlName;

                const int guiIndex = logic->NumGUIControls();
                const int rawIndex = logic->NumRawControls();
                logic->GuiControlNames().push_back(name);
                logic->RawControlNames().push_back(name);
                logic->GuiToRawMapping().push_back({ guiIndex, rawIndex, limitMin, limitMax, 1.0f, 0.0f });
                logic->GuiControlRanges().conservativeResize(2, logic->GuiControlRanges().cols() + 1);
                logic->GuiControlRanges()(0, guiIndex) = limitMin;
                logic->GuiControlRanges()(1, guiIndex) = limitMax;

                jointMatrix.conservativeResize(jointMatrix.rows(), jointMatrix.cols() + 1);

                for (std::sregex_iterator i = std::sregex_iterator(jointData.begin(), jointData.end(), jointEx); i != std::sregex_iterator(); i++)
                {
                    std::smatch jmap = *i;
                    if (jmap.size() == 4)
                    {
                        const int jointId = bg->GetJointIndex(jmap[2]);
                        const int dofId = getDofIndex(jmap[3]);
                        const T weight = static_cast<T>(std::stod(jmap[1]));

                        if ((jointId < 0) || (dofId < 0))
                        {
                            continue;
                        }

                        jointMatrix.coeffRef(jointId * 9 + dofId, rawIndex) = weight;
                    }
                }
            }
            else
            {
                DriverControlDef def;
                def.bounds = {limitMin, limitMax};

                for (std::sregex_iterator i = std::sregex_iterator(jointData.begin(), jointData.end(), jointEx); i != std::sregex_iterator(); i++)
                {
                    std::smatch jmap = *i;
                    if (jmap.size() == 4)
                    {
                        const int jointId = bg->GetJointIndex(jmap[2]);
                        const int dofId = getDofIndex(jmap[3]);
                        const T weight = static_cast<T>(std::stod(jmap[1]));

                        if ((jointId >= 0) && (dofId >= 0))
                        {
                            def.jointMappings.push_back({jointId, dofId, weight});
                        }
                    }
                }

                driverControlDefs[controlName] = def;
            }
        }
    };

    for (const auto& line : lines)
    {
        if (line.empty() || (line[0] == '#'))
        {
            continue;
        }

        if (line.find("_LR") != std::string::npos)
        {
            parseLine(replaceAllLR(line, 'l'));
            parseLine(replaceAllLR(line, 'r'));
        } else
        {
            parseLine(line);
        }
    }

    for (int ji : coreJoints)
    {
        if (ji < 2)
        {
            continue;
        }
        int i = 0;
        const std::string jointName = bg->GetJointNames()[ji];

        T limitMin = static_cast<T>(-CARBON_PI / 8.0);
        T limitMax = static_cast<T>(CARBON_PI / 8.0);

        if(jointName.find("toe_", 0) != std::string::npos)
        {
            continue;
        }

        for (const auto& prefix : { "pinky_0", "ring_0", "index_0", "thumb_0", "middle_0" })
        {
            if (jointName.starts_with(prefix))
            {
                limitMin = static_cast<T>(-0.1);
                limitMax = static_cast<T>(1.2);
                i = 2;
                break;
            }
        }

        for (; i < 3; ++i)
        {
            const int guiIndex = logic->NumGUIControls();
            const int rawIndex = logic->NumRawControls();
            std::string name = controlNamePrefix + "driver_" + jointName + "." + dofNames[3 + i];

            std::string controlKey = jointName + "." + dofNames[3 + i];
            T finalLimitMin = limitMin;
            T finalLimitMax = limitMax;

            auto defIt = driverControlDefs.find(controlKey);
            if (defIt != driverControlDefs.end())
            {
                finalLimitMin = defIt->second.bounds.first;
                finalLimitMax = defIt->second.bounds.second;
            }

            logic->GuiControlNames().push_back(name);
            logic->RawControlNames().push_back(name);
            logic->GuiToRawMapping().push_back({ guiIndex, rawIndex, finalLimitMin, finalLimitMax, 1.0f, 0.0f });
            logic->GuiControlRanges().conservativeResize(2, logic->GuiControlRanges().cols() + 1);
            logic->GuiControlRanges()(0, guiIndex) = finalLimitMin;
            logic->GuiControlRanges()(1, guiIndex) = finalLimitMax;
            jointMatrix.conservativeResize(jointMatrix.rows(), jointMatrix.cols() + 1);

            if (defIt != driverControlDefs.end() && !defIt->second.jointMappings.empty())
            {
                for (const auto& [mappedJointId, mappedDofId, weight] : defIt->second.jointMappings)
                {
                    jointMatrix.coeffRef(mappedJointId * 9 + mappedDofId, rawIndex) = weight;
                }
            }
            else
            {
                jointMatrix.coeffRef(ji * 9 + 3 + i, rawIndex) = 1.0f;
            }
        }
    }

    logic->GetJointMatrix(0) = jointMatrix;

    return logic;
}

void AddKeypointConstraints(
    Cost<float>& cost,
    const DiffDataMatrix<float, 3, -1>& vertices,
    const std::vector<std::pair<int, Eigen::Vector3f>>& keypointCorrespondences,
    const Eigen::VectorXf& vertexMask,
    float weight,
    int maxVertexIndex = -1,
    const std::string& tag = "keypoints")
{
    if (keypointCorrespondences.empty() || weight <= 0.0f)
    {
        return;
    }

    std::vector<std::pair<int, Eigen::Vector3f>> filtered;
    if (maxVertexIndex >= 0)
    {
        for (const auto& kp : keypointCorrespondences)
        {
            if (kp.first >= 0 && kp.first < maxVertexIndex)
            {
                filtered.push_back(kp);
            }
        }
    }
    const auto& keypoints = (maxVertexIndex >= 0) ? filtered : keypointCorrespondences;
    if (keypoints.empty())
    {
        return;
    }

    const int numKeypoints = static_cast<int>(keypoints.size());
    Eigen::VectorXi keypointIndices(numKeypoints);
    Eigen::Matrix<float, 3, -1> keypointTargets(3, numKeypoints);
    Vector<float> keypointWeights = Vector<float>::Ones(numKeypoints);

    const bool hasMask = vertexMask.size() > 0;
    for (int i = 0; i < numKeypoints; ++i)
    {
        keypointIndices[i] = keypoints[i].first;
        keypointTargets.col(i) = keypoints[i].second;
        if (hasMask && keypointIndices[i] < vertexMask.size())
        {
            keypointWeights[i] = vertexMask[keypointIndices[i]];
        }
    }

    cost.Add(PointPointConstraintFunction<float, 3>::Evaluate(
                 vertices, keypointIndices, keypointTargets, keypointWeights, weight),
        1.0f, tag);
}

void AddJointConstraints(
    Cost<float>& cost,
    const std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& worldMatrices,
    const Eigen::Matrix<float, -1, -1, Eigen::RowMajor>& worldMatricesJacobian,
    const std::vector<std::pair<int, Eigen::Vector3f>>& jointCorrespondences,
    const Eigen::VectorXf& jointMask,
    float weight)
{
    if (jointCorrespondences.empty() || weight <= 0.0f)
    {
        return;
    }

    const int numJointConstraints = static_cast<int>(jointCorrespondences.size());
    Eigen::VectorXf jointResiduals(numJointConstraints * 3);
    auto jointJacobian = std::make_shared<Eigen::Matrix<float, -1, -1, Eigen::RowMajor>>(
        numJointConstraints * 3, worldMatricesJacobian.cols());

    for (int i = 0; i < numJointConstraints; ++i)
    {
        const int jointIndex = jointCorrespondences[i].first;
        if (jointIndex >= 0 && jointIndex < static_cast<int>(worldMatrices.size()))
        {
            const Eigen::Vector3f jointPos = worldMatrices[jointIndex].translation();
            const Eigen::Vector3f targetPos = jointCorrespondences[i].second;
            float jointWeight = weight;
            if (jointMask.size() > 0 && jointIndex < static_cast<int>(jointMask.size()))
            {
                jointWeight *= jointMask[jointIndex];
            }
            jointResiduals.segment<3>(i * 3) = jointWeight * (jointPos - targetPos);

            if (worldMatricesJacobian.rows() >= (jointIndex + 1) * 12)
            {
                const int baseRow = jointIndex * 12;
                jointJacobian->row(i * 3 + 0) = jointWeight * worldMatricesJacobian.row(baseRow + 9);
                jointJacobian->row(i * 3 + 1) = jointWeight * worldMatricesJacobian.row(baseRow + 10);
                jointJacobian->row(i * 3 + 2) = jointWeight * worldMatricesJacobian.row(baseRow + 11);
            }
        }
    }
    cost.Add(DiffData<float>(jointResiduals, std::make_shared<DenseJacobian<float>>(jointJacobian, 0)), 1.0f, "joints");
}

void AddViewport2DJointConstraints(
    Cost<float>& cost,
    const std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& worldMatrices,
    const Eigen::Matrix<float, -1, -1, Eigen::RowMajor>& worldMatricesJacobian,
    const Eigen::Matrix4f& projectionMatrix,
    const std::vector<Constraint2D>& constraints2D,
    const Eigen::VectorXf& jointMask,
    float weight,
    const std::string& tag)
{
    int numJointConstraints = 0;
    for (const auto& c : constraints2D)
    {
        if (c.isJoint && c.index >= 0 && c.index < static_cast<int>(worldMatrices.size()))
        {
            ++numJointConstraints;
        }
    }
    if (numJointConstraints == 0)
    {
        return;
    }

    Eigen::VectorXf residuals2D(numJointConstraints * 2);
    std::shared_ptr<Eigen::Matrix<float, -1, -1, Eigen::RowMajor>> jacobian2D;

    const bool hasJointJacobian = worldMatricesJacobian.cols() > 0;
    if (hasJointJacobian)
    {
        jacobian2D = std::make_shared<Eigen::Matrix<float, -1, -1, Eigen::RowMajor>>(
            numJointConstraints * 2, worldMatricesJacobian.cols());
        jacobian2D->setZero();
    }

    int constraintIdx = 0;
    for (const auto& c : constraints2D)
    {
        if (!c.isJoint || c.index < 0 || c.index >= static_cast<int>(worldMatrices.size()))
        {
            continue;
        }

        const Eigen::Vector3f pos3D = worldMatrices[c.index].translation();
        const Eigen::Vector4f clipPos = projectionMatrix * Eigen::Vector4f(pos3D.x(), pos3D.y(), pos3D.z(), 1.0f);
        const float w = clipPos.w();
        if (w <= 0.0f)
        {
            residuals2D.segment<2>(constraintIdx * 2).setZero();
            ++constraintIdx;
            continue;
        }

        const Eigen::Vector2f screenPos(clipPos.x() / w, clipPos.y() / w);
        float constraintWeight = c.weight * weight;
        if (jointMask.size() > 0 && c.index < static_cast<int>(jointMask.size()))
        {
            constraintWeight *= jointMask[c.index];
        }
        residuals2D.segment<2>(constraintIdx * 2) = constraintWeight * (screenPos - c.screenPosition);

        if (jacobian2D)
        {
            const float w2 = w * w;
            Eigen::Matrix<float, 2, 3> dScreen_dPos3D;
            dScreen_dPos3D.row(0) = (projectionMatrix.row(0).head<3>() * w - clipPos.x() * projectionMatrix.row(3).head<3>()) / w2;
            dScreen_dPos3D.row(1) = (projectionMatrix.row(1).head<3>() * w - clipPos.y() * projectionMatrix.row(3).head<3>()) / w2;

            const int baseRow = c.index * 12;
            if (worldMatricesJacobian.rows() >= baseRow + 12)
            {
                Eigen::Matrix<float, 3, -1> dPos3D_dParams(3, worldMatricesJacobian.cols());
                dPos3D_dParams.row(0) = worldMatricesJacobian.row(baseRow + 9);
                dPos3D_dParams.row(1) = worldMatricesJacobian.row(baseRow + 10);
                dPos3D_dParams.row(2) = worldMatricesJacobian.row(baseRow + 11);

                jacobian2D->row(constraintIdx * 2 + 0) = constraintWeight * (dScreen_dPos3D.row(0) * dPos3D_dParams);
                jacobian2D->row(constraintIdx * 2 + 1) = constraintWeight * (dScreen_dPos3D.row(1) * dPos3D_dParams);
            }
        }
        ++constraintIdx;
    }

    if (jacobian2D)
    {
        cost.Add(DiffData<float>(residuals2D, std::make_shared<DenseJacobian<float>>(jacobian2D, 0)), 1.0f, tag);
    }
    else
    {
        cost.Add(DiffData<float>(residuals2D), 1.0f, tag);
    }
}

void AddViewport2DVertexConstraints(
    Cost<float>& cost,
    const DiffDataMatrix<float, 3, -1>& vertices,
    const Eigen::Matrix4f& projectionMatrix,
    const std::vector<Constraint2D>& constraints2D,
    const Eigen::VectorXf& vertexMask,
    float weight,
    int maxVertexIndex = -1,
    const std::string& tag = "constraints_2d_vertices")
{
    const int numVertices = static_cast<int>(vertices.Cols());
    const int vertexLimit = (maxVertexIndex >= 0) ? maxVertexIndex : numVertices;

    int numVertexConstraints = 0;
    for (const auto& c : constraints2D)
    {
        if (!c.isJoint && c.index >= 0 && c.index < vertexLimit)
        {
            ++numVertexConstraints;
        }
    }
    if (numVertexConstraints == 0)
    {
        return;
    }

    Eigen::VectorXf residuals2D(numVertexConstraints * 2);
    std::shared_ptr<Eigen::Matrix<float, -1, -1, Eigen::RowMajor>> jacobian2D;

    const bool hasVertexJacobian = vertices.HasJacobian();
    const int numParams = hasVertexJacobian ? vertices.Jacobian().Cols() : 0;
    jacobian2D = std::make_shared<Eigen::Matrix<float, -1, -1, Eigen::RowMajor>>(
        numVertexConstraints * 2, numParams);
    jacobian2D->setZero();

    int constraintIdx = 0;
    for (const auto& c : constraints2D)
    {
        if (c.isJoint || c.index < 0 || c.index >= vertexLimit)
        {
            continue;
        }

        const Eigen::Vector3f pos3D = vertices.Matrix().col(c.index);
        const Eigen::Vector4f clipPos = projectionMatrix * Eigen::Vector4f(pos3D.x(), pos3D.y(), pos3D.z(), 1.0f);
        const float w = clipPos.w();
        if (w <= 0.0f)
        {
            residuals2D.segment<2>(constraintIdx * 2).setZero();
            ++constraintIdx;
            continue;
        }

        const Eigen::Vector2f screenPos(clipPos.x() / w, clipPos.y() / w);
        float constraintWeight = c.weight * weight;
        if (vertexMask.size() > 0 && c.index < static_cast<int>(vertexMask.size()))
        {
            constraintWeight *= vertexMask[c.index];
        }
        residuals2D.segment<2>(constraintIdx * 2) = constraintWeight * (screenPos - c.screenPosition);

        if (hasVertexJacobian)
        {
            const float w2 = w * w;
            Eigen::Matrix<float, 2, 3> dScreen_dPos3D;
            dScreen_dPos3D.row(0) = (projectionMatrix.row(0).head<3>() * w - clipPos.x() * projectionMatrix.row(3).head<3>()) / w2;
            dScreen_dPos3D.row(1) = (projectionMatrix.row(1).head<3>() * w - clipPos.y() * projectionMatrix.row(3).head<3>()) / w2;

            const int baseRow = c.index * 3;
            Eigen::Matrix<float, 3, -1> dPos3D_dParams(3, numParams);
            for (int r = 0; r < 3; ++r)
            {
                const Eigen::SparseVector<float> row = vertices.Jacobian().Row(baseRow + r);
                dPos3D_dParams.row(r).setZero();
                for (Eigen::SparseVector<float>::InnerIterator it(row); it; ++it)
                {
                    dPos3D_dParams(r, static_cast<int>(it.index())) = it.value();
                }
            }

            jacobian2D->row(constraintIdx * 2 + 0) = constraintWeight * (dScreen_dPos3D.row(0) * dPos3D_dParams);
            jacobian2D->row(constraintIdx * 2 + 1) = constraintWeight * (dScreen_dPos3D.row(1) * dPos3D_dParams);
        }
        ++constraintIdx;
    }

    if (jacobian2D)
    {
        cost.Add(DiffData<float>(residuals2D, std::make_shared<DenseJacobian<float>>(jacobian2D, 0)), 1.0f, tag);
    }
    else
    {
        cost.Add(DiffData<float>(residuals2D), 1.0f, tag);
    }
}

void AddViewport2DConstraints(
    Cost<float>& cost,
    const DiffDataMatrix<float, 3, -1>& vertices,
    const std::vector<Eigen::Transform<float, 3, Eigen::Affine>>* worldMatrices,
    const Eigen::Matrix<float, -1, -1, Eigen::RowMajor>* worldMatricesJacobian,
    const std::vector<ViewportConstraints2D>& viewportConstraints2D,
    const Eigen::VectorXf& vertexMask,
    const Eigen::VectorXf& jointMask,
    float weight,
    int maxVertexIndex = -1)
{
    for (size_t viewportIdx = 0; viewportIdx < viewportConstraints2D.size(); ++viewportIdx)
    {
        const auto& [projectionMatrix, constraints2D] = viewportConstraints2D[viewportIdx];
        if (constraints2D.empty() || projectionMatrix.isIdentity())
        {
            continue;
        }

        const std::string viewportSuffix = "_v" + std::to_string(viewportIdx);

        if (worldMatrices && worldMatricesJacobian)
        {
            AddViewport2DJointConstraints(
                cost, *worldMatrices, *worldMatricesJacobian,
                projectionMatrix, constraints2D, jointMask, weight,
                "constraints_2d_joints" + viewportSuffix);
        }

        AddViewport2DVertexConstraints(
            cost, vertices, projectionMatrix, constraints2D,
            vertexMask, weight, maxVertexIndex,
            "constraints_2d_vertices" + viewportSuffix);
    }
}

void AddLandmark2DConstraints(
    Cost<float>& cost,
    const DiffDataMatrix<float, 3, -1>& vertices,
    const Eigen::Matrix<float, 3, -1>& normals,
    const LandmarkConstraints2D<float>* landmarkConstraints,
    float weight)
{
    if (!landmarkConstraints || weight <= 0.0f)
    {
        return;
    }
    cost.Add(landmarkConstraints->Evaluate(vertices, normals), weight, true);
}
	
void UpdateLandmarkConstraintsConfig(LandmarkConstraints2D<float>* landmarkConstraints, const BodyShapeEditor::SolveConfiguration& options)
{
	if (landmarkConstraints)
	{
		Configuration currentConfig = landmarkConstraints->GetConfiguration();
		currentConfig["landmarksWeight"] = options.weights.landmark2D;
		currentConfig["innerLipWeight"] = options.weights.innerLip;
		currentConfig["curveResampling"] = options.curveResampling;
		landmarkConstraints->SetConfiguration(currentConfig);
	}
}

constexpr float scaleTolerence = 1e-9f;

Eigen::Matrix<float, 3, -1> ScaleVertices(const Eigen::Matrix<float, 3, -1>& vertices, float scale)
{
    Eigen::Matrix<float, 3, -1> scaledVertices = vertices;
    
    if (std::abs(scale - 1.0f) >= scaleTolerence)
    {
        scaledVertices *= scale;
    }
    return scaledVertices;
}

DiffDataMatrix<float, 3, -1> ScaleVertices(const DiffDataMatrix<float, 3, -1>& vertices, float scale)
{
    if (std::abs(scale - 1.0f) < scaleTolerence) 
    {
        return DiffDataMatrix<float, 3, -1>(vertices.Rows(), vertices.Cols(), vertices.Clone());
    }

    if (vertices.HasJacobian()) {
        return DiffDataMatrix<float, 3, -1>(
            vertices.Rows(),
            vertices.Cols(),
            DiffData<float>(scale * vertices.Value(), vertices.Jacobian().Scale(scale))
        );
    } else {
        return DiffDataMatrix<float, 3, -1>(
            vertices.Rows(),
            vertices.Cols(),
            DiffData<float>(scale * vertices.Value())
        );
    }
}

void ScaleJointMatrices(std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& jointMatrices, float scale)
{
    if (std::abs(scale - 1.0f) < scaleTolerence) 
    {
        return;
    }
    
    for (int i = 0; i < jointMatrices.size(); i++)
    {
        jointMatrices[i].translation() *= scale;
    }
}

void ScaleJointMatrices(std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& jointMatrices, Eigen::Matrix<float, -1, -1, Eigen::RowMajor>& jointMatricesJacobian, float scale)
{
    if (std::abs(scale - 1.0f) < scaleTolerence) {
        return;
    }

    for (auto& mat : jointMatrices)
    {
        mat.translation() *= scale;
    }

    // Scaling jacobian translation indices 9, 10, 11 per joint
    const int numJoints = static_cast<int>(jointMatrices.size());
    for (int jointIndex = 0; jointIndex < numJoints; ++jointIndex)
    {
        const int baseRow = jointIndex * 12;
        if (jointMatricesJacobian.rows() >= baseRow + 12)
        {
            jointMatricesJacobian.row(baseRow + 9) *= scale;
            jointMatricesJacobian.row(baseRow + 10) *= scale;
            jointMatricesJacobian.row(baseRow + 11) *= scale;
        }
    }
};

} // namespace

struct BodyShapeEditor::State::Private
{
    Eigen::VectorXf RawControls;
    Eigen::Matrix<float, 3, -1> VertexDeltas;
    Eigen::Matrix<float, 3, -1> JointDeltas;
    float VertexDeltaScale { 1.0f };

    Eigen::VectorXf GuiControls;
    std::vector<Mesh<float>> RigMeshes;
    std::vector<Eigen::Transform<float, 3, Eigen::Affine>> JointBindMatrices;
    std::vector<BodyMeasurement> Constraints;
    Eigen::VectorXf ConstraintMeasurements;
    //! user specified target measurements
    std::vector<std::pair<int, float>> TargetMeasurements;
    bool UseSymmetry = true;
    float SemanticWeight = 10.0f;
    bool FloorOffsetApplied = true;
    std::string ModelVersion;
    bool EvaluatePose = true;

    // tmp
    //! gui controls prior (e.g. from blending or from template2MH)
    Eigen::VectorXf GuiControlsPrior;
    SparseMatrix<float> CustomSkinning;

    //! locked control indices (controls that should not be modified during solving)
    std::vector<int> LockedControlIndices;

    //! world matrices from last evaluation
    std::vector<Eigen::Transform<float, 3, Eigen::Affine>> WorldMatrices;

    //! face state for joint face/body solve
    std::optional<PatchBlendModel<float>::State> faceState;

    //! face blend amount (0 = no face deformation, 1 = full face deformation)
    float faceBlend = 1.0f;

    float ScaleFactor = 1.0f;
};

BodyShapeEditor::State::State()
    : m { new Private() }
{
}

BodyShapeEditor::State::~State()
{
}

BodyShapeEditor::State::State(const State& other)
    : m(new Private(*other.m))
{
}

void BodyShapeEditor::State::SetSymmetry(const bool sym) { m->UseSymmetry = sym; }
bool BodyShapeEditor::State::GetSymmetric() const { return m->UseSymmetry; }
float BodyShapeEditor::State::GetSemanticWeight() { return m->SemanticWeight; }
void BodyShapeEditor::State::SetSemanticWeight(float weight) { m->SemanticWeight = weight; }
bool BodyShapeEditor::State::GetApplyFloorOffset() const { return m->FloorOffsetApplied; }
void BodyShapeEditor::State::SetApplyFloorOffset(bool floorOffset) { m->FloorOffsetApplied = floorOffset; }
void BodyShapeEditor::State::SetVertexInfluenceWeights(const SparseMatrix<float>& vertexInfluenceWeights) {m->CustomSkinning = vertexInfluenceWeights;}
float BodyShapeEditor::State::VertexDeltaScale() const { return m->VertexDeltaScale; }
void BodyShapeEditor::State::SetVertexDeltaScale(float VertexDeltaScale) { m->VertexDeltaScale = VertexDeltaScale; }
bool BodyShapeEditor::State::GetEvaluatePose() const { return m->EvaluatePose; }
void BodyShapeEditor::State::SetEvaluatePose(bool evaluatePose) { m->EvaluatePose = evaluatePose; }

void BodyShapeEditor::State::SetGuiControls(const Eigen::VectorXf& guiControls) { m->GuiControls = guiControls; }
const Eigen::VectorXf& BodyShapeEditor::State::GetGuiControls() const { return m->GuiControls; }
const Eigen::VectorXf& BodyShapeEditor::State::GetRawControls() const { return m->RawControls; }

float BodyShapeEditor::State::GetUniformScale() const { return m->ScaleFactor; }
void BodyShapeEditor::State::SetUniformScale(float scale) { m->ScaleFactor = scale; }

void BodyShapeEditor::State::SetLockedControlIndices(const std::vector<int>& indices)
{
    m->LockedControlIndices = indices;
}

void BodyShapeEditor::State::ClearLockedControls()
{
    m->LockedControlIndices.clear();
}

const std::vector<int>& BodyShapeEditor::State::GetLockedControlIndices() const { return m->LockedControlIndices; }

PatchBlendModel<float>::State* BodyShapeEditor::State::GetFaceState() { return m->faceState ? &*m->faceState : nullptr; }
const PatchBlendModel<float>::State* BodyShapeEditor::State::GetFaceState() const { return m->faceState ? &*m->faceState : nullptr; }

float BodyShapeEditor::State::GetFaceBlend() const { return m->faceBlend; }
void BodyShapeEditor::State::SetFaceBlend(float blend) { m->faceBlend = std::clamp(blend, 0.0f, 1.0f); }

const Eigen::Matrix<float, 3, -1>& BodyShapeEditor::State::GetVertexDeltas() const { return m->VertexDeltas; }
void BodyShapeEditor::State::SetVertexDeltas(const Eigen::Matrix<float, 3, -1>& vertexDeltas) { m->VertexDeltas = vertexDeltas; }

const Mesh<float>& BodyShapeEditor::State::GetMesh(int lod) const
{
    return m->RigMeshes[static_cast<size_t>(lod)];
}

const std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& BodyShapeEditor::State::GetJointBindMatrices() const
{
    return m->JointBindMatrices;
}

const std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& BodyShapeEditor::State::GetWorldMatrices() const
{
    return m->WorldMatrices;
}

const Eigen::VectorXf& BodyShapeEditor::State::GetNamedConstraintMeasurements() const
{
    if (m->ConstraintMeasurements.size() == 0)
    {
        m->ConstraintMeasurements = BodyMeasurement::GetBodyMeasurements(m->Constraints, m->RigMeshes[0].Vertices(), m->RawControls);
    }
    
    return m->ConstraintMeasurements;
}

Eigen::Matrix3Xf BodyShapeEditor::State::GetContourVertices(int ConstraintIndex) const
{
    if (m->Constraints.size() <= ConstraintIndex)
    {
        CARBON_CRITICAL("Invalid ConstraintIndex");
    }
    return m->Constraints[ConstraintIndex].GetMeasurementPoints();
}

Eigen::Matrix3Xf BodyShapeEditor::State::GetContourDebugVertices(int ConstraintIndex) const
{
    if (m->Constraints.size() <= ConstraintIndex)
    {
        CARBON_CRITICAL("Invalid ConstraintIndex");
    }
    return m->Constraints[ConstraintIndex].GetMeasurementDebugPoints(m->RigMeshes[0].Vertices());
}

void BodyShapeEditor::State::Reset()
{
    m->RawControls.setZero();
    m->VertexDeltas.setZero();
    m->GuiControls.setZero();
    m->TargetMeasurements.clear();
    m->VertexDeltaScale = 1.0f;
    m->GuiControlsPrior.setZero();
    m->faceState.reset();
}

int BodyShapeEditor::State::GetConstraintNum() const
{
    return static_cast<int>(m->Constraints.size());
}

const std::string& BodyShapeEditor::State::GetConstraintName(int ConstraintIndex) const
{
    if (m->Constraints.size() <= ConstraintIndex)
    {
        CARBON_CRITICAL("Invalid ConstraintIndex");
    }
    return m->Constraints[ConstraintIndex].GetName();
}

bool BodyShapeEditor::State::GetConstraintTarget(int ConstraintIndex, float& OutTarget) const
{
    auto it = std::find_if(m->TargetMeasurements.begin(), m->TargetMeasurements.end(),
        [ConstraintIndex](const std::pair<int, float>& el)
        {
            return el.first == ConstraintIndex;
        });

    if (it != m->TargetMeasurements.end())
    {
        OutTarget = it->second;
        if (ConstraintIndex < m->Constraints.size() && m->Constraints[ConstraintIndex].GetType() != BodyMeasurement::Semantic && m->ScaleFactor != 0.f)
        {
            OutTarget = it->second * m->ScaleFactor;
        }
        return true;
    }

    return false;
}

void BodyShapeEditor::State::SetConstraintTarget(int ConstraintIndex, float Target)
{
    if (m->Constraints.size() <= ConstraintIndex)
    {
        CARBON_CRITICAL("Invalid ConstraintIndex");
    }

    // Scale constraint target back to model space if not semantic
    float scaledTarget = Target;
    if (ConstraintIndex < m->Constraints.size() && m->Constraints[ConstraintIndex].GetType() != BodyMeasurement::Semantic && m->ScaleFactor != 0.f)
    {
        scaledTarget = Target / m->ScaleFactor;
    }

    std::pair<int, float> TargetMeasurement { ConstraintIndex, scaledTarget };
    auto it = std::lower_bound(m->TargetMeasurements.begin(), m->TargetMeasurements.end(), TargetMeasurement,
        [](const std::pair<int, float>& elA, const std::pair<int, float>& elB)
        {
            return elA.first < elB.first;
        });

    if (it != m->TargetMeasurements.end())
    {
        if (it->first == ConstraintIndex)
        {
            it->second = scaledTarget;
            return;
        }
    }
    m->TargetMeasurements.insert(it, TargetMeasurement);
}

void BodyShapeEditor::State::RemoveConstraintTarget(int ConstraintIndex)
{
    if (m->Constraints.size() <= ConstraintIndex)
    {
        CARBON_CRITICAL("Invalid ConstraintIndex");
    }
    auto it = std::find_if(m->TargetMeasurements.begin(), m->TargetMeasurements.end(),
        [ConstraintIndex](const std::pair<int, float>& el)
        {
            return el.first == ConstraintIndex;
        });

    if (it != m->TargetMeasurements.end())
    {
        m->TargetMeasurements.erase(it);
    }
}

struct BodyShapeEditor::Private
{
    std::unique_ptr<SymmetricControls<float>> symControls;
    std::shared_ptr<BodyLogic<float>> poseLogic;
    int numBaseRawControls = 0;
    int numBaseGuiControls = 0;
    std::shared_ptr<RBFLogic<float>> rbfLogic;
    std::shared_ptr<TwistSwingLogic<float>> twistSwingLogic;
    std::shared_ptr<BodyGeometry<float>> rigGeometry;
    std::shared_ptr<BodyGeometry<float>> combinedBodyArchetypeRigGeometry;
    std::vector<Eigen::VectorX<std::uint16_t>> jointGroupInputIndices;
    std::vector<Eigen::VectorX<std::uint16_t>> jointGroupOutputIndices;
    std::vector<Eigen::VectorX<std::uint16_t>> jointGroupLODs;
    std::string ModelVersion;
    std::vector<BodyMeasurement> Constraints;
    std::vector<std::pair<std::vector<std::string>, std::vector<std::string>>> solveSteps;
    std::vector<int> localIndices;
    std::vector<int> localShapeIndices;
    std::vector<int> localSkeletonIndices;
    std::vector<int> globalIndices;
    std::vector<int> poseIndices;
    std::vector<int> rawLocalIndices;
    std::vector<int> rawPoseIndices;
    std::vector<std::vector<int>> bodyToCombinedMapping;
    std::vector<std::map<int, int>> combinedToBodyMapping;
    std::shared_ptr<const LodGeneration<float>> combinedLodGenerationData;
    std::vector<Eigen::Matrix<int, 3, -1>> meshTriangles;
    SparseMatrix<float> gwm;
    ObjectPool<BodyGeometry<float>::State> StatePool;
    ObjectPool<BodyGeometry<float>::State> StatePoolJacobian;
    std::shared_ptr<Mesh<float>> triTopology;
    std::shared_ptr<HalfEdgeMesh<float>> heTopology;
    std::shared_ptr<TaskThreadPool> threadPool;
    std::vector<float> minMeasurementInput;
    std::vector<float> maxMeasurementInput;
	std::vector<std::pair<float, float>> variableMinMeasurementInput;
	std::vector<std::pair<float, float>> variableMaxMeasurementInput;
	int heightConstraintIndex = -1;

    std::vector<int> combinedFittingIndices;
    std::vector<std::vector<int>> neckSeamIndices;
    std::vector<BodyShapeEditor::Keypoint> keypoints;
    std::vector<int> fitToTargetIndices;

    std::map<std::string, SparseMatrixPCA> skinningModels; 

    SparseMatrixPCA rbfPCA;
    SparseMatrixPCA skinWeightsPCA;
    //! region names
    std::vector<std::string> regionNames;

    //! map of skeleton pca region to affectedJoints
    std::map<std::string, std::set<int>> regionToJoints;
    //! map of skeleton pca region to raw controls
    std::map<std::string, std::vector<int>> skeletonPcaControls;
    //! map of shape pca region to raw controls
    std::map<std::string, std::vector<int>> shapePcaControls;
    //! symmetric mapping of pca regions
    std::map<std::string, std::string> symmetricPartMapping;
    //! mapping from raw to gui controls
    std::vector<int> rawToGuiControls;
    //! mapping from gui to raw controls
    std::vector<int> guiToRawControls;
    //! linear matrix mapping gui to raw controls: rawControls = guiToRawMapping * guiControls
    Eigen::SparseMatrix<float, Eigen::RowMajor> guiToRawMappingMatrix;
    // Eigen::MatrixXf guiToRawMappingMatrix;
    //! matrix to solve from raw to global gui controls
    Eigen::MatrixX<float> rawToGlobalGuiControlsSolveMatrix;
    //! vertex mask for each pca part
    std::map<std::string, VertexWeights<float>> partWeights;

    //! identity vertex evaluation matrix from raw controls
    Eigen::SparseMatrix<float, Eigen::RowMajor> identityVertexEvaluationMatrix;
    //! identity joint evlauation matrix from raw controls
    Eigen::SparseMatrix<float, Eigen::RowMajor> identityJointEvaluationMatrix;
    //! identity vertex evaluation matrix from symmetric controls
    Eigen::SparseMatrix<float, Eigen::RowMajor> symmetricIdentityVertexEvaluationMatrix;

    BodyJointEstimator jointEstimator;

    int floorIndex { -1 };
    int rbfControlOffset { 0 };

    void CalculateCombinedLods(BodyShapeEditor::State& state) const;
    std::vector<int> maxSkinWeights = { 12, 8, 8, 4 };
    std::vector<std::map<std::string, std::map<std::string, float>>> jointSkinningWeightLodPropagationMap;
    std::vector<SnapConfig<float>> skinningWeightSnapConfigs;

    //! calculate the skinning weight snap config for the specified lod
    SnapConfig<float> CalcNeckSeamSkinningWeightsSnapConfig(int lod) const;

    //! face PatchBlendModel for joint head/body solve (pre-reduced to face mesh vertices only)
    std::shared_ptr<PatchBlendModel<float>> facePatchBlendModel;
    int numFaceVertices = 0;

    public:
        static constexpr int32_t MagicNumber = 0x8c3b5f5e;
	void SetMinMaxMeasurements(const State& State);
	void ScaleMinMaxMeasurements(const State& State);
};

BodyShapeEditor::~BodyShapeEditor()
{
    delete m;
}

BodyShapeEditor::BodyShapeEditor()
    : m { new Private() }
{
}

int BodyShapeEditor::GetNumLOD0MeshVertices(bool bInCombined) const
{
	if (bInCombined)
	{
		return m->rigGeometry->GetMesh(0).NumVertices();
	}
	else
	{
		return static_cast<int>(m->bodyToCombinedMapping[0].size());
	}
}

const Eigen::Matrix<int, 3, -1>& BodyShapeEditor::GetMeshTriangles(int lod) const
{
    return m->meshTriangles[lod];
}

std::vector<std::string> BodyShapeEditor::GetPartWeightNames() const
{
    std::vector<std::string> names;
    names.reserve(m->partWeights.size());
    for (const auto& [name, weights] : m->partWeights)
    {
        names.push_back(name);
    }
    return names;
}

const VertexWeights<float>* BodyShapeEditor::GetPartWeight(const std::string& name) const
{
    auto it = m->partWeights.find(name);
    if (it != m->partWeights.end())
    {
        return &it->second;
    }
    return nullptr;
}

const std::vector<BodyShapeEditor::Keypoint>& BodyShapeEditor::GetKeypoints() const
{
    return m->keypoints;
}

const std::vector<int>& BodyShapeEditor::GetMaxSkinWeights() const
{
    return m->maxSkinWeights;
}

void BodyShapeEditor::SetMaxSkinWeights(const std::vector<int>& maxSkinWeights) { m->maxSkinWeights = maxSkinWeights; }


void BodyShapeEditor::SetThreadPool(const std::shared_ptr<TaskThreadPool>& threadPool) { m->threadPool = threadPool; }

void BodyShapeEditor::SetFacePatchBlendModel(std::shared_ptr<PatchBlendModel<float>> facePatchModel)
{
    m->facePatchBlendModel = std::move(facePatchModel);
    m->numFaceVertices = m->facePatchBlendModel ? m->facePatchBlendModel->NumVertices() : 0;
}

Eigen::Vector3f BodyShapeEditor::GetModelMeshExtents() const
{
    Eigen::Vector3f ModelMeshExtents(100.f, 170.f, 40.f);
    if (m->rigGeometry) 
    {
        const Eigen::Matrix3Xf& mv = m->rigGeometry->GetMesh(0).Vertices();
        ModelMeshExtents = mv.rowwise().maxCoeff() - mv.rowwise().minCoeff();
    }
    return ModelMeshExtents;
}

void BodyShapeEditor::Private::CalculateCombinedLods(BodyShapeEditor::State& state) const
{
    if (combinedLodGenerationData)
    {
        std::map<std::string, Eigen::Matrix<float, 3, -1>> lod0Vertices, higherLodVertices;
        const auto baseMeshes = combinedLodGenerationData->Lod0MeshNames();
        if (baseMeshes.size() != 1)
        {
            CARBON_CRITICAL("There should be 1 lod 0 mesh for the combined body model");
        }
        lod0Vertices[baseMeshes[0]] = state.m->RigMeshes[0].Vertices();

        bool bCalculatedLods = combinedLodGenerationData->Apply(lod0Vertices, higherLodVertices);
        if (!bCalculatedLods)
        {
            CARBON_CRITICAL("Failed to generate lods for the combined body model");
        }
        for (const auto& lodVertices : higherLodVertices)
        {
            int lod = combinedLodGenerationData->LodForMesh(lodVertices.first);
            state.m->RigMeshes[static_cast<size_t>(lod)].SetVertices(lodVertices.second);
            state.m->RigMeshes[static_cast<size_t>(lod)].CalculateVertexNormals(true, VertexNormalComputationType::AreaWeighted, /*stableNormalize=*/true);
        }
    }
}

std::shared_ptr<BodyShapeEditor::State> BodyShapeEditor::CreateState() const
{
    auto state = std::shared_ptr<State>(new State());
    state->m->GuiControls = Eigen::VectorX<float>::Zero(m->poseLogic->NumGUIControls());
    state->m->Constraints = m->Constraints;
    state->m->JointBindMatrices = m->rigGeometry->GetBindMatrices();
    state->m->JointDeltas = Eigen::Matrix<float, 3, -1>::Zero(3,m->rigGeometry->NumJoints());
    state->m->VertexDeltas = Eigen::Matrix<float,3 , -1>::Zero(3, m->rigGeometry->GetMesh(0).Vertices().cols());
    state->m->ModelVersion = m->ModelVersion;

    if (m->facePatchBlendModel)
    {
        state->m->faceState = m->facePatchBlendModel->CreateState();
    }

    EvaluateState(*state);
    return state;
}

void BodyShapeEditor::EvaluateState(State& State) const
{
    State.m->CustomSkinning.resize(0, 0);
    Eigen::VectorXf GuiControls = State.m->GuiControls;
    if (!State.m->EvaluatePose)
    {
        for (int poseIndex : m->poseIndices)
        {
            if (poseIndex < GuiControls.size())
            {
                GuiControls[poseIndex] = 0.0;    
            }
        }
    }	
    State.m->RawControls = m->poseLogic->EvaluateRawControls(GuiControls).Value();
    Eigen::Matrix3Xf vertices;
    bool isInPose = State.m->RawControls(m->rawPoseIndices).squaredNorm() > 0;

    // Compute face offset if face PatchBlendModel is present and has state
    Eigen::Matrix<float, 3, -1> faceOffset;
    bool hasFaceOffset = false;
    if (m->facePatchBlendModel && State.m->faceState)
    {
        Eigen::Matrix<float, 3, -1> faceVertices = m->facePatchBlendModel->DeformedVertices(*State.m->faceState);
        const Eigen::Matrix<float, 3, -1>& baseVertices = m->facePatchBlendModel->BaseVertices();
        faceOffset = faceVertices - baseVertices;
        hasFaceOffset = true;
    }

    if (isInPose)
    {
        // evaluate using riglogic when poses are activated
        BodyGeometry<float>::State geometryState;
        const DiffData<float> joints = m->poseLogic->EvaluateJoints(0, State.m->RawControls);
        const DiffData<float> rbfPsd = m->rbfLogic->EvaluatePoseControlsFromJoints(joints, true);
        const DiffData<float> rbfJoints = m->poseLogic->EvaluateRbfJoints(0, rbfPsd);
        const DiffData<float> twistedJoints = m->twistSwingLogic->EvaluateJointsFromJoints(joints + rbfJoints);

        // Build combined offset from vertex deltas and face offset
        const int totalVertices = m->rigGeometry->GetMesh(0).NumVertices();
        Eigen::Matrix<float, 3, -1> fullOffset = Eigen::Matrix<float, 3, -1>::Zero(3, totalVertices);

        if (State.m->VertexDeltas.size() > 0)
        {
            fullOffset = State.m->VertexDeltaScale * State.m->VertexDeltas;
        }
        if (hasFaceOffset && State.m->faceBlend > 0.0f)
        {
            fullOffset.leftCols(m->numFaceVertices) += State.m->faceBlend * faceOffset;
        }

        if (fullOffset.squaredNorm() > 0)
        {
            m->rigGeometry->EvaluateBodyGeometryWithOffset(0, fullOffset, twistedJoints, State.m->RawControls, geometryState);
        }
        else
        {
            m->rigGeometry->EvaluateBodyGeometry(0, twistedJoints, State.m->RawControls, geometryState);
        }
        vertices = geometryState.Vertices().Matrix();
        State.m->WorldMatrices = geometryState.GetWorldMatrices();
    }
    else
    {
        // use linear matrix for activation
        const int numVertices = m->rigGeometry->GetMesh(0).NumVertices();
        Eigen::VectorXf rawLocalControls = State.m->RawControls(m->rawLocalIndices);
        if (m->threadPool)
        {
            vertices.resize(3, numVertices);
            ParallelNoAliasGEMV<float>(vertices.reshaped(), m->identityVertexEvaluationMatrix, rawLocalControls, m->threadPool.get());
            if (((int)State.m->VertexDeltas.cols() == m->rigGeometry->GetMesh(0).NumVertices()) && (State.m->VertexDeltaScale > 0))
            {
                vertices += m->rigGeometry->GetMesh(0).Vertices() + State.m->VertexDeltaScale * State.m->VertexDeltas;
            }
            else
            {
                vertices += m->rigGeometry->GetMesh(0).Vertices();
            }
        }
        else
        {
            vertices = (m->identityVertexEvaluationMatrix * rawLocalControls + m->rigGeometry->GetMesh(0).Vertices().reshaped()).reshaped(3, numVertices);
            if (((int)State.m->VertexDeltas.cols() == m->rigGeometry->GetMesh(0).NumVertices()) && (State.m->VertexDeltaScale > 0))
            {
                vertices += State.m->VertexDeltaScale * State.m->VertexDeltas;
            }
        }
        // Add face offset for non-pose case
        if (hasFaceOffset && State.m->faceBlend > 0.0f)
        {
            vertices.leftCols(m->numFaceVertices) += State.m->faceBlend * faceOffset;
        }
    }
    Eigen::VectorXf jointDeltas = m->identityJointEvaluationMatrix *  State.m->RawControls(m->rawLocalIndices);
    
    for(int ji : m->jointEstimator.CoreJoints())
    {
        State.m->JointBindMatrices[ji].translation() = jointDeltas.segment(3 * ji, 3) + m->rigGeometry->GetBindMatrices()[ji].translation();
        if (State.m->JointDeltas.cols() > 0)
        {
            State.m->JointBindMatrices[ji].translation() += State.m->VertexDeltaScale * State.m->JointDeltas.col(ji);
        }
    }
    Eigen::Matrix<float, 3, -1> jointBindPose;
    jointBindPose.resize(3, State.m->JointBindMatrices.size());
    for(int ji = 0; ji < jointBindPose.cols(); ji++)
    {
        jointBindPose.col(ji) = State.m->JointBindMatrices[ji].translation();
    }

    const auto& vjm = m->jointEstimator.VertexJointMatrix();
    const auto& jjm = m->jointEstimator.JointJointMatrix();
    const auto dependentJoints = (jointBindPose * jjm).eval();
    for(int ji : m->jointEstimator.DependentJoints())
    {
        State.m->JointBindMatrices[ji].translation() = dependentJoints.col(ji);
    }
    const auto surfaceJoints = (vertices * vjm).eval();
    for(int ji : m->jointEstimator.SurfaceJoints())
    {
        State.m->JointBindMatrices[ji].translation() = surfaceJoints.col(ji) + State.m->VertexDeltaScale * State.m->JointDeltas.col(ji);
    }
    if (!isInPose)
    {
        State.m->WorldMatrices = State.m->JointBindMatrices;
    }
    
    vertices = ScaleVertices(vertices, State.m->ScaleFactor);
    
    ScaleJointMatrices( State.m->JointBindMatrices, State.m->ScaleFactor);
    ScaleJointMatrices( State.m->WorldMatrices, State.m->ScaleFactor);
    
    if (State.m->FloorOffsetApplied)
    {
        // get floor position (using index or lowest vertex in the mesh) and move vertices and joints
        float floorOffset = 0;
        if (m->floorIndex >= 0)
        {
            floorOffset = vertices.row(1)[m->floorIndex];
        }
        else
        {
            floorOffset = vertices.row(1).minCoeff();
        }
        vertices.row(1).array() -= floorOffset;

        Eigen::Vector3f offsetTranslation(0.0f, floorOffset, 0.0f);
        for (int i = 1; i < (int)State.m->JointBindMatrices.size(); i++)
        {
            State.m->JointBindMatrices[i].translation() -= offsetTranslation;
        }
    }
    State.m->JointBindMatrices[0].translation() = Eigen::Vector3f::Zero();
    // make sure the rig meshes have the right triangulation
    State.m->RigMeshes.resize(m->meshTriangles.size());
    for (size_t i = 0; i < m->meshTriangles.size(); ++i)
    {
        if (State.m->RigMeshes[i].NumTriangles() != (int)m->meshTriangles[i].cols())
        {
            State.m->RigMeshes[i].SetTriangles(m->meshTriangles[i]);
        }
    }
    
    // update LOD0
    State.m->RigMeshes[0].SetVertices(vertices);
    State.m->RigMeshes[0].CalculateVertexNormals(true, VertexNormalComputationType::AreaWeighted, /*stableNormalize=*/true, m->threadPool.get());

    // update other LODs
    m->CalculateCombinedLods(State);
    BodyMeasurement::UpdateBodyMeasurementPoints(State.m->Constraints, vertices, State.m->RigMeshes[0].VertexNormals(), *m->heTopology, nullptr); // m->threadPool.get());
    State.m->ConstraintMeasurements = BodyMeasurement::GetBodyMeasurements(State.m->Constraints, State.m->RigMeshes[0].Vertices(), State.m->RawControls);
}

void BodyShapeEditor::UpdateGuiFromRawControls(State& state) const
{
    const Eigen::VectorXf prevRawControls = state.m->RawControls;

    state.m->GuiControls = Eigen::VectorXf::Zero(m->poseLogic->NumGUIControls());
    state.m->GuiControls(m->globalIndices) = m->rawToGlobalGuiControlsSolveMatrix * prevRawControls;
    Eigen::VectorXf newRawControls = m->poseLogic->EvaluateRawControls(state.m->GuiControls).Value();
    for (int vID = 0; vID < (int)m->rawToGuiControls.size(); ++vID)
    {
        const int guiID = m->rawToGuiControls[vID];
        if (guiID >= 0)
        {
            state.m->GuiControls[guiID] += prevRawControls[vID] - newRawControls[vID];
        }
    }
}

int BodyShapeEditor::NumLODs() const
{
    if (!m->combinedLodGenerationData)
    {
        return 1;
    }
    else
    {
        return static_cast<int>(m->combinedLodGenerationData->HigherLodMeshNames().size()) + 1;
    }
}

std::vector<int> FindMissing(int totalInputs, const std::vector<int>& selected)
{
    std::vector<bool> isSelected(totalInputs, false);

    for (int control : selected)
    {
        isSelected[control] = true;
    }

    std::vector<int> missing;
    for (int i = 0; i < totalInputs; ++i)
    {
        if (!isSelected[i])
        {
            missing.push_back(i);
        }
    }

    return missing;
}

std::vector<int> NonZeroMaskVerticesIntersection(const std::vector<int>& mapping, const std::vector<int>& mask)
{
    std::unordered_set<int> maskSet(mask.begin(), mask.end());
    std::vector<int> result;

    for (int idx : mapping)
    {
        if (maskSet.contains(idx))
        {
            result.push_back(idx);
        }
    }

    return result;
}

int ClosestIndex(int queryIndex, std::vector<int>& targetIndices, const Eigen::Matrix<float, 3, -1>& vertexPositions)
{
    float distance = 1e5f;
    int resultIndex = -1;

    const Eigen::Vector3f queryVertex = vertexPositions.col(queryIndex);
    for (int i = 0; i < (int)targetIndices.size(); ++i)
    {
        const Eigen::Vector3f targetVertex = vertexPositions.col(targetIndices[i]);
        float currentDistance = (targetVertex - queryVertex).norm();
        if (currentDistance < distance)
        {
            distance = currentDistance;
            resultIndex = targetIndices[i];
        }
    }

    return resultIndex;
}

const BodyJointEstimator& BodyShapeEditor::JointEstimator() { return m->jointEstimator; }

void BodyShapeEditor::UpdateSkinningAndRBF(const Eigen::VectorXf& rawControls, const Eigen::VectorXf& joints, std::shared_ptr<BodyGeometry<float>> poseGeometry, std::shared_ptr<BodyLogic<float>> poseLogic) const
{
    Eigen::Matrix3Xf restPoses = poseGeometry->GetJointRestPoses();
    // poseGeometry->GetVertexInfluenceWeights(0) = m->skinWeightsPCA.calculateResult(m->rawToGlobalGuiControlsSolveMatrix * rawControls);
    BodyGeometry<float>::State state;
    m->rigGeometry->EvaluateBodyGeometry(0, joints, rawControls, state);
    std::vector<Eigen::Affine3f> world = state.GetWorldMatrices();
    const SparseMatrix<float> jointVertexMatrix = m->jointEstimator.VertexJointMatrix().transpose();

    for (int jID : m->jointEstimator.SurfaceJoints())
    {
        SparseMatrix<float>::InnerIterator it(jointVertexMatrix, jID);
        const int vID = it.col();
        int parentID = m->rigGeometry->GetJointParentIndices()[jID];
        auto affine = world[jID]; 
        affine.translation() = state.Vertices().Matrix().col(vID);
        restPoses.col(jID) = (world[parentID].inverse() * affine).translation();
    }
    poseGeometry->GetJointRestPoses() = restPoses;
    poseGeometry->UpdateBindPoses();
    poseLogic->GetRbfJointMatrix(0) = m->rbfPCA.calculateResult(m->rawToGlobalGuiControlsSolveMatrix * rawControls);
}

Vector<float> BodyShapeEditor::SolveForTemplateMesh(State& State, const Eigen::Ref<const Eigen::Matrix<float, 3, -1>>& TargetMesh,  const FitToTargetOptions& options, ConstArrayView<float> inJointRotations, Eigen::VectorXf vertexWeightOverride, IterationFunc iterationFunc)
{
    auto poseGeometry = m->rigGeometry->Clone();
    auto poseLogic = m->poseLogic->Clone();
    int combinedVertexCount = m->rigGeometry->GetMesh(0).Vertices().cols();
    Eigen::Matrix<float, 3, -1> TargetMeshCombined(3, combinedVertexCount);
    State.m->JointDeltas.setZero();
    TargetMeshCombined.setZero();
    const auto& ArchBindMatrices = m->rigGeometry->GetBindMatrices();
    for (int i = 0; i < m->rigGeometry->NumJoints(); ++i)
    {
        State.m->JointBindMatrices[i].linear() = ArchBindMatrices[i].linear();
    }

    if (TargetMesh.cols() != combinedVertexCount)
    {
        for (int i = 0; i < m->bodyToCombinedMapping[0].size(); ++i)
        {
            if (m->bodyToCombinedMapping[0][i] >= 0 && m->bodyToCombinedMapping[0][i] < combinedVertexCount)
            {
                TargetMeshCombined.col(m->bodyToCombinedMapping[0][i]) = TargetMesh.col(i);
            }
        }
    }
    else
    {
        TargetMeshCombined = TargetMesh;
    }

    std::vector<std::pair<int, Eigen::Vector3f>> keypointCorrespondences;
    if (!m->fitToTargetIndices.empty())
    {
        keypointCorrespondences.reserve(m->fitToTargetIndices.size());
        for (int idx : m->fitToTargetIndices)
        {
            if (idx >= 0 && idx < combinedVertexCount)
            {
                keypointCorrespondences.emplace_back(idx, TargetMeshCombined.col(idx));
            }
        }
    }
    else
    {
        keypointCorrespondences.reserve(combinedVertexCount);
        for (int i = 0; i < combinedVertexCount; ++i)
        {
            keypointCorrespondences.emplace_back(i, TargetMeshCombined.col(i));
        }
    }

    SolveConfiguration solveConfig;
    solveConfig.useICP = false;
    solveConfig.weights.keypoint = 1.0f;
    solveConfig.iterations = options.iterations;
    solveConfig.innerIterations = options.iterations;
    solveConfig.epsilon1 = options.epsilon1;
    solveConfig.epsilon2 = options.epsilon2;
    solveConfig.enforceAnatomicalPose = options.enforceAnatomicalPose;
    solveConfig.solveForPose = options.solveForPose;

    State.m->GuiControls.setZero();

    SolveTarget solveTarget;
    solveTarget.targetMesh = std::make_shared<Mesh<float>>();
    solveTarget.keypointCorrespondences = keypointCorrespondences;

    Vector<float> result = SolveForArbitraryMeshWithICP(
        State,
        solveTarget,
        solveConfig,
        inJointRotations,
        {},
        iterationFunc
    );

    auto geometryState = m->StatePoolJacobian.Aquire();
    const DiffData<float> rawControls = poseLogic->EvaluateRawControls(result);
    {
        const DiffData<float> joints = poseLogic->EvaluateJoints(0, rawControls);
        const DiffData<float> rbfPsd = m->rbfLogic->EvaluatePoseControlsFromJoints(joints, true);
        const DiffData<float> rbfJoints = poseLogic->EvaluateRbfJoints(0, rbfPsd);
        const DiffData<float> twistedJoints = m->twistSwingLogic->EvaluateJointsFromJoints(joints + rbfJoints);
        poseGeometry->EvaluateBodyGeometry(0, twistedJoints, rawControls, *geometryState);
    }

    State.m->VertexDeltas = poseGeometry->EvaluateInverseSkinning(0, *geometryState, TargetMeshCombined) - poseGeometry->EvaluateInverseSkinning(0, *geometryState, geometryState->Vertices().Matrix());

    if (TargetMesh.cols() != TargetMeshCombined.cols())
    {
        Eigen::Matrix<float, 3, -1> tempTargetDeltas = Eigen::Matrix<float, 3, -1>::Zero(3, TargetMeshCombined.cols());
        for (auto [i, _] : m->combinedToBodyMapping[0])
        {
            tempTargetDeltas.col(i) = State.m->VertexDeltas.col(i);
        }
        State.m->VertexDeltas = tempTargetDeltas;
        Eigen::Matrix<float, 3 , -1> vertices = (m->identityVertexEvaluationMatrix * State.m->RawControls + m->rigGeometry->GetMesh(0).Vertices().reshaped()).reshaped(3, TargetMeshCombined.cols());

        DeformationModelVertex<float> defModelVertex;

        auto config = defModelVertex.GetConfiguration();
        config["vertexOffsetRegularization"] = 0.0f;
        config["vertexLaplacian"] = 5.0f;
        defModelVertex.SetConfiguration(config);
        defModelVertex.SetMeshTopology(m->rigGeometry->GetMesh(0));
        defModelVertex.SetRestVertices(vertices);
        defModelVertex.MakeVerticesConstant(m->bodyToCombinedMapping[0]);
        defModelVertex.SetVertexOffsets(State.m->VertexDeltas);

        std::function<Cost<float>(Context<float>*)> evaluationFunction = [&](Context<float>* context)
        {
            Cost<float> cost;
            cost.Add(defModelVertex.EvaluateModelConstraints(context));
            return cost;
        };

        const float startEnergy = evaluationFunction(nullptr).Value().squaredNorm();
        if (GaussNewtonSolver<float>().Solve(evaluationFunction, 3))
        {
            const float finalEnergy = evaluationFunction(nullptr).Value().squaredNorm();
            LOG_INFO("energy changed from {} to {}", startEnergy, finalEnergy);
        }
        else
        {
            LOG_ERROR("could not solve optimization problem");
        }
        Mesh<float> IterationMesh;
        IterationMesh.SetTriangles(m->meshTriangles[0]);
        IterationMesh.SetVertices(defModelVertex.DeformedVertices());
        IterationMesh.CalculateVertexNormals(true, VertexNormalComputationType::AreaWeighted, true, m->threadPool.get());
        iterationFunc(IterationMesh.Vertices(), IterationMesh.VertexNormals(), 0, 0, geometryState->GetWorldMatrices());
        State.m->VertexDeltas = defModelVertex.DeformedVertices() - vertices;
    }

    return result;
}

bool BodyShapeEditor::SetTargetScaleAndRigidSolve(State& state, const Eigen::Matrix<float, 3, -1>& targetVertices, const SolveConfiguration& options)
{
    if (targetVertices.cols() == 0)
    {
        return false;
    }

    Mesh<float> meanMesh = m->rigGeometry->GetMesh(0); // Get mean model

    // Compute bounding box of masked region (or full mesh if no mask)
    Eigen::Vector3f meanMinCorner = Eigen::Vector3f::Constant(std::numeric_limits<float>::max());
    Eigen::Vector3f meanMaxCorner = Eigen::Vector3f::Constant(-std::numeric_limits<float>::max());

    if (options.vertexMask.size() > 0)
    {
        bool hasActiveVertices = false;
        for (int i = 0; i < meanMesh.NumVertices() && i < options.vertexMask.size(); ++i)
        {
            if (options.vertexMask[i] > 0.0f)
            {
                meanMinCorner = meanMinCorner.cwiseMin(meanMesh.Vertices().col(i));
                meanMaxCorner = meanMaxCorner.cwiseMax(meanMesh.Vertices().col(i));
                hasActiveVertices = true;
            }
        }

        // If mask contains no active vertices, fall back to full mesh bounds
        if (!hasActiveVertices)
        {
            meanMinCorner = meanMesh.Vertices().rowwise().minCoeff();
            meanMaxCorner = meanMesh.Vertices().rowwise().maxCoeff();
        }
    }
    else
    {
        meanMinCorner = meanMesh.Vertices().rowwise().minCoeff();
        meanMaxCorner = meanMesh.Vertices().rowwise().maxCoeff();
    }

    // Compute target mesh bounding box
    Eigen::Vector3f targetMinCorner = targetVertices.rowwise().minCoeff();
    Eigen::Vector3f targetMaxCorner = targetVertices.rowwise().maxCoeff();

    float uniformScale = 1.0f;

    if (options.applyScale)
    {
        if (std::abs(meanMaxCorner.y() - meanMinCorner.y()) < scaleTolerence ||
            std::abs(targetMaxCorner.y() - targetMinCorner.y()) < scaleTolerence)
        {
            return false;
        }

        // Compute scale from height (Y-axis)
        float meanHeight = meanMaxCorner.y() - meanMinCorner.y();
        float targetHeight = targetMaxCorner.y() - targetMinCorner.y();
        uniformScale = targetHeight / meanHeight;
    }

    state.m->ScaleFactor = uniformScale;


    // Compute bbox centers
    Eigen::Vector3f meanBBoxCenter = (meanMinCorner + meanMaxCorner) * 0.5f * uniformScale;
    Eigen::Vector3f targetBBoxCenter = (targetMinCorner + targetMaxCorner) * 0.5f;

    // Set up optimization to align bbox centers
    auto poseLogic = m->poseLogic->Clone();

    BoundedVectorVariable<float> pose{ state.m->GuiControls };
    Context<float> context{};
    GaussNewtonSolver<float> solver;

    // Lock all controls except pelvis translation (tx, ty, tz)
    std::vector<int> constantIndices;
    const auto& controlNames = poseLogic->GuiControlNames();
    for (int i = 0; i < controlNames.size(); ++i)
    {
        const std::string& name = controlNames[i];
        if (!name.starts_with("pose_rigid_root.tx") &&
            !name.starts_with("pose_rigid_root.ty") &&
            !name.starts_with("pose_rigid_root.tz"))
        {
            constantIndices.push_back(i);
        }
    }
    pose.MakeIndividualIndicesConstant(constantIndices);

    std::function<Cost<float>(Context<float>*)> costFunction = [&](Context<float>* context)
    {
        Cost<float> cost;
        const DiffData<float> guiControls = pose.Evaluate(context);
        const DiffData<float> rawControls = poseLogic->EvaluateRawControls(guiControls);
        const DiffData<float> joints = poseLogic->EvaluateJoints(0, rawControls);

        // Extract root translation from joints
        Eigen::Vector3f rootTranslation = Eigen::Vector3f::Zero();
        const int rootJointIndex = 0;
        if (joints.Size() >= (rootJointIndex + 1) * 6)
        {
            rootTranslation.x() = joints.Value()[rootJointIndex * 6 + 0];
            rootTranslation.y() = joints.Value()[rootJointIndex * 6 + 1];
            rootTranslation.z() = joints.Value()[rootJointIndex * 6 + 2];
        }

        // Scale the root translation to match the scaled bbox center
        Eigen::Vector3f scaledRootTranslation = rootTranslation * uniformScale;

        // Transform the bbox center by scaled root translation
        Eigen::Vector3f transformedCenter = meanBBoxCenter + scaledRootTranslation;

        // Compute residual: difference between transformed center and target center
        Vector<float> residual = transformedCenter - targetBBoxCenter;

        DiffData<float> residualDiffData(residual);
        if (joints.HasJacobian())
        {
            // Build jacobian: d(transformedCenter)/d(controls) = uniformScale * d(rootTranslation)/d(controls)
            const int txParamIndex = rootJointIndex * 6 + 0;
            const int tyParamIndex = rootJointIndex * 6 + 1;
            const int tzParamIndex = rootJointIndex * 6 + 2;

            SparseMatrixConstPtr<float> jointsJacPtr = joints.Jacobian().AsSparseMatrix();
            const SparseMatrix<float>& jointsJac = *jointsJacPtr;

            SparseMatrix<float> centerJacobian(3, joints.Jacobian().Cols());
            std::vector<Eigen::Triplet<float>> triplets;

            for (SparseMatrix<float>::InnerIterator it(jointsJac, txParamIndex); it; ++it)
            {
                triplets.push_back(Eigen::Triplet<float>(0, it.col(), it.value() * uniformScale));
            }
            for (SparseMatrix<float>::InnerIterator it(jointsJac, tyParamIndex); it; ++it)
            {
                triplets.push_back(Eigen::Triplet<float>(1, it.col(), it.value() * uniformScale));
            }
            for (SparseMatrix<float>::InnerIterator it(jointsJac, tzParamIndex); it; ++it)
            {
                triplets.push_back(Eigen::Triplet<float>(2, it.col(), it.value() * uniformScale));
            }

            centerJacobian.setFromTriplets(triplets.begin(), triplets.end());
            auto jacobianPtr = std::make_shared<SparseJacobian<float>>(
                std::make_shared<SparseMatrix<float>>(centerJacobian), 0);
            residualDiffData.SetJacobianPtr(jacobianPtr);
        }

        cost.Add(std::move(residualDiffData), 1.0f, "rigid_translation", true);
        return cost;
    };

    GaussNewtonSolver<float>::Settings solverSettings;
    solverSettings.iterations = 1;
    solverSettings.reg = 1e-4f;
    solverSettings.maxLineSearchIterations = 10;
    solverSettings.residualErrorStoppingCriterion = 0.01f;
    solverSettings.predictionReductionStoppingCriterion = 0.01f;
    solver.Solve(costFunction, context, solverSettings);

    state.m->GuiControls = pose.Value();
    state.m->GuiControlsPrior = state.m->GuiControls;
    EvaluateState(state);
    return true;
}

Vector<float> BodyShapeEditor::SolveForArbitraryMeshWithICP(
    State& state,
    const SolveTarget& target,
    const SolveConfiguration& options,
    ConstArrayView<float> inJointRotations,
    const std::vector<int>& lockedControlIndices,
    IterationFunc iterationFunc)
{
    Timer solveTimer;

    if (!target.HasTargetMesh())
    {
        LOG_ERROR("SolveForArbitraryMeshWithICP: No target mesh provided");
        return state.m->GuiControls;
    }
    
    float uniformScale =  state.m->ScaleFactor;  
    const Mesh<float>& targetMesh = *target.targetMesh;
    const auto& keypointCorrespondences = target.keypointCorrespondences;
    const auto& jointCorrespondences = target.jointCorrespondences;
    const auto& viewportConstraints2D = target.viewportConstraints2D;
    auto* landmarkConstraints2D = target.landmarkConstraints2D.get();
    UpdateLandmarkConstraintsConfig(landmarkConstraints2D, options);

    auto poseGeometry = m->rigGeometry->Clone();
    auto poseLogic = m->poseLogic->Clone();
    state.m->VertexDeltas.setZero();
    std::unique_ptr<ICPConstraints<float>> icpConstraints;
    if (options.useICP)
    {
        icpConstraints = std::make_unique<ICPConstraints<float>>();

        icpConstraints->SetTargetMesh(targetMesh);

        Configuration icpConfig = icpConstraints->GetConfiguration();
        icpConfig["geometryWeight"] = options.weights.icp;
        icpConfig["point2point"] = options.usePoint2Point ? 1.0f : 0.0f;
        icpConfig["normalIncompatibilityThreshold"] = options.icpNormalCompatibility;
        icpConfig["minimumDistanceThreshold"] = options.icpSearchTolerance;
        
        icpConstraints->SetConfiguration(icpConfig);
        if (options.vertexMask.size() > 0)
        {
            icpConstraints->SetCorrespondenceSearchVertexWeights(VertexWeights<float>(options.vertexMask));
        }
    }

    std::unique_ptr<CollisionConstraints<float>> collisionConstraints;
    std::shared_ptr<const CollisionConstraints<float>::Data> collisionData;
    if (options.weights.collision > 0)
    {
        collisionConstraints = std::make_unique<CollisionConstraints<float>>();

        Mesh<float> bodyMesh = poseGeometry->GetMesh(0);
        bodyMesh.Triangulate();
        std::vector<int> bodyMask(bodyMesh.NumVertices());
        std::iota(bodyMask.begin(), bodyMask.end(), 0);

        collisionConstraints->SetSourceTopology(bodyMesh, bodyMask);
        collisionConstraints->SetTargetTopology(bodyMesh, bodyMask);
    }

    auto startsWith = [](const std::vector<std::string>& prefixes, const std::vector<std::string>& names)
    {
        std::vector<int> result;
        for (int i = 0; i < (int)names.size(); ++i)
        {
            const auto& name = names[i];
            for (const auto& prefix : prefixes)
            {
                if (name.starts_with(prefix))
                {
                    result.push_back(i);
                    break;
                }
            }
        }
        return result;
    };
    BoundedVectorVariable<float> pose{ state.m->GuiControls };

    Vector<float> symControlsInit = m->symControls->GuiToSymmetricControls(state.m->GuiControls);
    BoundedVectorVariable<float> symPose{ symControlsInit };

    Context<float> context{};
    GaussNewtonSolver<float> solver;
    std::vector<int> constantIndices{};
    bool solveForPose = options.solveForPose;
    const bool useSymmetry = options.useSymmetry;
    

    if (solveForPose && inJointRotations.size() == static_cast<std::size_t>(m->rigGeometry->NumJoints()) * 3u)
    {
        Vector<float> poseWithLockedValues = pose.Value();

        const auto& jointHierarchy = m->rigGeometry->GetJointParentIndices();
        const auto getJointParent = [&jointHierarchy](std::uint16_t jointIndex)
        {
            return jointHierarchy[jointIndex];
        };

        const std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& jointMatrices = state.GetJointBindMatrices();
        std::vector<float> jointRotations;
        jointRotations.resize(m->rigGeometry->NumJoints() * 3);

        for (std::uint16_t jointIndex = 0; jointIndex < m->rigGeometry->NumJoints(); jointIndex++)
        {
            Eigen::Transform<float, 3, Eigen::Affine> localTransform;
            const int parentJointIndex = getJointParent(jointIndex);
            if (parentJointIndex >= 0)
            {
                auto parentTransform = jointMatrices[parentJointIndex];
                localTransform = parentTransform.inverse() * jointMatrices[jointIndex];
            }
            else
            {
                localTransform = jointMatrices[jointIndex];
            }

            Eigen::Matrix<float, 3, 3> InJointRotation = EulerXYZ(inJointRotations[jointIndex * 3 + 0], inJointRotations[jointIndex * 3 + 1], inJointRotations[jointIndex * 3 + 2]);
            Eigen::Vector3f euler = RotationMatrixToEulerXYZ<float>(localTransform.linear().inverse() * InJointRotation);
            jointRotations[jointIndex * 3 + 0] = euler[0];
            jointRotations[jointIndex * 3 + 1] = euler[1];
            jointRotations[jointIndex * 3 + 2] = euler[2];
        }

        for (auto ji : m->jointEstimator.CoreJoints())
        {
            if (ji < 2) continue;

            std::string jointControlNamePrefix = "pose_driver_" + m->rigGeometry->GetJointNames()[ji] + ".";
            auto jointControlIndices = startsWith({ jointControlNamePrefix }, poseLogic->GuiControlNames());
            if (jointControlIndices.size() == 3)
            {
                poseWithLockedValues(jointControlIndices[0]) = jointRotations[ji * 3 + 0];
                poseWithLockedValues(jointControlIndices[1]) = jointRotations[ji * 3 + 1];
                poseWithLockedValues(jointControlIndices[2]) = jointRotations[ji * 3 + 2];
            }
        }
        pose = poseWithLockedValues;
        solveForPose = false;
    }

    if (solveForPose && options.enforceAnatomicalPose)
    {
        Eigen::Matrix<float, 2, -1> ranges = poseLogic->GuiControlRanges();

        for (int i : startsWith({ "local_" }, poseLogic->GuiControlNames()))
        {
            ranges.coeffRef(0,i) = -100.f;
            ranges.coeffRef(1,i) = 100.0f;
        }
        for (int i : startsWith({ "global" }, poseLogic->GuiControlNames()))
        {
            ranges.coeffRef(0,i) = -100.f;
            ranges.coeffRef(1,i) = 100.0f;
        }
        pose.SetBounds(ranges);
    }

    if (!solveForPose)
    {
        const auto directIndices = startsWith({ "pose_driver" }, poseLogic->GuiControlNames());
        constantIndices.insert(constantIndices.end(), directIndices.begin(), directIndices.end());
    }

    // Add locked control indices from state (values are already in GuiControls)
    const std::vector<int>& stateLockedIndices = state.GetLockedControlIndices();
    if (!stateLockedIndices.empty())
    {
        constantIndices.insert(constantIndices.end(), stateLockedIndices.begin(), stateLockedIndices.end());
    }

    // Add user-specified locked control indices (parameter override)
    if (!lockedControlIndices.empty())
    {
        constantIndices.insert(constantIndices.end(), lockedControlIndices.begin(), lockedControlIndices.end());
    }

    if (useSymmetry)
    {
        const auto& names = poseLogic->GuiControlNames();
        const auto nonSymIndices = m->symControls->GetNonSymmetricGuiIndices();
        for (int idx : nonSymIndices)
        {
            if (names[idx].starts_with("pose_driver"))
            {
                if (std::find(constantIndices.begin(), constantIndices.end(), idx) == constantIndices.end())
                    constantIndices.push_back(idx);
            }
        }
    }

    pose.MakeIndividualIndicesConstant(constantIndices);
    if (useSymmetry)
    {
        const auto symIndices = m->symControls->GuiIndicesToSymmetricIndices(constantIndices);
        symPose.MakeIndividualIndicesConstant(symIndices);
    }

    auto geometryState = m->StatePoolJacobian.Aquire();

    Eigen::VectorXf guiWeight = Eigen::VectorXf::Zero(poseLogic->NumGUIControls());

    const auto poseDriverIndices = startsWith({ "pose_driver" }, poseLogic->GuiControlNames());
    for (const auto& index : poseDriverIndices)
    {
        guiWeight[index] = options.weights.regularization.pose;
    }
    for (const auto& index : m->localShapeIndices)
    {
        guiWeight[index] = options.weights.regularization.shapeControls;
    }
    for (const auto& index : m->localSkeletonIndices)
    {
        guiWeight[index] = options.weights.regularization.proportionsControls;
    }

    for (const auto& index : m->globalIndices)
    {
        guiWeight[index] = options.weights.regularization.globalControls;
    }
    SparseMatrix<float> gwm(guiWeight.size(), guiWeight.size());
    gwm.setIdentity();
    gwm.diagonal() = guiWeight;

    float previousCost = std::numeric_limits<float>::max();
    Mesh<float> poseGeometryMesh = poseGeometry->GetMesh(0);
    for (int icpIter = 0; icpIter < options.iterations; ++icpIter)
    {
        if (options.useICP && icpConstraints)
        {
            const DiffData<float> guiControls = useSymmetry
                ? m->symControls->EvaluateSymmetricControls(symPose.Evaluate(&context))
                : pose.Evaluate(&context);
            const DiffData<float> rawControls = poseLogic->EvaluateRawControls(guiControls);
            const DiffData<float> joints = poseLogic->EvaluateJoints(0, rawControls);
            const DiffData<float> rbfPsd = m->rbfLogic->EvaluatePoseControlsFromJoints(joints, true);
            const DiffData<float> rbfJoints = poseLogic->EvaluateRbfJoints(0, rbfPsd);
            const DiffData<float> twistedJoints = m->twistSwingLogic->EvaluateJointsFromJoints(joints + rbfJoints);

            if (m->facePatchBlendModel && state.m->faceState)
            {
                if (!state.m->faceState)
                {
                    state.m->faceState = m->facePatchBlendModel->CreateState();
                }
                Eigen::Matrix<float, 3, -1> faceVertices = m->facePatchBlendModel->DeformedVertices(*state.m->faceState);
                const Eigen::Matrix<float, 3, -1>& baseVertices = m->facePatchBlendModel->BaseVertices();
                Eigen::Matrix<float, 3, -1> faceOffset = faceVertices - baseVertices;

                const int totalVertices = poseGeometry->GetMesh(0).NumVertices();
                Eigen::Matrix<float, 3, -1> fullOffset = Eigen::Matrix<float, 3, -1>::Zero(3, totalVertices);
                fullOffset.leftCols(m->numFaceVertices) = faceOffset;

                poseGeometry->EvaluateBodyGeometryWithOffset(0, fullOffset, twistedJoints, rawControls, *geometryState);
            }
            else
            {
                poseGeometry->EvaluateBodyGeometry(0, twistedJoints, rawControls, *geometryState);
            }

            // Apply scale to the non-differentiable mesh copy
            Eigen::Matrix<float, 3, -1> vertices = ScaleVertices(geometryState->Vertices().Matrix(), uniformScale);
            poseGeometryMesh.SetVertices(vertices);
            
            if(poseGeometryMesh.Triangles().size()==0)
            {
                poseGeometryMesh.Triangulate();
            }
            poseGeometryMesh.CalculateVertexNormals(false, VertexNormalComputationType::VoronoiAreaWeighted, true, m->threadPool.get());
            icpConstraints->SetupCorrespondences(poseGeometryMesh.Vertices(), poseGeometryMesh.VertexNormals());
        }

        if (collisionConstraints && options.weights.collision > 0)
        {
            // Self-collision: use body mesh for both source and target
            collisionData = collisionConstraints->CalculateCollisions(
                poseGeometryMesh.Vertices(),
                poseGeometryMesh.VertexNormals(),
                poseGeometryMesh.Vertices(),
                poseGeometryMesh.VertexNormals());
        }
        
        std::function<Cost<float>(Context<float>*)> costFunction = [&, icpIter](Context<float>* context)
        {
            Cost<float> cost;

            const DiffData<float> guiControls = useSymmetry
                ? m->symControls->EvaluateSymmetricControls(symPose.Evaluate(context))
                : pose.Evaluate(context);
            const DiffData<float> rawControls = poseLogic->EvaluateRawControls(guiControls);
            const DiffData<float> joints = poseLogic->EvaluateJoints(0, rawControls);
            const DiffData<float> rbfPsd = m->rbfLogic->EvaluatePoseControlsFromJoints(joints, true);
            const DiffData<float> rbfJoints = poseLogic->EvaluateRbfJoints(0, rbfPsd);
            const DiffData<float> twistedJoints = m->twistSwingLogic->EvaluateJointsFromJoints(joints + rbfJoints);

            if (m->facePatchBlendModel && state.m->faceState)
            {
                Eigen::Matrix<float, 3, -1> faceVertices = m->facePatchBlendModel->DeformedVertices(*state.m->faceState);
                const Eigen::Matrix<float, 3, -1>& baseVertices = m->facePatchBlendModel->BaseVertices();
                Eigen::Matrix<float, 3, -1> faceOffset = faceVertices - baseVertices;

                const int totalVertices = poseGeometry->GetMesh(0).NumVertices();
                Eigen::Matrix<float, 3, -1> fullOffset = Eigen::Matrix<float, 3, -1>::Zero(3, totalVertices);
                fullOffset.leftCols(m->numFaceVertices) = faceOffset;

                poseGeometry->EvaluateBodyGeometryWithOffset(0, fullOffset, twistedJoints, rawControls, *geometryState);
            }
            else
            {
                poseGeometry->EvaluateBodyGeometry(0, twistedJoints, rawControls, *geometryState);
            }
            
            DiffDataMatrix<float, 3, -1> scaledVertices = ScaleVertices(geometryState->Vertices(), uniformScale);
 
            if (options.useICP && icpConstraints)
            {
                Cost<float> icpCost = icpConstraints->EvaluateICP(scaledVertices);
                cost.Add(std::move(icpCost), 1.0f);
            }

            if (collisionData && collisionData->NumCollisions() > 0)
            {
                DiffData<float> collisionCost = collisionData->Evaluate(
                    geometryState->Vertices(),
                    geometryState->Vertices());
                cost.Add(std::move(collisionCost), options.weights.collision, "collision");
            }

            AddKeypointConstraints(cost, scaledVertices, keypointCorrespondences,
                options.vertexMask, options.weights.keypoint);
            
            std::vector<Eigen::Transform<float, 3, Eigen::Affine>> scaledWorldMatrices = geometryState->GetWorldMatrices();
            Eigen::Matrix<float, -1, -1, Eigen::RowMajor> scaledJacobian = geometryState->GetWorldMatricesJacobian();
            ScaleJointMatrices(scaledWorldMatrices, scaledJacobian, uniformScale);

            AddJointConstraints(cost, scaledWorldMatrices, scaledJacobian,
                jointCorrespondences, options.jointMask, options.weights.joint);
            
            AddViewport2DConstraints(cost, scaledVertices,
                &scaledWorldMatrices, &scaledJacobian,
                viewportConstraints2D, options.vertexMask, options.jointMask, options.weights.constraint2D);

            AddLandmark2DConstraints(cost, scaledVertices,
                poseGeometryMesh.VertexNormals(), landmarkConstraints2D, options.weights.landmark2D);

            cost.Add(gwm * guiControls, 1.0f, "gui_regularization", false);

            return cost;
        };

        GaussNewtonSolver<float>::Settings solverSettings;
        solverSettings.iterations = options.innerIterations;
        solverSettings.reg = 1e-4f;
        solverSettings.maxLineSearchIterations = 10;
        solverSettings.residualErrorStoppingCriterion = options.epsilon1;
        solverSettings.predictionReductionStoppingCriterion = options.epsilon2;
        solver.Solve(costFunction, context, solverSettings);

        const Cost<float> costResult = costFunction(&context);
        const float currentCost = costResult.Value().squaredNorm();

        poseGeometryMesh.SetVertices(geometryState->Vertices().Matrix());
        if (poseGeometryMesh.Triangles().size() == 0)
        {
            poseGeometryMesh.Triangulate();
        }
        poseGeometryMesh.CalculateVertexNormals(false, VertexNormalComputationType::VoronoiAreaWeighted, true, m->threadPool.get());
        DiffDataMatrix<float, 3, -1> scaledVertices = ScaleVertices(geometryState->Vertices(), uniformScale);
        std::vector<Eigen::Transform<float, 3, Eigen::Affine>> scaledWorldMatrices = geometryState->GetWorldMatrices();
        Eigen::Matrix<float, -1, -1, Eigen::RowMajor> scaledJacobian = geometryState->GetWorldMatricesJacobian();
        ScaleJointMatrices(scaledWorldMatrices, scaledJacobian, uniformScale);
        iterationFunc(scaledVertices.Matrix(), poseGeometryMesh.VertexNormals(), icpIter, currentCost, scaledWorldMatrices);

        if (icpIter >= options.minIterations)
        {
            const float relativeCostChange = std::abs(currentCost - previousCost) / (previousCost + 1e-10f);
            if (relativeCostChange < options.epsilon1)
            {
                LOG_INFO("ICP converged at iteration {} (relative cost change: {})", icpIter + 1, relativeCostChange);
                break;
            }
        }

        previousCost = currentCost;
    }

    state.m->JointDeltas.setZero();
    if (useSymmetry)
    {
        state.m->GuiControls = m->symControls->SymmetricToGuiControls(symPose.Value());
    }
    else
    {
        state.m->GuiControls = pose.Value();
    }
    state.m->GuiControlsPrior = state.m->GuiControls;
    EvaluateState(state);

    LOG_INFO("SolveForArbitraryMeshWithICP completed in {} ms", solveTimer.Current());
    return state.m->GuiControls;
}

void BodyShapeEditor::SolveFace(
    State& state,
    const SolveTarget& target,
    const SolveConfiguration& options,
    IterationFunc iterationFunc)
{
    if (!m->facePatchBlendModel)
    {
        LOG_WARNING("SolveFace: No face PatchBlendModel set");
        return;
    }

    if (!state.m->faceState)
    {
        state.m->faceState = m->facePatchBlendModel->CreateState();
    }

    auto faceOptState = m->facePatchBlendModel->CreateOptimizationState();
    faceOptState.CopyFromState(*state.m->faceState);

    if (!target.HasTargetMesh())
    {
        LOG_WARNING("SolveFace: No target mesh provided");
        return;
    }

    float uniformScale = state.m->ScaleFactor;
    const Mesh<float>& targetMesh = *target.targetMesh;
    const auto& keypointCorrespondences = target.keypointCorrespondences;
    const auto& viewportConstraints2D = target.viewportConstraints2D;
    auto* landmarkConstraints2D = target.landmarkConstraints2D.get();
	UpdateLandmarkConstraintsConfig(landmarkConstraints2D, options);

    std::unique_ptr<ICPConstraints<float>> icpConstraints;
    if (options.useICP)
    {
        icpConstraints = std::make_unique<ICPConstraints<float>>();
        icpConstraints->SetTargetMesh(targetMesh);

        Configuration icpConfig = icpConstraints->GetConfiguration();
        icpConfig["geometryWeight"] = options.weights.icp;
        icpConfig["point2point"] = options.usePoint2Point ? 1.0f : 0.0f;
        icpConfig["normalIncompatibilityThreshold"] = options.icpNormalCompatibility;
        icpConfig["minimumDistanceThreshold"] = options.icpSearchTolerance;
        icpConstraints->SetConfiguration(icpConfig);
    }

    auto poseGeometry = m->rigGeometry->Clone();
    auto poseLogic = m->poseLogic->Clone();
    auto geometryState = m->StatePoolJacobian.Aquire();

    const Eigen::VectorXf bodyGuiControls = state.m->GuiControls;
    const DiffData<float> bodyRawControls = poseLogic->EvaluateRawControls(DiffData<float>(bodyGuiControls));
    const DiffData<float> bodyJoints = poseLogic->EvaluateJoints(0, bodyRawControls);
    const DiffData<float> bodyRbfPsd = m->rbfLogic->EvaluatePoseControlsFromJoints(bodyJoints, true);
    const DiffData<float> bodyRbfJoints = poseLogic->EvaluateRbfJoints(0, bodyRbfPsd);
    const DiffData<float> bodyTwistedJoints = m->twistSwingLogic->EvaluateJointsFromJoints(bodyJoints + bodyRbfJoints);

    poseGeometry->EvaluateBodyGeometry(0, bodyTwistedJoints, bodyRawControls, *geometryState);
    const Eigen::Matrix<float, 3, -1> bodySkinnedVertices = geometryState->Vertices().Matrix();
    const int totalVertices = static_cast<int>(bodySkinnedVertices.cols());

    // Apply scale to vertices for ICP correspondence setup
    Eigen::Matrix<float, 3, -1> scaledBodyVertices = ScaleVertices(bodySkinnedVertices, uniformScale);
    
    Mesh<float> currentMesh;
    currentMesh.SetTriangles(m->meshTriangles[0]);
    currentMesh.SetVertices(scaledBodyVertices);
    currentMesh.Triangulate();
    currentMesh.CalculateVertexNormals(false, VertexNormalComputationType::VoronoiAreaWeighted, true, m->threadPool.get());

    if (icpConstraints)
    {
        icpConstraints->SetupCorrespondences(currentMesh.Vertices(), currentMesh.VertexNormals());
    }

    const bool useFaceBending = options.face.bending > 0.0f;
    const bool useFaceLaplacian = options.face.laplacian > 0.0f;
    const bool useSeamLaplacian = options.face.seamLaplacian > 0.0f;

    TriangleBending<float> faceBending;
    VertexLaplacian<float> faceLaplacian;
    VertexLaplacian<float> seamLaplacian;
    if (useFaceBending || useFaceLaplacian || useSeamLaplacian)
    {
        const auto& allTriangles = m->meshTriangles[0];
        std::vector<Eigen::Vector3i> faceTriList;
        for (int i = 0; i < allTriangles.cols(); ++i)
        {
            const auto& tri = allTriangles.col(i);
            if (tri[0] < m->numFaceVertices && tri[1] < m->numFaceVertices && tri[2] < m->numFaceVertices)
            {
                faceTriList.push_back(tri);
            }
        }
        Eigen::Matrix<int, 3, -1> faceTriangles(3, faceTriList.size());
        for (int i = 0; i < static_cast<int>(faceTriList.size()); ++i)
        {
            faceTriangles.col(i) = faceTriList[i];
        }

        const Eigen::Matrix<float, 3, -1>& baseVerts = m->facePatchBlendModel->BaseVertices();
        if (useFaceBending)
        {
            faceBending.SetTopology(faceTriangles);
            faceBending.SetRestPose(baseVerts);
        }
        if (useFaceLaplacian)
        {
            Mesh<float> faceMesh;
            faceMesh.SetTriangles(faceTriangles);
            faceMesh.SetVertices(baseVerts);
            faceMesh.Triangulate();
            faceLaplacian.SetRestPose(faceMesh);
        }
        if (useSeamLaplacian)
        {
            Mesh<float> fullMesh;
            fullMesh.SetTriangles(allTriangles);
            fullMesh.SetVertices(bodySkinnedVertices);
            fullMesh.Triangulate();
            seamLaplacian.SetRestPose(fullMesh);
        }
    }

    int iteration = 0;
    std::function<Cost<float>(Context<float>*)> faceCostFunction = [&](Context<float>* context)
    {
        Cost<float> cost;

        auto [faceVertices, faceCost] = m->facePatchBlendModel->EvaluateVerticesAndConstraints(
            context, faceOptState, options.face.modelRegularization, options.face.patchSmoothness);

        const Eigen::Matrix<float, 3, -1>& baseVertices = m->facePatchBlendModel->BaseVertices();

        Eigen::Matrix<float, 3, -1> finalVertices = bodySkinnedVertices;
        finalVertices.leftCols(m->numFaceVertices) += faceVertices.Matrix() - baseVertices;

        if (context)
        {
            // Scale vertices and joint matrices for iteration callback
            Eigen::Matrix<float, 3, -1> scaledIterationVertices = ScaleVertices(finalVertices, uniformScale);
            std::vector<Eigen::Transform<float, 3, Eigen::Affine>> scaledWorldMatrices = geometryState->GetWorldMatrices();
            ScaleJointMatrices(scaledWorldMatrices, uniformScale);

            Mesh<float> IterationMesh;
            IterationMesh.SetTriangles(m->meshTriangles[0]);
            IterationMesh.SetVertices(scaledIterationVertices);
            IterationMesh.CalculateVertexNormals(true, VertexNormalComputationType::AreaWeighted, true, m->threadPool.get());
            iterationFunc(IterationMesh.Vertices(), IterationMesh.VertexNormals(), iteration++, faceCost.Value().squaredNorm(), scaledWorldMatrices);
        }

        auto buildFinalVerticesDiff = [&]() -> DiffDataMatrix<float, 3, -1>
        {
            if (faceVertices.HasJacobian())
            {
                const int startCol = faceVertices.Jacobian().StartCol();
                const int numCols = faceVertices.Jacobian().Cols() - startCol;

                auto fullJacobian = std::make_shared<Eigen::Matrix<float, -1, -1, Eigen::RowMajor>>(
                    3 * totalVertices, numCols);
                fullJacobian->setZero();

                Eigen::Matrix<float, -1, -1, Eigen::RowMajor> faceJacDense(3 * m->numFaceVertices, numCols);
                faceVertices.Jacobian().CopyToDenseMatrix(faceJacDense);
                fullJacobian->topRows(3 * m->numFaceVertices) = faceJacDense;

                return DiffDataMatrix<float, 3, -1>(finalVertices, std::make_shared<DenseJacobian<float>>(fullJacobian, startCol));
            }
            return DiffDataMatrix<float, 3, -1>(finalVertices);
        };
        DiffDataMatrix<float, 3, -1> finalVerticesDiff = buildFinalVerticesDiff();

        // Scale the vertices for constraints
        DiffDataMatrix<float, 3, -1> scaledFinalVertices = ScaleVertices(finalVerticesDiff, uniformScale);

        // ICP cost
        if (options.useICP && icpConstraints)
        {
            Cost<float> icpCost = icpConstraints->EvaluateICP(scaledFinalVertices);
            cost.Add(std::move(icpCost), 1.0f);
        }

        AddKeypointConstraints(cost, scaledFinalVertices, keypointCorrespondences,
            Eigen::VectorXf(), options.weights.keypoint, m->numFaceVertices, "face_keypoints");

        AddViewport2DConstraints(cost, scaledFinalVertices, nullptr, nullptr,
            viewportConstraints2D, Eigen::VectorXf(), Eigen::VectorXf(),
            options.weights.constraint2D, m->numFaceVertices);

        AddLandmark2DConstraints(cost, scaledFinalVertices,
            currentMesh.VertexNormals(), landmarkConstraints2D, options.weights.landmark2D);

        if (useFaceBending)
        {
            cost.Add(faceBending.EvaluateDihedral(faceVertices, options.face.bending), 1.0f, "face_bending");
        }
        if (useFaceLaplacian)
        {
            Eigen::Matrix<float, 3, -1> offsetMatrix = faceVertices.Matrix() - baseVertices;
            DiffDataMatrix<float, 3, -1> faceOffsets(offsetMatrix, faceVertices.JacobianPtr());
            cost.Add(faceLaplacian.EvaluateLaplacianOnOffsets(faceOffsets, options.face.laplacian), 1.0f, "face_laplacian");
        }
        if (useSeamLaplacian)
        {
            Eigen::Matrix<float, 3, -1> fullOffsetMatrix = finalVertices - bodySkinnedVertices;
            DiffDataMatrix<float, 3, -1> fullOffsets(fullOffsetMatrix, finalVerticesDiff.JacobianPtr());
            cost.Add(seamLaplacian.EvaluateLaplacianOnOffsets(fullOffsets, options.face.seamLaplacian), 1.0f, "seam_laplacian");
        }

        // Neck seam constraint - uses unscaled vertices since it's matching to unscaled body vertices
        if (!m->neckSeamIndices.empty() && !m->neckSeamIndices[0].empty())
        {
            const auto& seamIndices = m->neckSeamIndices[0];
            const int numSeam = static_cast<int>(seamIndices.size());
            Eigen::VectorXi seamIdx(numSeam);
            Eigen::Matrix<float, 3, -1> seamTargets(3, numSeam);
            for (int i = 0; i < numSeam; ++i)
            {
                seamIdx[i] = seamIndices[i];
                seamTargets.col(i) = bodySkinnedVertices.col(seamIndices[i]);
            }
            cost.Add(PointPointConstraintFunction<float, 3>::Evaluate(
                         finalVerticesDiff, seamIdx, seamTargets,
                         Vector<float>::Ones(numSeam), 10.0f),
                1.0f, "neck_seam");
        }

        cost.Add(std::move(faceCost), 1.0f, true);
        return cost;
    };

    GaussNewtonSolver<float> faceSolver;
    Context<float> faceContext;

    GaussNewtonSolver<float>::Settings faceSettings;
    faceSettings.iterations = options.face.iterations;
    faceSettings.reg = options.face.modelRegularization;
    Timer faceTimer;
    faceSolver.Solve(faceCostFunction, faceContext, faceSettings);
    LOG_INFO("SolveFace completed in {} ms", faceTimer.Current());
    faceOptState.CopyToState(*state.m->faceState);
    EvaluateState(state);

}

bool BodyShapeEditor::SaveSolverConfiguration(const SolveConfiguration& config, const std::string& filePath)
{
    try
    {
        JsonElement json(JsonElement::JsonType::Object);

        JsonElement weights(JsonElement::JsonType::Object);
        weights.Insert("icp", JsonElement(config.weights.icp));
        weights.Insert("keypoint", JsonElement(config.weights.keypoint));
        weights.Insert("joint", JsonElement(config.weights.joint));
        weights.Insert("constraint2D", JsonElement(config.weights.constraint2D));
        weights.Insert("landmark2D", JsonElement(config.weights.landmark2D));
        weights.Insert("collision", JsonElement(config.weights.collision));

        JsonElement regularization(JsonElement::JsonType::Object);
        regularization.Insert("globalControls", JsonElement(config.weights.regularization.globalControls));
        regularization.Insert("shapeControls", JsonElement(config.weights.regularization.shapeControls));
        regularization.Insert("proportionsControls", JsonElement(config.weights.regularization.proportionsControls));
        regularization.Insert("pose", JsonElement(config.weights.regularization.pose));
        weights.Insert("regularization", std::move(regularization));

        json.Insert("weights", std::move(weights));

        JsonElement refinement(JsonElement::JsonType::Object);
        refinement.Insert("laplacian", JsonElement(config.refinement.laplacian));
        refinement.Insert("bending", JsonElement(config.refinement.bending));
        refinement.Insert("strain", JsonElement(config.refinement.strain));
        refinement.Insert("vertexWeight", JsonElement(config.refinement.vertexWeight));
        refinement.Insert("vertexIterations", JsonElement(config.refinement.vertexIterations));
        refinement.Insert("vertexReg", JsonElement(config.refinement.vertexReg));
        refinement.Insert("vertexEpsilon", JsonElement(config.refinement.vertexEpsilon));
        json.Insert("refinement", std::move(refinement));

        json.Insert("useICP", JsonElement(config.useICP));
        json.Insert("usePoint2Point", JsonElement(config.usePoint2Point));
        json.Insert("usePoint2Surface", JsonElement(config.usePoint2Surface));
        json.Insert("icpSearchTolerance", JsonElement(config.icpSearchTolerance));
        json.Insert("icpNormalCompatibility", JsonElement(config.icpNormalCompatibility));

        json.Insert("iterations",JsonElement(config.iterations));
        json.Insert("innerIterations", JsonElement(config.innerIterations));
        json.Insert("minIterations",JsonElement(config.minIterations));
        json.Insert("epsilon1", JsonElement(config.epsilon1));
        json.Insert("epsilon2", JsonElement(config.epsilon2));
        json.Insert("enforceAnatomicalPose", JsonElement(config.enforceAnatomicalPose));
        json.Insert("solveForPose", JsonElement(config.solveForPose));
        json.Insert("useSymmetry", JsonElement(config.useSymmetry));

        JsonElement faceSettings(JsonElement::JsonType::Object);
        faceSettings.Insert("modelRegularization", JsonElement(config.face.modelRegularization));
        faceSettings.Insert("patchSmoothness", JsonElement(config.face.patchSmoothness));
        faceSettings.Insert("laplacian", JsonElement(config.face.laplacian));
        faceSettings.Insert("bending", JsonElement(config.face.bending));
        faceSettings.Insert("seamLaplacian", JsonElement(config.face.seamLaplacian));
        faceSettings.Insert("iterations", JsonElement(config.face.iterations));
        json.Insert("face", std::move(faceSettings));

        if (config.vertexMask.size() > 0)
        {
            JsonElement maskObj(JsonElement::JsonType::Object);
            maskObj.Insert("size", JsonElement(static_cast<int>(config.vertexMask.size())));
            VertexWeights<float> vw(config.vertexMask);
            vw.Save(maskObj, "data");
            json.Insert("vertexMask", std::move(maskObj));
        }
        if (config.jointMask.size() > 0)
        {
            JsonElement maskObj(JsonElement::JsonType::Object);
            maskObj.Insert("size", JsonElement(static_cast<int>(config.jointMask.size())));
            VertexWeights<float> jw(config.jointMask);
            jw.Save(maskObj, "data");
            json.Insert("jointMask", std::move(maskObj));
        }

        TITAN_NAMESPACE::WriteFile(filePath, WriteJson(json, 1));
        return true;
    }
    catch (const std::exception& e)
    {
        LOG_ERROR("Failed to save solver config: {}", e.what());
        return false;
    }
}

bool BodyShapeEditor::LoadSolverConfiguration(SolveConfiguration& config, const JsonElement& json)
{
    try
    {
        if (!json.IsObject())
        {
            return false;
        }

        if (json.Contains("weights") && json["weights"].IsObject())
        {
            const JsonElement& weights = json["weights"];
            if (weights.Contains("icp")) config.weights.icp = weights["icp"].Get<float>();
            if (weights.Contains("keypoint")) config.weights.keypoint = weights["keypoint"].Get<float>();
            if (weights.Contains("joint")) config.weights.joint = weights["joint"].Get<float>();
            if (weights.Contains("constraint2D")) config.weights.constraint2D = weights["constraint2D"].Get<float>();
            if (weights.Contains("landmark2D")) config.weights.landmark2D = weights["landmark2D"].Get<float>();
            if (weights.Contains("collision")) config.weights.collision = weights["collision"].Get<float>();

            if (weights.Contains("laplacian")) config.refinement.laplacian = weights["laplacian"].Get<float>();
            if (weights.Contains("bending")) config.refinement.bending = weights["bending"].Get<float>();
            if (weights.Contains("strain")) config.refinement.strain = weights["strain"].Get<float>();

            if (weights.Contains("regularization") && weights["regularization"].IsObject())
            {
                const JsonElement& reg = weights["regularization"];
                if (reg.Contains("globalControls")) config.weights.regularization.globalControls = reg["globalControls"].Get<float>();
                if (reg.Contains("shapeControls")) config.weights.regularization.shapeControls = reg["shapeControls"].Get<float>();
                if (reg.Contains("proportionsControls")) config.weights.regularization.proportionsControls = reg["proportionsControls"].Get<float>();
                if (reg.Contains("pose")) config.weights.regularization.pose = reg["pose"].Get<float>();
            }
        }

        if (json.Contains("refinement") && json["refinement"].IsObject())
        {
            const JsonElement& refinement = json["refinement"];
            if (refinement.Contains("laplacian")) config.refinement.laplacian = refinement["laplacian"].Get<float>();
            if (refinement.Contains("bending")) config.refinement.bending = refinement["bending"].Get<float>();
            if (refinement.Contains("strain")) config.refinement.strain = refinement["strain"].Get<float>();
            if (refinement.Contains("vertexWeight")) config.refinement.vertexWeight = refinement["vertexWeight"].Get<float>();
            if (refinement.Contains("vertexIterations")) config.refinement.vertexIterations = refinement["vertexIterations"].Get<int>();
            if (refinement.Contains("vertexReg")) config.refinement.vertexReg = refinement["vertexReg"].Get<float>();
            if (refinement.Contains("vertexEpsilon")) config.refinement.vertexEpsilon = refinement["vertexEpsilon"].Get<float>();
        }

        if (json.Contains("useICP")) config.useICP = json["useICP"].Boolean();
        if (json.Contains("usePoint2Point")) config.usePoint2Point = json["usePoint2Point"].Boolean();
        if (json.Contains("usePoint2Surface")) config.usePoint2Surface = json["usePoint2Surface"].Boolean();
        if (json.Contains("icpSearchTolerance")) config.icpSearchTolerance = json["icpSearchTolerance"].Get<float>();
        if (json.Contains("icpNormalCompatibility")) config.icpNormalCompatibility = json["icpNormalCompatibility"].Get<float>();

        if (json.Contains("iterations")) config.iterations = json["iterations"].Get<int>();
        if (json.Contains("innerIterations")) config.innerIterations = json["innerIterations"].Get<int>();
        if (json.Contains("minIterations")) config.minIterations = json["minIterations"].Get<int>();
        if (json.Contains("epsilon1")) config.epsilon1 = json["epsilon1"].Get<float>();
        if (json.Contains("epsilon2")) config.epsilon2 = json["epsilon2"].Get<float>();
        if (json.Contains("enforceAnatomicalPose")) config.enforceAnatomicalPose = json["enforceAnatomicalPose"].Boolean();
        if (json.Contains("solveForPose")) config.solveForPose = json["solveForPose"].Boolean();
        if (json.Contains("useSymmetry")) config.useSymmetry = json["useSymmetry"].Boolean();

        if (json.Contains("face") && json["face"].IsObject())
        {
            const JsonElement& face = json["face"];
            if (face.Contains("modelRegularization")) config.face.modelRegularization = face["modelRegularization"].Get<float>();
            if (face.Contains("patchSmoothness")) config.face.patchSmoothness = face["patchSmoothness"].Get<float>();
            if (face.Contains("laplacian")) config.face.laplacian = face["laplacian"].Get<float>();
            if (face.Contains("bending")) config.face.bending = face["bending"].Get<float>();
            if (face.Contains("seamLaplacian")) config.face.seamLaplacian = face["seamLaplacian"].Get<float>();
            if (face.Contains("iterations")) config.face.iterations = face["iterations"].Get<int>();
        }

        if (json.Contains("vertexMask") && json["vertexMask"].IsObject())
        {
            const auto& maskObj = json["vertexMask"];
            const int size = maskObj["size"].Get<int>();
            VertexWeights<float> vw;
            vw.Load(maskObj, "data", size);
            config.vertexMask = vw.Weights();
        }
        if (json.Contains("jointMask") && json["jointMask"].IsObject())
        {
            const auto& maskObj = json["jointMask"];
            const int size = maskObj["size"].Get<int>();
            VertexWeights<float> jw;
            jw.Load(maskObj, "data", size);
            config.jointMask = jw.Weights();
        }

        return true;
    }
    catch (const std::exception& e)
    {
        LOG_ERROR("Failed to load solver config: {}", e.what());
        return false;
    }
}

bool BodyShapeEditor::LoadSolverConfiguration(SolveConfiguration& config, const std::string& jsonString)
{
    try
    {
        const JsonElement json = ReadJson(jsonString);
        return LoadSolverConfiguration(config, json);
    }
    catch (const std::exception& e)
    {
        LOG_ERROR("Failed to parse solver config JSON: {}", e.what());
        return false;
    }
}


JsonElement BodyShapeEditor::ConfigPresetsToJson(const std::map<std::string, SolveConfiguration>& presets)
{
    JsonElement result(JsonElement::JsonType::Object);
    const std::string tempPath = (std::filesystem::temp_directory_path() / "tmp_bse_preset.json").string();
    for (const auto& [name, config] : presets)
    {
        SaveSolverConfiguration(config, tempPath);
        result.Insert(name, ReadJson(TITAN_NAMESPACE::ReadFile(tempPath)));
    }
    return result;
}

bool BodyShapeEditor::ConfigPresetsFromJson(std::map<std::string, SolveConfiguration>& presets, const JsonElement& json)
{
    if (!json.IsObject()) return false;
    for (const auto& [name, configJson] : json.Map())
    {
        SolveConfiguration config;
        if (LoadSolverConfiguration(config, configJson))
            presets[name] = std::move(config);
    }
    return true;
}


JsonElement BodyShapeEditor::ControlGroupsToJson(const std::map<std::string, std::vector<int>>& groups)
{
    JsonElement result(JsonElement::JsonType::Object);
    for (const auto& [name, indices] : groups)
    {
        JsonElement arr(JsonElement::JsonType::Array);
        for (int idx : indices) arr.Append(JsonElement(idx));
        result.Insert(name, std::move(arr));
    }
    return result;
}

bool BodyShapeEditor::ControlGroupsFromJson(std::map<std::string, std::vector<int>>& groups, const JsonElement& json)
{
    if (!json.IsObject()) return false;
    for (const auto& [name, arr] : json.Map())
    {
        if (!arr.IsArray()) continue;
        std::vector<int> indices;
        for (const auto& idx : arr.Array())
            indices.push_back(idx.Get<int>());
        groups[name] = std::move(indices);
    }
    return true;
}


JsonElement BodyShapeEditor::PipelineToJson(const std::vector<SolveStep>& steps)
{
    JsonElement arr(JsonElement::JsonType::Array);
    for (const auto& step : steps)
    {
        JsonElement s(JsonElement::JsonType::Object);
        s.Insert("config", JsonElement(step.configPreset));
        s.Insert("enabled", JsonElement(step.enabled));
        s.Insert("runScale", JsonElement(step.runScale));
        s.Insert("runBody", JsonElement(step.runBody));
        s.Insert("runFace", JsonElement(step.runFace));
        s.Insert("runRefine", JsonElement(step.runRefine));
        JsonElement masks(JsonElement::JsonType::Array);
        for (const auto& m : step.maskNames) masks.Append(JsonElement(m));
        s.Insert("masks", std::move(masks));
        JsonElement cgroups(JsonElement::JsonType::Array);
        for (const auto& c : step.controlGroupNames) cgroups.Append(JsonElement(c));
        s.Insert("controlGroups", std::move(cgroups));
        if (!step.initialControls.empty())
        {
            JsonElement controls(JsonElement::JsonType::Object);
            for (const auto& [name, value] : step.initialControls)
                controls.Insert(name, JsonElement(static_cast<double>(value)));
            s.Insert("initialControls", std::move(controls));
        }
        arr.Append(std::move(s));
    }
    return arr;
}

bool BodyShapeEditor::PipelineFromJson(std::vector<SolveStep>& steps, const JsonElement& json)
{
    if (!json.IsArray()) return false;
    steps.clear();
    for (const auto& s : json.Array())
    {
        SolveStep step;
        if (s.Contains("config")) step.configPreset = s["config"].String();
        if (s.Contains("enabled")) step.enabled = s["enabled"].Boolean();
        if (s.Contains("runScale")) step.runScale = s["runScale"].Boolean();
        if (s.Contains("runBody")) step.runBody = s["runBody"].Boolean();
        if (s.Contains("runFace")) step.runFace = s["runFace"].Boolean();
        if (s.Contains("runRefine")) step.runRefine = s["runRefine"].Boolean();
        if (s.Contains("masks") && s["masks"].IsArray())
            for (const auto& m : s["masks"].Array()) step.maskNames.push_back(m.String());
        if (s.Contains("controlGroups") && s["controlGroups"].IsArray())
            for (const auto& c : s["controlGroups"].Array()) step.controlGroupNames.push_back(c.String());
        if (s.Contains("initialControls") && s["initialControls"].IsObject())
            for (const auto& [name, val] : s["initialControls"].Map())
                step.initialControls[name] = val.Get<float>();
        steps.push_back(std::move(step));
    }
    return true;
}

JsonElement BodyShapeEditor::PipelinePresetsToJson(const std::map<std::string, std::vector<SolveStep>>& pipelines)
{
    JsonElement result(JsonElement::JsonType::Object);
    for (const auto& [name, steps] : pipelines)
        result.Insert(name, PipelineToJson(steps));
    return result;
}

bool BodyShapeEditor::PipelinePresetsFromJson(std::map<std::string, std::vector<SolveStep>>& pipelines, const JsonElement& json)
{
    if (!json.IsObject()) return false;
    for (const auto& [name, stepsJson] : json.Map())
    {
        std::vector<SolveStep> steps;
        if (PipelineFromJson(steps, stepsJson))
            pipelines[name] = std::move(steps);
    }
    return true;
}

void BodyShapeEditor::RunPipeline(
    State& state,
    const SolveTarget& target,
    const SolveConfiguration& defaultConfig,
    const std::vector<SolveStep>& steps,
    const std::map<std::string, SolveConfiguration>& configPresets,
    const std::map<std::string, VertexWeights<float>>& maskPresets,
    const std::map<std::string, std::vector<int>>& controlGroups,
    IterationFunc iterationFunc,
    std::function<void(int, int, bool, const std::string&)> progressFunc)
{
    const int totalSteps = static_cast<int>(steps.size());
    const int numControls = m->poseLogic->NumGUIControls();

    for (int stepIdx = 0; stepIdx < totalSteps; ++stepIdx)
    {
        const auto& step = steps[stepIdx];
        if (!step.enabled) continue;

        SolveConfiguration stepConfig = defaultConfig;
        if (!step.configPreset.empty() && configPresets.count(step.configPreset))
            stepConfig = configPresets.at(step.configPreset);

        {
            bool initialized = false;
            for (const auto& maskName : step.maskNames)
            {
                if (maskPresets.count(maskName))
                {
                    const auto& w = maskPresets.at(maskName).Weights();
                    if (!initialized) { stepConfig.vertexMask = w; initialized = true; }
                    else stepConfig.vertexMask += w;
                }
            }
            if (initialized)
                stepConfig.vertexMask = stepConfig.vertexMask.cwiseMin(1.0f).cwiseMax(0.0f);
        }

        std::vector<int> lockedControls;
        if (!step.controlGroupNames.empty())
        {
            std::vector<bool> active(numControls, false);
            for (const auto& groupName : step.controlGroupNames)
            {
                if (controlGroups.count(groupName))
                    for (int idx : controlGroups.at(groupName))
                        if (idx >= 0 && idx < numControls) active[idx] = true;
            }
            for (int i = 0; i < numControls; ++i)
                if (!active[i]) lockedControls.push_back(i);
        }

        if (!lockedControls.empty())
            state.SetLockedControlIndices(lockedControls);
        else
            state.ClearLockedControls();

        if (!step.initialControls.empty())
        {
            Eigen::VectorXf controls = state.GetGuiControls();
            const auto& names = m->poseLogic->GuiControlNames();
            for (const auto& [name, value] : step.initialControls)
            {
                auto it = std::find(names.begin(), names.end(), name);
                if (it != names.end())
                    controls[static_cast<int>(std::distance(names.begin(), it))] = value;
                else
                    LOG_WARNING("Pipeline step {}: unknown control '{}'", stepIdx + 1, name);
            }
            state.SetGuiControls(controls);
        }

        if (step.runScale)
        {
            if (target.HasTargetMesh())
            {
                progressFunc(stepIdx + 1, totalSteps, false, "Scale Solve");
                SetTargetScaleAndRigidSolve(state, target.targetMesh->Vertices(), stepConfig);
            }
            else
            {
                LOG_WARNING("Pipeline step {}: Scale solve requested but no target mesh provided", stepIdx + 1);
            }
        }
        if (step.runBody)
        {
            progressFunc(stepIdx + 1, totalSteps, false, "Body Solve");
            SolveForArbitraryMeshWithICP(state, target, stepConfig, {}, lockedControls, iterationFunc);
        }
        if (step.runFace)
        {
            progressFunc(stepIdx + 1, totalSteps, true, "Face Solve");
            SolveFace(state, target, stepConfig);
        }
        if (step.runRefine)
        {
            progressFunc(stepIdx + 1, totalSteps, false, "Refine");
            RefineVertices(state, target, stepConfig);
        }

        LOG_INFO("Pipeline step {} completed", stepIdx + 1);
    }

    EvaluateState(state);
}

void BodyShapeEditor::RefineVertices(
    State& state,
    const SolveTarget& target,
    const SolveConfiguration& solveConfig)
{
    const auto& refinementSettings = solveConfig.refinement;
    if (!target.HasTargetMesh())
    {
        LOG_WARNING("RefineVertices: No target mesh provided");
        return;
    }
    float uniformScale = state.m->ScaleFactor;
    const Mesh<float>& targetMesh = *target.targetMesh;

    auto geometryState = m->StatePoolJacobian.Aquire();
    const DiffData<float> rawControls = m->poseLogic->EvaluateRawControls(state.m->GuiControls);
    const DiffData<float> joints = m->poseLogic->EvaluateJoints(0, rawControls);
    const DiffData<float> rbfPsd = m->rbfLogic->EvaluatePoseControlsFromJoints(joints, true);
    const DiffData<float> rbfJoints = m->poseLogic->EvaluateRbfJoints(0, rbfPsd);
    const DiffData<float> twistedJoints = m->twistSwingLogic->EvaluateJointsFromJoints(joints + rbfJoints);

    // Include face offset if face model is available
    if (m->facePatchBlendModel && state.m->faceState)
    {
        Eigen::Matrix<float, 3, -1> faceVertices = m->facePatchBlendModel->DeformedVertices(*state.m->faceState);
        const Eigen::Matrix<float, 3, -1>& baseVertices = m->facePatchBlendModel->BaseVertices();
        Eigen::Matrix<float, 3, -1> faceOffset = faceVertices - baseVertices;

        const int totalVertices = m->rigGeometry->GetMesh(0).NumVertices();
        Eigen::Matrix<float, 3, -1> fullOffset = Eigen::Matrix<float, 3, -1>::Zero(3, totalVertices);
        fullOffset.leftCols(m->numFaceVertices) = faceOffset;

        m->rigGeometry->EvaluateBodyGeometryWithOffset(0, fullOffset, twistedJoints, rawControls, *geometryState);
    }
    else
    {
        m->rigGeometry->EvaluateBodyGeometry(0, twistedJoints, rawControls, *geometryState);
    }

    Eigen::Matrix<float, 3, -1> scaledVertices = ScaleVertices(geometryState->Vertices().Matrix(), uniformScale);

    Mesh<float> poseGeometryMesh = m->rigGeometry->GetMesh(0);
    poseGeometryMesh.Triangulate();
    poseGeometryMesh.SetVertices(scaledVertices);
    poseGeometryMesh.CalculateVertexNormals(false, VertexNormalComputationType::VoronoiAreaWeighted, true, m->threadPool.get());

    MeshCorrespondenceSearch<float> surfaceSearch;
    surfaceSearch.Init(targetMesh);

    Eigen::Matrix<float, 3, -1> initialTargetPositions = scaledVertices;
    const int numVertices = int(geometryState->Vertices().Cols());
    for (int i = 0; i < numVertices; ++i)
    {
        const Eigen::Vector3f srcVertex = scaledVertices.col(i);
        const BarycentricCoordinates<float, 3> bc = surfaceSearch.Search(srcVertex);
        initialTargetPositions.col(i) = bc.Evaluate<3>(targetMesh.Vertices());
    }

    DeformationModelVertex<float> vertexDefModel;
    vertexDefModel.SetMeshTopology(poseGeometryMesh);
    vertexDefModel.SetRestVertices(geometryState->Vertices().Matrix());

    Configuration vertexConfig = vertexDefModel.GetConfiguration();
    vertexConfig["vertexOffsetRegularization"].Set(0.0f);
    vertexConfig["vertexLaplacian"].Set(refinementSettings.laplacian);
    vertexConfig["dihedralBending"].Set(refinementSettings.bending);
    vertexConfig["projectiveStrain"].Set(refinementSettings.strain);
    vertexDefModel.SetConfiguration(vertexConfig);

    vertexDefModel.SetVertexOffsets(Eigen::Matrix<float, 3, -1>::Zero(3, numVertices));
    Context<float> vertexContext;
    GaussNewtonSolver<float> vertexSolver;

    // Apply vertex mask if provided
    Vector<float> fitWeights = Vector<float>::Ones(numVertices);
    if (solveConfig.vertexMask.size() == numVertices)
    {
        fitWeights = solveConfig.vertexMask;
    }
    else if (solveConfig.vertexMask.size() > 0)
    {
        LOG_WARNING("RefineVertices: vertexMask size ({}) doesn't match vertex count ({}), ignoring mask",
                    solveConfig.vertexMask.size(), numVertices);
    }

    const auto& keypointCorrespondences = target.keypointCorrespondences;
    const auto& viewportConstraints2D = target.viewportConstraints2D;
    auto* landmarkConstraints2D = target.landmarkConstraints2D.get();
	UpdateLandmarkConstraintsConfig(landmarkConstraints2D, solveConfig);

    std::function<Cost<float>(Context<float>*)> vertexCostFunction = [&](Context<float>* ctx)
    {
        Cost<float> cost;

        DiffDataMatrix<float, 3, -1> deformedVertices = vertexDefModel.EvaluateVertices(ctx);

        // Scale the deformed vertices for constraints
        DiffDataMatrix<float, 3, -1> scaledDeformedVertices = ScaleVertices(deformedVertices, uniformScale);

        Eigen::VectorXi allIndices(numVertices);
        for (int i = 0; i < numVertices; ++i)
        {
            allIndices[i] = i;
        }

        cost.Add(PointPointConstraintFunction<float, 3>::Evaluate(
                     scaledDeformedVertices,
                     allIndices,
                     initialTargetPositions,
                     fitWeights,
                     refinementSettings.vertexWeight),
                1.0f, "vertex_correspondence");

        AddKeypointConstraints(cost, scaledDeformedVertices, keypointCorrespondences,
            solveConfig.vertexMask, solveConfig.weights.keypoint);

        AddViewport2DConstraints(cost, scaledDeformedVertices, nullptr, nullptr,
            viewportConstraints2D, solveConfig.vertexMask, Eigen::VectorXf(),
            solveConfig.weights.constraint2D);

        AddLandmark2DConstraints(cost, scaledDeformedVertices,
            poseGeometryMesh.VertexNormals(), landmarkConstraints2D, solveConfig.weights.landmark2D);

        // Model constraints (laplacian, bending, strain) use unscaled vertices
        cost.Add(vertexDefModel.EvaluateModelConstraints(ctx), 1.0f);

        return cost;
    };

    GaussNewtonSolver<float>::Settings vertexSolverSettings;
    vertexSolverSettings.iterations = refinementSettings.vertexIterations;
    vertexSolverSettings.reg = refinementSettings.vertexReg;
    vertexSolverSettings.residualErrorStoppingCriterion = refinementSettings.vertexEpsilon;
    vertexSolverSettings.useDenseJtJAccumulation = false;

    Timer refineTimer;
    vertexSolver.Solve(vertexCostFunction, vertexContext, vertexSolverSettings);
    LOG_INFO("RefineVertices completed in {} ms", refineTimer.Current());

    const Eigen::Matrix<float, 3, -1> optimizedVertices = vertexDefModel.DeformedVertices();
    state.m->VertexDeltas = m->rigGeometry->EvaluateInverseSkinning(0, *geometryState, optimizedVertices) -
                            m->rigGeometry->EvaluateInverseSkinning(0, *geometryState, geometryState->Vertices().Matrix());
}

void BodyShapeEditor::SetNeutralJointsTranslations(State& state, const Eigen::Ref<const Eigen::Matrix<float, 3, -1>>& InJoints)
{
    Eigen::Matrix<float, 3, -1> jointPositions(3, (int)state.GetJointBindMatrices().size());
    for (size_t i = 0; i < m->rigGeometry->GetBindMatrices().size(); ++i)
    {
        jointPositions.col(i) = state.GetJointBindMatrices()[i].translation();
    }
    state.m->JointDeltas = InJoints - (jointPositions - state.m->JointDeltas);
    EvaluateState(state);
}

void BodyShapeEditor::SetNeutralJointRotations(State& state, av::ConstArrayView<float> inJointRotations)
{
    std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& jointMatrices = state.m->JointBindMatrices;
    std::vector<float> jointRotations;
    jointRotations.resize(m->rigGeometry->NumJoints() * 3);
    const auto getJointParent = [this](std::uint16_t jointIndex)
    {
        return m->rigGeometry->GetJointParentIndices()[jointIndex];
    };
    for (std::uint16_t jointIndex = 0; jointIndex < m->rigGeometry->NumJoints(); jointIndex++)
    {
        Eigen::Transform<float, 3, Eigen::Affine>& localTransform = jointMatrices[jointIndex];
        const int parentJointIndex = getJointParent(jointIndex);
        if (parentJointIndex > -1)
        {
            auto parentTransform = jointMatrices[parentJointIndex];
            localTransform = parentTransform.inverse() * jointMatrices[jointIndex];
        }
        else
        {
            localTransform = jointMatrices[jointIndex];
        }
        Eigen::Matrix<float, 3, 3> InJointRotation = EulerXYZ(inJointRotations[jointIndex * 3 + 0], inJointRotations[jointIndex * 3 + 1], inJointRotations[jointIndex * 3 + 2]);
        localTransform.linear() = InJointRotation;
        if(parentJointIndex > -1)
        {
            localTransform = jointMatrices[parentJointIndex] * localTransform;
        }
    } 
}

void BodyShapeEditor::VolumetricallyFitHandAndFeetJoints(State& State)
{
    auto translationEstimates = m->jointEstimator.EstimateJointWorldTranslations(State.m->RigMeshes[0].Vertices());
    const std::vector<int>& jointHierarchy = m->rigGeometry->GetJointParentIndices();
    const std::vector<std::string>& jointNames = m->rigGeometry->GetJointNames();
    const int n = static_cast<int>(jointHierarchy.size());
    
    std::unordered_map<std::string, int> nameToIdx;
    nameToIdx.reserve(n);
    for (int i = 0; i < n; ++i) 
    {
        nameToIdx.emplace(jointNames[i], i);
    }
    std::vector<int> jointIndicesToUpdate; 
    std::vector<char> mark(n, 0);
    auto markIfFound = [&](const char* nm){
        auto it = nameToIdx.find(nm);
        if (it != nameToIdx.end())
        {
            mark[it->second] = 1;
            jointIndicesToUpdate.push_back(it->second);
        }
    };
    markIfFound("hand_l");
    markIfFound("hand_r");
    markIfFound("foot_l");
    markIfFound("foot_r");
    
    for (int i = 0; i < n; ++i) {
        int p = jointHierarchy[i];
        if (mark[i] != 1 && p > 0 && mark[p] == 1) 
        {
            mark[i] = 1;
            jointIndicesToUpdate.push_back(i);
        }
    }

    std::vector<Eigen::Transform<float, 3, Eigen::Affine>> jointMatrices = State.GetJointBindMatrices();
    Eigen::Matrix<float, 3, -1> jointPositions(3, (int)jointMatrices.size());
    for (size_t i = 0; i < m->rigGeometry->GetBindMatrices().size(); ++i)
    {
        jointPositions.col(i) = jointMatrices[i].translation();
    }
    for (int  i : jointIndicesToUpdate) {
        jointPositions.col(i) = translationEstimates.col(i);
        jointMatrices[i].translation() = translationEstimates.col(i);
    }
    SetNeutralJointsTranslations(State, jointPositions);
    
    jointIndicesToUpdate.push_back(jointHierarchy[nameToIdx["hand_l"]]);
    jointIndicesToUpdate.push_back(jointHierarchy[nameToIdx["hand_r"]]);
    jointIndicesToUpdate.push_back(jointHierarchy[nameToIdx["foot_l"]]);
    jointIndicesToUpdate.push_back(jointHierarchy[nameToIdx["foot_r"]]);
    m->jointEstimator.FixJointOrients(*m->rigGeometry, State.m->JointBindMatrices, State.GetMesh(0).Vertices());
    
}

void BodyShapeEditor::SetNeutralMesh(State& state, const Eigen::Ref<const Eigen::Matrix<float, 3, -1>>& inMesh)
{
    const auto baseMesh = state.GetMesh(0).Vertices() - state.m->VertexDeltas;
    const auto& mapping = m->bodyToCombinedMapping[0]; 
    if(inMesh.cols() == static_cast<int>(mapping.size()))
    {
        for (size_t i = 0; i < mapping.size(); ++i)
        {
            int targetCol = mapping[i];
            state.m->VertexDeltas.col(targetCol) = inMesh.col(i) - baseMesh.col(targetCol);
        }
    } else {
        state.m->VertexDeltas = inMesh - baseMesh; 
    }
    EvaluateState(state);
}

void BodyShapeEditor::ResetPoseGuiControls(State& State)
{
    auto guiControls = State.GetGuiControls();
    for (int i = 0; i < GetGuiControlNames().size(); ++i)
    {
        const auto& guiControlName = GetGuiControlNames()[i];
        if (guiControlName.starts_with("pose_"))
        {
            guiControls[i] = 0.0;
        }
    }
    State.SetGuiControls(guiControls);
}

void BodyShapeEditor::ResetFaceState(State& State)
{
    if (State.m->faceState)
    {
        State.m->faceState.reset();
        if (m->facePatchBlendModel)
        {
            State.m->faceState = m->facePatchBlendModel->CreateState();
        }
    }
    EvaluateState(State);
}

void BodyShapeEditor::Init(std::shared_ptr<BodyLogic<float>> bodyLogic,
    std::shared_ptr<BodyGeometry<float>> combinedBodyArchetypeGeometry,
    std::shared_ptr<RigLogic<float>> CombinedBodyRigLogic,
    std::shared_ptr<BodyGeometry<float>> bodyGeometry,
    av::ConstArrayView<BodyMeasurement> contours,
    const std::vector<std::map<std::string, std::map<std::string, float>>>& jointSkinningWeightLodPropagationMap,
    const std::vector<int>& maxSkinWeightsPerVertexForEachLod,
    std::shared_ptr<const LodGeneration<float>> combinedLodGenerationData,
    const std::map<std::string, VertexWeights<float>>& partWeights)
{
    m->minMeasurementInput.clear();
    m->maxMeasurementInput.clear();
    m->variableMinMeasurementInput.clear();
    m->variableMaxMeasurementInput.clear();
    m->heightConstraintIndex = -1;
    m->numBaseRawControls = bodyLogic->NumRawControls();
    m->numBaseGuiControls = bodyLogic->NumGUIControls();

    if (!m->poseLogic || m->poseLogic->NumRawControls() == bodyLogic->NumRawControls())
    {
        m->poseLogic = bodyLogic;
    }

    m->rigGeometry = bodyGeometry;
    m->combinedBodyArchetypeRigGeometry = combinedBodyArchetypeGeometry;
    m->combinedLodGenerationData = combinedLodGenerationData;
    m->partWeights = partWeights;
    m->rbfControlOffset = CombinedBodyRigLogic->NumRawControls() + CombinedBodyRigLogic->NumMLControls() + CombinedBodyRigLogic->NumPsdControls();
    if (!m->threadPool)
    {
        m->threadPool = TaskThreadPool::GlobalInstance(true);
    }

    m->rigGeometry->SetThreadPool(m->threadPool);

    m->Constraints.assign(contours.begin(), contours.end());

    const std::vector<std::string>& guiControlNames = m->poseLogic->GuiControlNames();
    const std::vector<std::string>& rawControlNames = m->poseLogic->RawControlNames();
    if (CombinedBodyRigLogic)
    {
        m->jointGroupInputIndices = CombinedBodyRigLogic->GetJointGroupInputIndices();
        m->jointGroupOutputIndices = CombinedBodyRigLogic->GetJointGroupOutputIndices();
        m->jointGroupLODs = CombinedBodyRigLogic->GetJointGroupLODs();
    }

    m->localIndices.clear();
    m->localShapeIndices.clear();
    m->localSkeletonIndices.clear();
    m->globalIndices.clear();
    m->poseIndices.clear();
    {
        for (int i = 0; i < int(guiControlNames.size()); ++i)
        {
            const std::string& name = guiControlNames[i];
            if (name.find("global_") != name.npos)
            {
                m->globalIndices.emplace_back(i);
            }
            else if (name.find("local_") != name.npos)
            {
                m->localIndices.emplace_back(i);
                // Joint controls ending with _0 are proportions (first PCA mode = bone lengths)
                if (name.find("local_joint") != name.npos && name.ends_with("_0"))
                {
                    m->localSkeletonIndices.emplace_back(i);
                }
                else
                {
                    m->localShapeIndices.emplace_back(i);
                }
            }
            else if (name.find("pose_") != name.npos)
            {
                m->poseIndices.emplace_back(i);
            }
            else
            {
                CARBON_CRITICAL("unknown control \"{}\"", name);
            }
        }
    }

    m->rawLocalIndices.clear();
    m->rawPoseIndices.clear();
    {
        for (int i = 0; i < int(rawControlNames.size()); ++i)
        {
            const std::string& name = rawControlNames[i];
            if (name.find("local_") != name.npos)
            {
                m->rawLocalIndices.emplace_back(i);
            }
            else if (name.find("pose_") != name.npos)
            {
                m->rawPoseIndices.emplace_back(i);
            }
            else
            {
                CARBON_CRITICAL("unknown raw control \"{}\"", name);
            }
        }
    }


    Eigen::SparseMatrix<float, Eigen::ColMajor> invertedJointMatrix = m->poseLogic->GetJointMatrix(0);

    std::map<std::string, std::vector<int>> skeletonPcaControls;
    std::map<std::string, std::vector<int>> shapePcaControls;
    std::map<std::string, std::string> symmetricPartMapping;
    std::set<std::string> regionNamesSet;
    std::vector<int> jointControls;
    std::vector<int> shapeControls;
    for (int i = 0; i < int(rawControlNames.size()); ++i)
    {
        std::string name = rawControlNames[i];
        size_t suffixPos = name.find_last_of('_');
        if (suffixPos != std::string::npos)
        {
            name = name.substr(0, suffixPos);
        }
        const bool isLeft = StringEndsWith(name, "_l");
        const bool isRight = StringEndsWith(name, "_r");
        // const bool isCenter = !isLeft && !isRight;
        const bool isPose = StringStartsWith(name, "pose");
        std::string partname = name;
        if (StringStartsWith(name, "local_joint_"))
        {
            // skeleton pca
            partname = ReplaceSubstring(partname, "local_", "");
            skeletonPcaControls[partname].push_back(i);
            jointControls.push_back(i);

            auto regionName = ReplaceSubstring(partname, "joint_", "");
            for (Eigen::SparseMatrix<float, Eigen::ColMajor>::InnerIterator it(invertedJointMatrix, i); it; ++it)
            {
                m->regionToJoints[regionName].emplace(static_cast<int>(it.row() / 9));
            }
        }
        else if (StringStartsWith(name, "local_"))
        {
            // shape pca
            partname = ReplaceSubstring(partname, "local_", "");
            shapePcaControls[partname].push_back(i);
            shapeControls.push_back(i);
        }
        else if (!isPose)
        {
            LOG_ERROR("unknown control {}", rawControlNames[i]);
        }

        if (!isPose)
        {
            if (isLeft)
            {
                symmetricPartMapping[partname] = partname.substr(0, partname.size() - 2) + "_r";
            }
            else if (isRight)
            {
                symmetricPartMapping[partname] = partname.substr(0, partname.size() - 2) + "_l";
            }
            else
            {
                symmetricPartMapping[partname] = partname;
            }
            regionNamesSet.insert(partname);
        }
    }
    m->skeletonPcaControls = skeletonPcaControls;
    m->shapePcaControls = shapePcaControls;
    m->symmetricPartMapping = symmetricPartMapping;
    m->regionNames = std::vector<std::string>(regionNamesSet.begin(), regionNamesSet.end());

    m->rawToGuiControls = std::vector<int>(rawControlNames.size(), -1);
    m->guiToRawControls = std::vector<int>(guiControlNames.size(), -1);
    for (int i = 0; i < (int)rawControlNames.size(); ++i)
    {
        m->rawToGuiControls[i] = GetItemIndex<std::string>(m->poseLogic->GuiControlNames(), rawControlNames[i]);
    }
    for (int i = 0; i < (int)guiControlNames.size(); ++i)
    {
        m->guiToRawControls[i] = GetItemIndex<std::string>(m->poseLogic->RawControlNames(), guiControlNames[i]);
    }

    // get mapping matrix from gui to raw controls
    m->guiToRawMappingMatrix = Eigen::SparseMatrix<float, Eigen::RowMajor>(m->poseLogic->NumRawControls(), m->poseLogic->NumGUIControls());
    for (const auto& mapping : m->poseLogic->GuiToRawMapping())
    {
        m->guiToRawMappingMatrix.coeffRef(mapping.outputIndex, mapping.inputIndex) += mapping.slope;
        if (mapping.cut != 0)
        {
            CARBON_CRITICAL("invalid cut value {}", mapping.cut);
        }
    }
    m->guiToRawMappingMatrix.makeCompressed();

    {
        Eigen::MatrixXf A = Eigen::MatrixXf(m->guiToRawMappingMatrix)(Eigen::all, m->globalIndices);
        m->rawToGlobalGuiControlsSolveMatrix = (A.transpose() * A).inverse() * A.transpose();
    }

    m->meshTriangles.resize(NumLODs());
    // get lod 0 from the pca model rig geometry, as we will always have this (combinedBodyArchetypeRigGeometry is optional)
    Mesh<float> triMesh = m->rigGeometry->GetMesh(0);
    triMesh.Triangulate();
    m->meshTriangles[0] = triMesh.Triangles();
    m->triTopology = std::make_shared<Mesh<float>>(triMesh);
    m->heTopology = std::make_shared<HalfEdgeMesh<float>>(triMesh);

    if (m->combinedBodyArchetypeRigGeometry)
    {
        for (size_t i = 1; i < static_cast<size_t>(NumLODs()); ++i)
        {
            triMesh = m->combinedBodyArchetypeRigGeometry->GetMesh(static_cast<int>(i));
            triMesh.Triangulate();
            m->meshTriangles[i] = triMesh.Triangles();
        }
    }

    m->symControls = std::make_unique<SymmetricControls<float>>(*m->poseLogic);
    BoundedVectorVariable<float> pose { m->poseLogic->NumGUIControls() };
    Eigen::VectorXf guiWeight = Eigen::VectorXf::Zero(m->poseLogic->NumGUIControls());
    for (const auto& index : m->localIndices)
    {
        guiWeight[index] = 1.0f;
    }
    for (const auto& index : m->globalIndices)
    {
        guiWeight[index] = 0.33f;
    }
    m->gwm = SparseMatrix<float>(guiWeight.size(), guiWeight.size());
    m->gwm.setIdentity();
    m->gwm.diagonal() = guiWeight;

    m->maxSkinWeights = maxSkinWeightsPerVertexForEachLod;

    m->jointSkinningWeightLodPropagationMap = jointSkinningWeightLodPropagationMap;

    {
        // create a linear evaluation matrix
        Eigen::MatrixXf identityEvaluationMatrix = Eigen::MatrixXf::Zero(m->rigGeometry->GetMesh(0).NumVertices() * 3, (int)m->rawLocalIndices.size());
        Eigen::MatrixXf jointEvaluationMatrix = Eigen::MatrixXf::Zero(m->rigGeometry->GetBindMatrices().size() * 3, (int)m->rawLocalIndices.size());
        Eigen::VectorXf zeroRawControls = Eigen::VectorXf::Zero(m->poseLogic->NumRawControls());
        DiffData<float> zeroJoints = m->poseLogic->EvaluateJoints(0, zeroRawControls);
        BodyGeometry<float>::State zeroState;
        m->rigGeometry->EvaluateBodyGeometry(0, zeroJoints, zeroRawControls, zeroState);
        Eigen::Matrix3Xf zeroVertices = zeroState.Vertices().Matrix();

        auto calcVertexEvalMatrices = [&](int start, int end)
        {
            const auto& blendShapeMap = m->rigGeometry->GetBlendshapeMap(0);
            const auto& blendShapes = m->rigGeometry->GetBlendshapeMatrix(0);
            for (int i = start; i < end; ++i)
            {
                const int rawControlIndex = shapeControls[i];
                identityEvaluationMatrix.col(rawControlIndex) = blendShapes.col(blendShapeMap[rawControlIndex]);
            }
        };

        auto calcJointMatrices = [&](int start, int end)
        {
            BodyGeometry<float>::State geometryState;
            for (int i = start; i < end; ++i)
            {
                const int rawControlIndex = jointControls[i];
                Eigen::VectorXf rawControls = Eigen::VectorXf::Zero(m->poseLogic->NumRawControls());
                rawControls[rawControlIndex] = 1.0f;
                DiffData<float> joints = m->poseLogic->EvaluateJoints(0, rawControls);
                m->rigGeometry->EvaluateBodyGeometry(0, joints, rawControls, geometryState);
                identityEvaluationMatrix.col(rawControlIndex) = (geometryState.Vertices().Matrix() - zeroVertices).reshaped();
                for (int ji = 0; ji < (int)geometryState.GetWorldMatrices().size(); ++ji)
                {
                    jointEvaluationMatrix.col(rawControlIndex).segment(3 * ji, 3) = geometryState.GetWorldMatrices()[ji].translation() - m->rigGeometry->GetBindMatrices()[ji].translation();
                }
            }
        };

        m->threadPool->AddTaskRangeAndWait((int)jointControls.size(), calcJointMatrices);
        m->threadPool->AddTaskRangeAndWait((int)shapeControls.size(), calcVertexEvalMatrices);
        m->identityVertexEvaluationMatrix = identityEvaluationMatrix.sparseView(0, 0);
        m->identityVertexEvaluationMatrix.makeCompressed();

        m->identityJointEvaluationMatrix = jointEvaluationMatrix.sparseView(0, 0);
        m->identityJointEvaluationMatrix.makeCompressed();

        // create the identity evaluation matrix based on the symmetric constrols
        const auto& symToGuiMat = m->symControls->SymmetricToGuiControlsMatrix();
        const auto& guiToRawMat = m->guiToRawMappingMatrix;
        Eigen::SparseMatrix<float, Eigen::RowMajor> rawLocalIndicesMat(m->rawLocalIndices.size(), m->rawLocalIndices.size());
        for (int i = 0; i < m->rawLocalIndices.size(); ++i)
        {
            rawLocalIndicesMat.coeffRef(i, m->rawLocalIndices[i]) = 1.0f;
        }
        rawLocalIndicesMat.makeCompressed();
        m->symmetricIdentityVertexEvaluationMatrix = m->identityVertexEvaluationMatrix * (rawLocalIndicesMat * guiToRawMat * symToGuiMat);
    }

    m->Constraints = CreateState()->m->Constraints;

    // retrieve floor index
    for (size_t i = 0; i < m->Constraints.size(); ++i)
    {
        if (m->Constraints[i].GetName() == "Height")
        {
            m->floorIndex = m->Constraints[i].GetVertexIDs().front();
            for (int vID : m->Constraints[i].GetVertexIDs())
            {
                if (m->rigGeometry->GetMesh(0).Vertices().col(vID)[1] < m->rigGeometry->GetMesh(0).Vertices().col(m->floorIndex)[1])
                {
                    m->floorIndex = vID;
                }
            }
        }
    }
}

std::shared_ptr<BodyLogic<float>> BodyShapeEditor::GetBodyLogic() const { return m->poseLogic; }

const std::vector<std::string>& BodyShapeEditor::GetGuiControlNames() const { return m->poseLogic->GuiControlNames(); }
const std::vector<std::string>& BodyShapeEditor::GetRawControlNames() const { return m->poseLogic->RawControlNames(); }

std::vector<std::vector<int>> ReadBodyToCombinedMapping(const JsonElement& json)
{
    std::vector<std::vector<int>> mappings {};

    if (!json.Contains("body_to_combined"))
    {
        CARBON_CRITICAL("Invalid json file. Missing \"body_to_combined\" mapping.");
    }

    const std::uint16_t LODCount = 4u;

    if (json["body_to_combined"].Size() == LODCount)
    {
        mappings = json["body_to_combined"].Get<std::vector<std::vector<int>>>();
    }
    else
    {
        mappings.push_back(json["body_to_combined"].Get<std::vector<int>>());
        mappings.resize(LODCount);
    }
    return mappings;
}

std::vector<BodyShapeEditor::Keypoint> ReadKeypoints(const JsonElement& json)
{
    std::vector<BodyShapeEditor::Keypoint> keypoints {};

    if (!json.Contains("keypoints"))
    {
        CARBON_CRITICAL("Invalid json file. Missing \"keypoints\" mapping.");
    }

    const auto& keyPointsJson = json["keypoints"].Array();
    for (const auto& keyPoint : keyPointsJson)
    {
        BodyShapeEditor::Keypoint kp;
        if (keyPoint.Contains("index"))
        {
            kp.index = keyPoint["index"].Get<int>();
        }
        if (keyPoint.Contains("name"))
        {
            kp.name = keyPoint["name"].String();
        }
        keypoints.push_back(kp);
    }
    return keypoints;
}

std::vector<int> ReadFitToTargetIndices(const JsonElement& json)
{
    if (!json.Contains("fit_to_target_indices"))
    {
        return {};
    }
    return json["fit_to_target_indices"].Get<std::vector<int>>();
}

std::vector<std::vector<int>> ReadBodyToCombinedMapping(const std::string& jsonString)
{
    const JsonElement json = ReadJson(jsonString);
    return ReadBodyToCombinedMapping(json);
}

void BodyShapeEditor::Init(const dna::Reader* reader,
    trio::BoundedIOStream* rbfModelStream,
    trio::BoundedIOStream* skinModelStream,
    dna::Reader* InCombinedArchetypeBodyDnaReader,
    const std::vector<std::map<std::string,
        std::map<std::string,
            float>>>& JointSkinningWeightLodPropagationMap,
    const std::vector<int>& maxSkinWeightsPerVertexForEachLod,
    std::shared_ptr<const LodGeneration<float>> combinedLodGenerationData)
{
    if (!m->threadPool)
    {
        m->threadPool = TaskThreadPool::GlobalInstance(true);
    }
    auto rigLogic = std::make_shared<BodyLogic<float>>();
    auto rigGeometry = std::make_shared<BodyGeometry<float>>(m->threadPool);
    std::shared_ptr<BodyGeometry<float>> combinedArchetypeRigGeometry = nullptr;
    std::shared_ptr<RigLogic<float>> combinedArchetypeRigLogic;
    if (!rigLogic->Init(reader))
    {
        CARBON_CRITICAL("failed to decode rig");
    }
    if (!rigGeometry->Init(reader))
    {
        CARBON_CRITICAL("failed to decode rig");
    }
    if (InCombinedArchetypeBodyDnaReader)
    {
        combinedArchetypeRigGeometry = std::make_shared<BodyGeometry<float>>(m->threadPool);
        if (!combinedArchetypeRigGeometry->Init(InCombinedArchetypeBodyDnaReader))
        {
            CARBON_CRITICAL("failed to decode body archetype");
        }
        combinedArchetypeRigLogic = std::make_shared<RigLogic<float>>();
        if (!combinedArchetypeRigLogic->Init(InCombinedArchetypeBodyDnaReader))
        {
            CARBON_CRITICAL("failed to decode body archetype");
        }
    }

    const auto pcaJsonStringView = reader->getMetaDataValue("pca_model");
    const JsonElement pcaModelJson = ReadJson(std::string { pcaJsonStringView.data(), pcaJsonStringView.size() });
    const std::vector<BodyMeasurement> contours = BodyMeasurement::FromJSON(pcaModelJson, rigGeometry->GetMesh(0).Vertices());

    if (pcaModelJson.Contains("joint_estimator"))
    {
        m->jointEstimator.Init(pcaModelJson["joint_estimator"]);
    }

    if (pcaModelJson.Contains("pose_logic"))
    {
        std::vector<std::string> poseLogicLines;
        for (const auto& line : pcaModelJson["pose_logic"].Array())
        {
            poseLogicLines.push_back(line.String());
        }
        m->poseLogic = PoseLogicFromString(poseLogicLines, rigLogic, rigGeometry, m->jointEstimator.CoreJoints());
        m->poseLogic->InitRBFJointMatrix(InCombinedArchetypeBodyDnaReader);
        m->rbfLogic = std::make_shared<RBFLogic<float>>();
        m->rbfLogic->Init(InCombinedArchetypeBodyDnaReader);
        m->twistSwingLogic = std::make_shared<TwistSwingLogic<float>>();
        m->twistSwingLogic->Init(InCombinedArchetypeBodyDnaReader, true);
    }

    if (pcaModelJson.Contains("solve_hierarchy"))
    {
        m->solveSteps = pcaModelJson["solve_hierarchy"].Get<std::vector<std::pair<std::vector<std::string>, std::vector<std::string>>>>();
        for (auto& pair : m->solveSteps)
        {
            for (auto& name : pair.first)
            {
                name = BodyMeasurement::GetAlias(name);
            }
        }
    }
    if (pcaModelJson.Contains("model_version"))
    {
        m->ModelVersion = pcaModelJson["model_version"].Get<std::string>();
    }
    else
    {
        m->ModelVersion = "0.4.4";
    }

    std::map<std::string, VertexWeights<float>> partWeights;
    if (pcaModelJson.Contains("part_weights"))
    {
        partWeights = VertexWeights<float>::LoadAllVertexWeights(pcaModelJson["part_weights"], rigGeometry->GetMesh(0).NumVertices());
    }
    if (skinModelStream == nullptr)
    {
        m->skinWeightsPCA.ReadFromDNA(reader, "skin_model");
    }
    else
    {
        m->skinWeightsPCA.ReadFromStream(skinModelStream);
    }

    for (std::uint32_t i = 0; i < reader->getMetaDataCount(); ++i)
    {
        auto keyView = reader->getMetaDataKey(i); 
        const char* prefix = "skin_model-";
        size_t prefixLen = std::strlen(prefix);
        if (keyView.size() >= prefixLen && std::strncmp(keyView.data(), prefix, prefixLen) == 0)
        {
            auto skinModelVersionView = keyView.subview(prefixLen, keyView.size() - prefixLen);
            std::string skinModelVersion {skinModelVersionView.begin(), skinModelVersionView.end()};
            SparseMatrixPCA smPCA;
            smPCA.ReadFromDNA(reader, {keyView.begin(), keyView.end()}); 
            m->skinningModels.try_emplace(skinModelVersion, std::move(smPCA)); 
        }
    }

    if (rbfModelStream == nullptr)
    {
        m->rbfPCA.ReadFromDNA(reader, "rbf_model");
    }
    else
    {
        m->rbfPCA.ReadFromStream(rbfModelStream);
    }
    Init(rigLogic,
        combinedArchetypeRigGeometry,
        combinedArchetypeRigLogic,
        rigGeometry,
        contours,
        JointSkinningWeightLodPropagationMap,
        maxSkinWeightsPerVertexForEachLod,
        combinedLodGenerationData,
        partWeights);

    m->bodyToCombinedMapping = ReadBodyToCombinedMapping(pcaModelJson);
    m->keypoints = ReadKeypoints(pcaModelJson);
    m->fitToTargetIndices = ReadFitToTargetIndices(pcaModelJson);

    // create the reverse mapping
    m->combinedToBodyMapping = std::vector<std::map<int, int>>(m->bodyToCombinedMapping.size());
    for (size_t lod = 0; lod < m->bodyToCombinedMapping.size(); ++lod)
    {
        for (size_t i = 0; i < m->bodyToCombinedMapping[lod].size(); ++i)
        {
            const int combinedIndex = m->bodyToCombinedMapping[lod][i];
            m->combinedToBodyMapping[lod][combinedIndex] = int(i);
        }
    }
}

void BodyShapeEditor::SetFittingVertexIDs(const std::vector<int>& vertexIds) { m->combinedFittingIndices = vertexIds; }

void BodyShapeEditor::SetNeckSeamVertexIDs(const std::vector<std::vector<int>>& vertexIds)
{
    m->neckSeamIndices = vertexIds;

    // set up skinning weight snap configs from the neck seam indices
    m->skinningWeightSnapConfigs.resize(m->combinedBodyArchetypeRigGeometry->GetNumLODs() - 1);
    for (int lod = 1; lod < m->combinedBodyArchetypeRigGeometry->GetNumLODs(); ++lod)
    {
        m->skinningWeightSnapConfigs[size_t(lod - 1)] = m->CalcNeckSeamSkinningWeightsSnapConfig(lod);
    }
}

void BodyShapeEditor::SetBodyToCombinedMapping(int lod, const std::vector<int>& bodyToCombinedMapping)
{
    if (lod >= m->bodyToCombinedMapping.size())
    {
        m->bodyToCombinedMapping.resize(lod + 1u);
    }
    m->bodyToCombinedMapping[lod].assign(bodyToCombinedMapping.begin(),
        bodyToCombinedMapping.end());
}

const std::vector<int>& BodyShapeEditor::GetBodyToCombinedMapping(int lod) const
{
    return m->bodyToCombinedMapping[lod];
}

void BodyShapeEditor::Private::SetMinMaxMeasurements(const State& State)
{
	minMeasurementInput.resize(Constraints.size());
	maxMeasurementInput.resize(Constraints.size());
	variableMinMeasurementInput.resize(Constraints.size());
	variableMaxMeasurementInput.resize(Constraints.size());

	std::vector<int> missingIndices {};
	for (int i = 0; i < Constraints.size(); i++)
	{
		minMeasurementInput[i] = Constraints[i].GetFixedMinInput();
		maxMeasurementInput[i] = Constraints[i].GetFixedMaxInput();
		variableMinMeasurementInput[i] = Constraints[i].GetVariableMinInput();
		variableMaxMeasurementInput[i] = Constraints[i].GetVariableMaxInput();

		bool fixedMeasurementsSet = minMeasurementInput[i] != BodyMeasurement::InvalidValue &&
			maxMeasurementInput[i] != BodyMeasurement::InvalidValue;
		
		bool variableMeasurementsSet = variableMinMeasurementInput[i].first != BodyMeasurement::InvalidValue &&
			variableMinMeasurementInput[i].second != BodyMeasurement::InvalidValue &&
			variableMaxMeasurementInput[i].first != BodyMeasurement::InvalidValue &&
			variableMaxMeasurementInput[i].second != BodyMeasurement::InvalidValue;

		if (!fixedMeasurementsSet && !variableMeasurementsSet)
		{
			missingIndices.push_back(i);
		}
		else if (fixedMeasurementsSet && !variableMeasurementsSet)
		{
			variableMinMeasurementInput[i].first = minMeasurementInput[i];
			variableMinMeasurementInput[i].second = minMeasurementInput[i];
			variableMaxMeasurementInput[i].first = maxMeasurementInput[i];
			variableMaxMeasurementInput[i].second = maxMeasurementInput[i];
		}
		else if (!fixedMeasurementsSet && variableMeasurementsSet)
		{
			minMeasurementInput[i] = variableMinMeasurementInput[i].first;
			maxMeasurementInput[i] = variableMaxMeasurementInput[i].second;
		}
	}

	if (missingIndices.empty())
	{
		return;
	}

	const auto GetMeasurements = [&](const Eigen::VectorXf& pose)
	{
		const DiffData<float> rawControls = poseLogic->EvaluateRawControls(pose);
		const DiffData<float> joints = poseLogic->EvaluateJoints(0, rawControls);
		BodyGeometry<float>::State state;
		rigGeometry->EvaluateBodyGeometry(0, joints, rawControls, state);
		return BodyMeasurement::GetBodyMeasurements(State.m->Constraints, state.Vertices().Matrix(), rawControls.Value());
	};

	Eigen::VectorXf minVals = Eigen::VectorXf::Constant(State.m->Constraints.size(), 1000000.0f);
	Eigen::VectorXf maxVals = Eigen::VectorXf::Constant(State.m->Constraints.size(), -1000000.0f);
	Eigen::VectorXf pose = Eigen::VectorXf::Zero(poseLogic->NumGUIControls());
	const float rawControlRange = 5.f;

	for (size_t i = 0; i < globalIndices.size(); i++)
	{
	    pose.setZero();
		pose[globalIndices[i]] = rawControlRange;
		Eigen::VectorXf measurements = GetMeasurements(pose);
		minVals = minVals.cwiseMin(measurements);
		maxVals = maxVals.cwiseMax(measurements);
		pose[globalIndices[i]] = -rawControlRange;
		measurements = GetMeasurements(pose);
		minVals = minVals.cwiseMin(measurements);
		maxVals = maxVals.cwiseMax(measurements);
	}

	for (int i : missingIndices)
	{
		if (State.m->Constraints[i].GetType() == BodyMeasurement::type_t::Semantic)
		{
			minVals[i] *= 1.5f;
			maxVals[i] *= 1.5f;
		}
        minMeasurementInput[i] = minVals[i];
        maxMeasurementInput[i] = maxVals[i];
		variableMinMeasurementInput[i] = {minVals[i], minVals[i]};
		variableMaxMeasurementInput[i] = {maxVals[i], maxVals[i]};
	}
}

void BodyShapeEditor::Private::ScaleMinMaxMeasurements(const State& State)
{
    const float scaleFactor = State.m->ScaleFactor;
    
    std::vector<bool> applyScaleFactorToMeasurementInput;
    applyScaleFactorToMeasurementInput.reserve(State.m->Constraints.size());
    for (int i = 0; i < Constraints.size(); i++)
    {
        bool shouldApplyScale = Constraints[i].GetType() != BodyMeasurement::Semantic;
        applyScaleFactorToMeasurementInput.push_back(shouldApplyScale);
    }

    // Scale all min/max measurement inputs by the scale factor
    for (size_t i = 0; i < minMeasurementInput.size(); ++i)
    {
        if (applyScaleFactorToMeasurementInput[i])
        {
            minMeasurementInput[i] *= scaleFactor;
            maxMeasurementInput[i] *= scaleFactor;    
        }
    }

    // Scale variable min/max measurement inputs (both elements of the pair)
    for (size_t i = 0; i < variableMinMeasurementInput.size(); ++i)
    {
        if (applyScaleFactorToMeasurementInput[i])
        {
            variableMinMeasurementInput[i].first *= scaleFactor;
            variableMinMeasurementInput[i].second *= scaleFactor;
            variableMaxMeasurementInput[i].first *= scaleFactor;
            variableMaxMeasurementInput[i].second *= scaleFactor;
        }
    }
}

void BodyShapeEditor::EvaluateConstraintRange(const State& State, av::ArrayView<float> MinValues, av::ArrayView<float> MaxValues, bool bScaleWithHeight) const
{
	const auto& constraints = State.m->Constraints;
	if ((MinValues.size() != MaxValues.size()) || (MinValues.size() != constraints.size()))
	{
		CARBON_CRITICAL("Output values buffer is not of right size");
	}
	
	m->SetMinMaxMeasurements(State);
	m->ScaleMinMaxMeasurements(State);

	if (bScaleWithHeight)
	{
		if (m->heightConstraintIndex < 0)
		{
			for (int i = 0; i < constraints.size(); i++)
			{
				const BodyMeasurement& constraint = constraints[i];
				if (constraint.GetName() == "Height" || constraint.GetName() == "height")
				{
					m->heightConstraintIndex = i;
					break;
				}
			}
		}

		if (m->heightConstraintIndex < 0 || m->heightConstraintIndex >= constraints.size())
		{
			CARBON_CRITICAL("Constraints must include a valid Height constraint");
		}

		// Get height constraint range and height measurement. Calculate height ratio to lerp ranges with.
		const auto& measurements = State.GetNamedConstraintMeasurements();

        float height = 177.5f;
        // Get height from constraint target if available, otherwise from measurement 
        if (!State.GetConstraintTarget(m->heightConstraintIndex, height)) 
        {
            height = measurements[m->heightConstraintIndex];
        }
		
		float min = m->variableMinMeasurementInput[m->heightConstraintIndex].first;
		float max = m->variableMaxMeasurementInput[m->heightConstraintIndex].second;
		if (max <= min)
		{
			CARBON_CRITICAL("Height constraint invalid. Max is less than or equal to Min ");
		}
		float heightRatio = (height - min) / (max - min);
		heightRatio = std::clamp(heightRatio, 0.f, 1.f);

		for (int i = 0; i < m->variableMinMeasurementInput.size(); ++i)
		{
			MinValues[i] = std::lerp(m->variableMinMeasurementInput[i].first, m->variableMinMeasurementInput[i].second, heightRatio);
			MaxValues[i] = std::lerp(m->variableMaxMeasurementInput[i].first, m->variableMaxMeasurementInput[i].second, heightRatio);
		}
	}
	else
	{
		std::copy_n(m->minMeasurementInput.data(), m->minMeasurementInput.size(), MinValues.data());
		std::copy_n(m->maxMeasurementInput.data(), m->maxMeasurementInput.size(), MaxValues.data());
	}
}

std::shared_ptr<BodyShapeEditor::State> BodyShapeEditor::RestoreState(trio::BoundedIOStream* InputStream)
{
    auto state = std::shared_ptr<State>(new State());
    state->m->GuiControls = Eigen::VectorX<float>::Zero(m->poseLogic->NumGUIControls());
    state->m->GuiControlsPrior = Eigen::VectorX<float>::Zero(m->poseLogic->NumGUIControls());
    state->m->RawControls = Eigen::VectorX<float>::Zero(m->poseLogic->NumRawControls());
    state->m->Constraints = m->Constraints;
    state->m->JointBindMatrices = m->rigGeometry->GetBindMatrices();
    state->m->JointDeltas = Eigen::Matrix<float, 3, -1>::Zero(3, m->rigGeometry->NumJoints());
    bool success = true;
    MHCBinaryInputArchive archive(InputStream);

    int32_t MagicNumber = { -1 };
    int32_t Version = { -1 };
    archive(MagicNumber);
    archive(Version);
    if (MagicNumber != m->MagicNumber)
    {
        LOG_ERROR("stream does not contain a MHC body state");
        success = false;
    }
    if ((Version < 1) || (Version > 12))
    {
        LOG_ERROR("version {} is not supported", Version);
        success = false;
    }

    SparseMatrix<float> PreviousSkinning;
    if (success)
    {
        if (Version > 3)
        {
            archive(state->m->ModelVersion);
        }
        else
        {
            state->m->ModelVersion = "0.4.4";
        }
        DeserializeEigenMatrix(archive, InputStream, state->m->GuiControls);
        if (state->m->GuiControls.size() != m->poseLogic->NumGUIControls())
        {
            if (Version > 8) {
                state->m->GuiControls.setZero(m->poseLogic->NumGUIControls());
            }
            state->m->GuiControls.conservativeResize(m->poseLogic->NumGUIControls());
        }
        
        if (Version < 10)
        {
            ResetPoseGuiControls(*state);
        }

        state->m->GuiControlsPrior = state->m->GuiControls;

        // Target Measurements
        if (Version > 3)
        {
            std::size_t targetMeasurementsSize;
            archive(targetMeasurementsSize);
            state->m->TargetMeasurements.reserve(targetMeasurementsSize);
            for (std::size_t i = 0; i < targetMeasurementsSize; i++)
            {
                std::string targetName;
                float targetValue;

                archive(targetName);
                targetName = BodyMeasurement::GetAlias(targetName);
                archive(targetValue);
                auto constraintIter = std::find_if(m->Constraints.begin(), m->Constraints.end(), [&targetName](const auto& Constraint)
                    { return Constraint.GetName() == targetName; });
                if (constraintIter != m->Constraints.end())
                {
                    state->m->TargetMeasurements.push_back({ static_cast<int>(std::distance(m->Constraints.begin(), constraintIter)), targetValue });
                }
            }
        }
        else
        {
            archive(state->m->TargetMeasurements);
            // We cant be sure if indices will be respected in newer version of model, hopefully by then everyone will migrate to 0.4.5
            if ((m->ModelVersion != "0.4.5") && (m->ModelVersion != "0.4.6"))
            {
                state->m->TargetMeasurements.clear();
            }
        }

        DeserializeEigenMatrix(archive, InputStream, state->m->VertexDeltas);
        if (Version > 4)
        {
            DeserializeEigenMatrix(archive, InputStream, state->m->JointDeltas);
            if (state->m->JointDeltas.cols()==0) 
            {
                state->m->JointDeltas = Eigen::Matrix<float, 3, -1>::Zero(3, m->rigGeometry->NumJoints());
            }
            if (Version > 5 && Version < 10){
                Eigen::VectorXf CustomPose;
                DeserializeEigenMatrix(archive, InputStream, CustomPose);
            }
        }
        Eigen::Matrix<float, 3, -1> vertices;
        DeserializeEigenMatrix(archive, InputStream, vertices);
        Eigen::Matrix<float, 3, -1> jointPositions;
        if (Version > 1)
        {
            DeserializeEigenMatrix(archive, InputStream, jointPositions);
            for (size_t i = 0; i < std::min<int>((int)state->m->JointBindMatrices.size(), (int)jointPositions.cols()); ++i)
            {
                state->m->JointBindMatrices[i].translation() = jointPositions.col(i);
            }
        }

        if (Version > 7 )
        {
            Eigen::Matrix<float, 3 ,-1> allLinear;
            DeserializeEigenMatrix(archive, InputStream, allLinear);
            for (size_t i = 0; i < std::min<int>((int)state->m->JointBindMatrices.size(), (int)allLinear.cols()); ++i)
            {
                state->m->JointBindMatrices[i].linear() = allLinear.block<3,3>(0, i * 3);
            }
        }

        if (Version > 2 && Version < 7)
        {
            Eigen::VectorXf translation;
            DeserializeEigenMatrix(archive, InputStream, translation);
            if (translation.size() >= 3)
            {
                const auto& guiControlNames = m->poseLogic->GuiControlNames();
                const std::array<std::string, 3> translationControlNames = { "pose_rigid_root.tx", "pose_rigid_root.ty", "pose_rigid_root.tz" };
                for (int i = 0; i < 3; ++i)
                {
                    auto it = std::find(guiControlNames.begin(), guiControlNames.end(), translationControlNames[i]);
                    if (it != guiControlNames.end())
                    {
                        state->m->GuiControls[std::distance(guiControlNames.begin(), it)] = translation[i];
                    }
                }
            }
        }

        if (Version > 4)
        {
            archive(state->m->VertexDeltaScale);
            archive(state->m->FloorOffsetApplied);
        }

        // We need to update the state to new model version
        if (state->m->ModelVersion != m->ModelVersion)
        {
            FitToTargetOptions options;
            auto previousPCA = state->m->GuiControls;
            SolveForTemplateMesh(*state, vertices, options);
            SetNeutralMesh(*state, vertices);
            SetNeutralJointsTranslations(*state, jointPositions);
            if(m->skinningModels.contains(state->m->ModelVersion))
            {
                PreviousSkinning = m->skinningModels[state->m->ModelVersion].calculateResult(previousPCA(m->globalIndices));
            }
            const auto& newMesurements = state->GetNamedConstraintMeasurements();
            for (auto& [k, v] : state->m->TargetMeasurements)
            {
                v = newMesurements[k];
            }
        }
        if (Version > 8)
        {
            archive(state->m->LockedControlIndices);
        }

        if (Version > 10)
        {
            archive(state->m->faceBlend);
            bool hasFaceState = false;
            archive(hasFaceState);
            if (hasFaceState && m->facePatchBlendModel)
            {
                state->m->faceState = m->facePatchBlendModel->CreateState();
                Eigen::VectorXf faceStateData;
                DeserializeEigenMatrix(archive, InputStream, faceStateData);
                state->m->faceState->DeserializeFromVector(faceStateData);
            }
            else if (m->facePatchBlendModel)
            {
                state->m->faceState = m->facePatchBlendModel->CreateState();
            }
        }
        else if (m->facePatchBlendModel)
        {
            state->m->faceState = m->facePatchBlendModel->CreateState();
        }

        if (Version > 11)
        {
            archive(state->m->ScaleFactor);
        }
    }

    EvaluateState(*state);
    state->m->CustomSkinning = PreviousSkinning;
    return state;
}

void BodyShapeEditor::DumpState(const State& state, trio::BoundedIOStream* OutputStream)
{
    MHCBinaryOutputArchive archive { OutputStream };

    int32_t Version = 12;
    archive(m->MagicNumber);
    archive(Version);
    archive(m->ModelVersion);
    // archive gui controls
    SerializeEigenMatrix(archive, OutputStream, state.m->GuiControls);

    // archive the target measurements
    archive(state.m->TargetMeasurements.size());
    for (const auto& [k, v] : state.m->TargetMeasurements)
    {
        archive(m->Constraints[k].GetName());
        archive(v);
    }
    // archive the vertex deltas
    SerializeEigenMatrix(archive, OutputStream, state.m->VertexDeltas);
    SerializeEigenMatrix(archive, OutputStream, state.m->JointDeltas);
    // archive the actual body vertices (in order to be able to reconstruct the body in a future release)
    SerializeEigenMatrix(archive, OutputStream, state.m->RigMeshes[0].Vertices());
    // archive the joint positions
    Eigen::Matrix<float, 3, -1> jointPositions(3, (int)state.m->JointBindMatrices.size());
    Eigen::Matrix<float, 3, -1> allLinear(3, 3 * (int)state.m->JointBindMatrices.size());
    for (size_t i = 0; i < state.m->JointBindMatrices.size(); ++i)
    {
        jointPositions.col(i) = state.m->JointBindMatrices[i].translation();
        allLinear.block<3,3>(0, i * 3) = state.m->JointBindMatrices[i].linear();
    }
    SerializeEigenMatrix(archive, OutputStream, jointPositions);
    SerializeEigenMatrix(archive, OutputStream, allLinear);
    archive(state.m->VertexDeltaScale);
    archive(state.m->FloorOffsetApplied);
    archive(state.m->LockedControlIndices);

    archive(state.m->faceBlend);
    bool hasFaceState = state.m->faceState.has_value();
    archive(hasFaceState);
    if (hasFaceState)
    {
        Eigen::VectorXf faceStateData = state.m->faceState->SerializeToVector();
        SerializeEigenMatrix(archive, OutputStream, faceStateData);
    }

    archive(state.m->ScaleFactor);
}

template <typename T>
std::pair<T, Eigen::RowVectorX<T>> EvaluateLength(const Eigen::Matrix<T, 3, -1>& vertices,
    const Eigen::SparseMatrix<T, Eigen::RowMajor>& evaluationMatrix,
    const std::vector<BarycentricCoordinates<T>>& lines)
{
    T length = 0;
    Eigen::RowVectorX<T> jacobian = Eigen::RowVectorX<T>::Zero(evaluationMatrix.cols());

    for (int j = 0; j < (int)lines.size() - 1; j++)
    {
        const BarycentricCoordinates<float>& b0 = lines[j];
        const BarycentricCoordinates<float>& b1 = lines[j + 1];
        const Eigen::Vector3<T> segment = b1.template Evaluate<3>(vertices) - b0.template Evaluate<3>(vertices);
        const T segmentLength = segment.norm();
        const T segmentWeight = segmentLength > T(1e-9f) ? T(1) / segmentLength : T(0);
        length += segmentLength;

        for (int d = 0; d < 3; d++)
        {
            T b0w = (T)b0.Weight(d);
            T b1w = (T)b1.Weight(d);
            jacobian += (-segmentWeight * segment[0] * b0w) * evaluationMatrix.row(3 * b0.Index(d) + 0);
            jacobian += (-segmentWeight * segment[1] * b0w) * evaluationMatrix.row(3 * b0.Index(d) + 1);
            jacobian += (-segmentWeight * segment[2] * b0w) * evaluationMatrix.row(3 * b0.Index(d) + 2);
            jacobian += (segmentWeight * segment[0] * b1w) * evaluationMatrix.row(3 * b1.Index(d) + 0);
            jacobian += (segmentWeight * segment[1] * b1w) * evaluationMatrix.row(3 * b1.Index(d) + 1);
            jacobian += (segmentWeight * segment[2] * b1w) * evaluationMatrix.row(3 * b1.Index(d) + 2);
        }
    }

    return { length, jacobian };
}

template <typename T>
std::pair<T, Eigen::RowVectorX<T>> EvaluateDistance(const Eigen::Matrix<T, 3, -1>& vertices,
    const Eigen::SparseMatrix<T, Eigen::RowMajor>& evaluationMatrix,
    int vID1,
    int vID2)
{
    Eigen::RowVectorX<T> jacobian = evaluationMatrix.row(3 * vID2 + 1) - evaluationMatrix.row(3 * vID1 + 1);
    return { vertices(1, vID2) - vertices(1, vID1), jacobian };
}

template <typename T>
std::pair<T, Eigen::RowVectorX<T>> EvaluateSemantic(const Eigen::VectorX<T>& rawControls, const Eigen::VectorX<T>& weights)
{
    Eigen::RowVectorX<T> jacobian = weights.transpose();
    return { rawControls.head(weights.size()).dot(weights), jacobian };
}

std::vector<int> GetUsedVertexIndices(int numVertices, const std::vector<BodyMeasurement>& measurements)
{
    std::vector<int> indices;
    indices.reserve(numVertices);

    std::vector<bool> used(numVertices, false);
    for (size_t i = 0; i < measurements.size(); i++)
    {
        for (const auto& b : measurements[i].GetBarycentricCoordinates())
        {
            used[b.Index(0)] = true;
            used[b.Index(1)] = true;
            used[b.Index(2)] = true;
        }
        for (size_t j = 0; j < measurements[i].GetVertexIDs().size(); ++j)
        {
            used[measurements[i].GetVertexIDs()[j]] = true;
        }
    }
    for (int vID = 0; vID < (int)used.size(); ++vID)
    {
        if (used[vID])
        {
            indices.push_back(vID);
        }
    }

    return indices;
}

void BodyShapeEditor::Solve(State& State, float priorWeight, const int /*iterations*/) const
{
    const int numVertices = m->rigGeometry->GetMesh(0).NumVertices();
    // list of vertices that's being controlled
    const std::vector<int> indices = GetUsedVertexIndices(numVertices, State.m->Constraints);

    Eigen::VectorXf symControls = m->symControls->GuiToSymmetricControls(State.m->GuiControls);
    const auto& symToGuiMat = m->symControls->SymmetricToGuiControlsMatrix();
    const auto& guiToRawMat = m->guiToRawMappingMatrix;
    Eigen::SparseMatrix<float, Eigen::RowMajor> symToRawMat = guiToRawMat * symToGuiMat;
    const Eigen::SparseMatrix<float, Eigen::RowMajor>& symEvalMat = m->symmetricIdentityVertexEvaluationMatrix;
    Eigen::Matrix<float, 3, -1> currVertices = m->rigGeometry->GetMesh(0).Vertices();

    Eigen::MatrixXf AtA(symControls.size(), symControls.size());
    Eigen::VectorXf Atb(symControls.size());

    const int numIterationsSteps = 2;
    std::set<std::string> involvedConstraintNames = {};
    for (const auto& [constraintNames, affectedRegions] : m->solveSteps)
    {
        involvedConstraintNames.insert(constraintNames.begin(), constraintNames.end());
        std::vector<bool> usedSymmetricControls(symControls.size(), false);
        int affected = 0;
        for (const std::string& regionName : affectedRegions)
        {
            bool found = false;
            auto it = m->shapePcaControls.find(regionName);
            if (it != m->shapePcaControls.end())
            {
                found = true;
                for (int rawControl : it->second)
                {
                    int guiControl = m->rawToGuiControls[rawControl];
                    for (Eigen::SparseMatrix<float, Eigen::RowMajor>::InnerIterator itMat(symToGuiMat, guiControl); itMat; ++itMat)
                    {
                        usedSymmetricControls[itMat.col()] = true;
                        affected++;
                    }
                }
            }
            it = m->skeletonPcaControls.find(regionName);
            if (it != m->skeletonPcaControls.end())
            {
                found = true;
                for (int rawControl : it->second)
                {
                    int guiControl = m->rawToGuiControls[rawControl];
                    for (Eigen::SparseMatrix<float, Eigen::RowMajor>::InnerIterator itMat(symToGuiMat, guiControl); itMat; ++itMat)
                    {
                        usedSymmetricControls[itMat.col()] = true;
                        affected++;
                    }
                }
            }
            if (!found)
            {
                for (int guiControl = 0; guiControl < symToGuiMat.outerSize(); ++guiControl)
                {
                    for (Eigen::SparseMatrix<float, Eigen::RowMajor>::InnerIterator itMat(symToGuiMat, guiControl); itMat; ++itMat)
                    {
                        usedSymmetricControls[itMat.col()] = true;
                        affected++;
                    }
                }
            }
        }

        for (int iter = 0; iter < numIterationsSteps; ++iter)
        {
            Eigen::VectorXf guiControls = symToGuiMat * symControls;
            Eigen::VectorXf rawControls = guiToRawMat * guiControls;

            AtA.setZero();
            Atb.setZero();

            // prior cost
            if (priorWeight > 0)
            {
                if (State.m->GuiControlsPrior.size() != guiControls.size())
                {
                    State.m->GuiControlsPrior = Eigen::VectorXf::Zero(guiControls.size());
                }
                Eigen::SparseMatrix<float, Eigen::RowMajor> gwmFullMat = m->gwm * symToGuiMat;
                AtA += priorWeight * (gwmFullMat.transpose() * gwmFullMat);
                Atb += priorWeight * (gwmFullMat.transpose() * m->gwm * (State.m->GuiControlsPrior - symToGuiMat * symControls));
            }

            for (int vID : indices)
            {
                currVertices(0, vID) = m->rigGeometry->GetMesh(0).Vertices()(0, vID) + symEvalMat.row(3 * vID + 0) * symControls;
                currVertices(1, vID) = m->rigGeometry->GetMesh(0).Vertices()(1, vID) + symEvalMat.row(3 * vID + 1) * symControls;
                currVertices(2, vID) = m->rigGeometry->GetMesh(0).Vertices()(2, vID) + symEvalMat.row(3 * vID + 2) * symControls;
            }

            for (const auto& keyValuePair : State.m->TargetMeasurements)
            {
                int ConstraintIndex = keyValuePair.first;
                float ConstraintWeight = keyValuePair.second;
                if (involvedConstraintNames.count(State.m->Constraints[ConstraintIndex].GetName()) > 0)
                {
                    if (State.m->Constraints[ConstraintIndex].GetType() == BodyMeasurement::Axis)
                    {
                        // axis costs
                        auto [dist, jacobian] = EvaluateDistance<float>(currVertices,
                            symEvalMat,
                            State.m->Constraints[ConstraintIndex].GetVertexIDs()[0],
                            State.m->Constraints[ConstraintIndex].GetVertexIDs()[1]);
                        AtA.template triangularView<Eigen::Lower>() += jacobian.transpose() * jacobian;
                        Atb += jacobian.transpose() * (ConstraintWeight - dist);
                    }
                    else if (State.m->Constraints[ConstraintIndex].GetType() == BodyMeasurement::Semantic)
                    {
                        // semantic costs
                        const int numLocalControls = static_cast<int>(m->rawLocalIndices.size());
                        auto [value, jacobian] = EvaluateSemantic<float>(rawControls, State.m->Constraints[ConstraintIndex].GetWeights());
                        Eigen::RowVectorXf symJacobian = jacobian * symToRawMat.topRows(numLocalControls);
                        float diff = ConstraintWeight - value;
                        AtA.template triangularView<Eigen::Lower>() += State.m->SemanticWeight * (symJacobian.transpose() * symJacobian);
                        Atb += State.m->SemanticWeight * (symJacobian.transpose() * diff);
                    }
                    else
                    {
                        // length costs
                        auto [value, jacobian] = EvaluateLength(currVertices, symEvalMat, State.m->Constraints[ConstraintIndex].GetBarycentricCoordinates());
                        float diff = ConstraintWeight - value;
                        AtA.template triangularView<Eigen::Lower>() += (jacobian.transpose() * jacobian);
                        Atb += (jacobian.transpose() * diff);
                    }
                }
            }

            for (int i = 0; i < (int)usedSymmetricControls.size(); ++i)
            {
                if (!usedSymmetricControls[i])
                {
                    AtA.col(i).setZero();
                    AtA.row(i).setZero();
                    Atb(i) = 0;
                }
            }

            // regularization
            for (int i = 0; i < AtA.cols(); ++i)
            {
                AtA(i, i) += 1e-2f;
            }

            // solve
            const Eigen::VectorXf dx = AtA.template selfadjointView<Eigen::Lower>().llt().solve(Atb);
            symControls += dx;
        }
    }

    State.m->GuiControls = symToGuiMat * symControls;
    State.m->RawControls = m->poseLogic->EvaluateRawControls(DiffData<float>(State.m->GuiControls)).Value();
    const auto& rawControls = State.m->RawControls;
    const float rawMean = rawControls.mean();
    const float rawStdDev = std::sqrt((rawControls.array() - rawMean).square().sum() / rawControls.size());
    for (int i = 0; i < State.m->RawControls.size(); ++i)
    {
        const auto& rawControlName = m->poseLogic->RawControlNames()[i];
        if (rawControlName.starts_with("local_groin") || rawControlName.starts_with("local_pelvis_0"))
        {
            auto& groinControl = State.m->RawControls[i];
            if (groinControl < rawMean - 2 * rawStdDev)
            {
                groinControl = rawMean - 2 * rawStdDev;
            }
            else if (groinControl > rawMean + 2 * rawStdDev)
            {
                groinControl = rawMean + 2 * rawStdDev;
            }
        }
    }
    UpdateGuiFromRawControls(State);
    EvaluateState(State);
}

void BodyShapeEditor::StateToDna(const State& State, dna::Writer* InOutDnaWriter, bool combinedBodyAndFace) const
{
    std::vector<SparseMatrix<float>> vertexInfluenceWeights;
    GetVertexInfluenceWeights(State, vertexInfluenceWeights);
    if (vertexInfluenceWeights.size() > 0)
    {
        // update the skinning weights in the DNA
        for (int lod = 0; lod < NumLODs(); ++lod)
        {
            InOutDnaWriter->clearSkinWeights((uint16_t)lod);
            int numVertices = static_cast<int>(vertexInfluenceWeights[size_t(lod)].rows());
            if (combinedBodyAndFace)
            {
                // write skin weights for the combined face and body
                for (int vID = numVertices - 1; vID >= 0; --vID)
                {
                    std::vector<float> weights;
                    std::vector<uint16_t> indices;
                    for (typename SparseMatrix<float>::InnerIterator it(vertexInfluenceWeights[size_t(lod)], vID); it; ++it)
                    {
                        if (it.value() != float(0))
                        {
                            weights.push_back(it.value());
                            indices.emplace_back((uint16_t)it.col());
                        }
                    }

                    InOutDnaWriter->setSkinWeightsValues(lod, vID, weights.data(), (uint16_t)weights.size());
                    InOutDnaWriter->setSkinWeightsJointIndices(lod, vID, indices.data(), (uint16_t)indices.size());
                }
            }
            else
            {
                // map weights from combined to headless body
                for (int vID = numVertices - 1; vID >= 0; --vID)
                {
                    if (m->combinedToBodyMapping[lod].find(vID) != m->combinedToBodyMapping[lod].end())
                    {
                        int bodyVID = m->combinedToBodyMapping[lod][vID];
                        std::vector<float> weights;
                        std::vector<uint16_t> indices;

                        for (typename SparseMatrix<float>::InnerIterator it(vertexInfluenceWeights[size_t(lod)], vID); it; ++it)
                        {
                            if (it.value() != float(0))
                            {
                                weights.push_back(it.value());
                                indices.emplace_back((uint16_t)it.col());
                            }
                        }

                        InOutDnaWriter->setSkinWeightsValues(lod, bodyVID, weights.data(), (uint16_t)weights.size());
                        InOutDnaWriter->setSkinWeightsJointIndices(lod, bodyVID, indices.data(), (uint16_t)indices.size());
                    }
                }
            }
        }
    }


    for (int lod = 0; lod < NumLODs(); ++lod)
    {
        const uint16_t meshIndex = static_cast<uint16_t>(lod);
        if (combinedBodyAndFace)
        {
            const Eigen::Matrix3Xf& bodyVertices = State.GetMesh(lod).Vertices();
            const Eigen::Matrix3Xf& bodyNormals = State.GetMesh(lod).VertexNormals();
            InOutDnaWriter->setVertexPositions(meshIndex, (const dna::Position*)bodyVertices.data(), uint32_t(bodyVertices.cols()));
            InOutDnaWriter->setVertexNormals(meshIndex, (const dna::Position*)bodyNormals.data(), uint32_t(bodyNormals.cols()));
        }
        else
        {
            const std::vector<int>& bodyToCombinedMapping = GetBodyToCombinedMapping(static_cast<int>(lod));
            const Eigen::Matrix3Xf bodyVertices = State.GetMesh(lod).Vertices()(Eigen::all, bodyToCombinedMapping);
            const Eigen::Matrix3Xf bodyNormals = State.GetMesh(lod).VertexNormals()(Eigen::all, bodyToCombinedMapping);
            InOutDnaWriter->setVertexPositions(meshIndex, (const dna::Position*)bodyVertices.data(), uint32_t(bodyVertices.cols()));
            InOutDnaWriter->setVertexNormals(meshIndex, (const dna::Position*)bodyNormals.data(), uint32_t(bodyNormals.cols()));
        }
    }

    // Set neutral joints
    constexpr float rad2deg = float(180.0 / CARBON_PI);

    uint16_t numJoints = m->rigGeometry->NumJoints();

    Eigen::Matrix<float, 3, -1> jointTranslations(3, numJoints);
    Eigen::Matrix<float, 3, -1> jointRotations(3, numJoints);

    const auto& jointHierarchy = m->rigGeometry->GetJointParentIndices();

    const auto getJointParent = [&jointHierarchy](std::uint16_t jointIndex)
    {
        return jointHierarchy[jointIndex];
    };

    const std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& jointMatrices = State.GetJointBindMatrices();

    for (std::uint16_t jointIndex = 0; jointIndex < numJoints; jointIndex++)
    {
        Eigen::Transform<float, 3, Eigen::Affine> localTransform;
        const int parentJointIndex = getJointParent(jointIndex);
        if (parentJointIndex >= 0)
        {
            auto parentTransform = jointMatrices[parentJointIndex];
            localTransform = parentTransform.inverse() * jointMatrices[jointIndex];
        }
        else
        {
            localTransform = jointMatrices[jointIndex];
        }

        jointTranslations.col(jointIndex) = localTransform.translation();
        jointRotations.col(jointIndex) = rad2deg * RotationMatrixToEulerXYZ<float>(localTransform.linear());
    }

    InOutDnaWriter->setNeutralJointTranslations((dna::Vector3*)jointTranslations.data(), numJoints);
    InOutDnaWriter->setNeutralJointRotations((dna::Vector3*)jointRotations.data(), numJoints);

    if (m->rbfPCA.mods.size() > 0)
    {
        auto rbfMatrix = m->rbfPCA.calculateResult(State.m->GuiControls(m->globalIndices));
        for (std::uint16_t jg = 0; jg < m->jointGroupInputIndices.size(); ++jg)
        {
            assert(jg < m->jointGroupOutputIndices.size());
            assert(jg < m->jointGroupLODs.size());
            const auto& inputIndices = m->jointGroupInputIndices[jg];
            const auto& outputIndices = m->jointGroupOutputIndices[jg];
            const auto& lods = m->jointGroupLODs[jg];
            std::vector<float> values;
            values.reserve(inputIndices.size() * outputIndices.size());
            for (const auto oi : outputIndices)
            {
                float multiplier = 1.0f;
                if (oi % 9 > 2 && oi % 9 < 6){
                    multiplier = rad2deg;
                }
                for (const auto ii : inputIndices)
                {
                    values.push_back(rbfMatrix.coeff(oi, ii - m->rbfControlOffset) * multiplier);
                }
            }
            InOutDnaWriter->setJointGroupValues(jg, values.data(), static_cast<std::uint32_t>(values.size()));
            InOutDnaWriter->setJointGroupInputIndices(jg, inputIndices.data(), static_cast<std::uint16_t>(inputIndices.size()));
            InOutDnaWriter->setJointGroupOutputIndices(jg, outputIndices.data(), static_cast<std::uint16_t>(outputIndices.size()));
            InOutDnaWriter->setJointGroupLODs(jg, lods.data(), static_cast<std::uint16_t>(lods.size()));
        }
    }
}

int BodyShapeEditor::NumJoints() const
{
    return m->rigGeometry->NumJoints();
}

void BodyShapeEditor::GetNeutralJointTransform(const State& State,
    std::uint16_t JointIndex,
    Eigen::Vector3f& OutJointTranslation,
    Eigen::Vector3f& OutJointRotation) const
{
	GetNeutralJointTransform(State.GetJointBindMatrices(), JointIndex, OutJointTranslation, OutJointRotation);
}

void BodyShapeEditor::GetNeutralJointTransform(const std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& BindPoseMatrices, std::uint16_t JointIndex, Eigen::Vector3f& OutJointTranslation, Eigen::Vector3f& OutJointRotation) const
{
	if (JointIndex >= m->rigGeometry->NumJoints())
	{
		CARBON_CRITICAL("JointIndex out of range");
	}

	if (BindPoseMatrices.size() < m->rigGeometry->NumJoints())
	{
		CARBON_CRITICAL("Invalid number of BindPoseMatrices");
	}
	
	const auto& jointHierarchy = m->rigGeometry->GetJointParentIndices();

	Eigen::Transform<float, 3, Eigen::Affine> localTransform;
	const int parentJointIndex = jointHierarchy[JointIndex];
	if (parentJointIndex >= 0)
	{
		auto parentTransform = BindPoseMatrices[parentJointIndex];
		localTransform = parentTransform.inverse() * BindPoseMatrices[JointIndex];
	}
	else
	{
		localTransform = BindPoseMatrices[JointIndex];
	}

	OutJointTranslation = localTransform.translation();
	constexpr float rad2deg = float(180.0 / CARBON_PI);
	OutJointRotation =  rad2deg * RotationMatrixToEulerXYZ<float>(localTransform.linear());
}

Eigen::Matrix<float, 3, -1> ScatterCol(const Eigen::Matrix<float, 3, -1>& input, const std::vector<int>& ids, int numCols)
{
    Eigen::Matrix<float, 3, -1> target = Eigen::Matrix<float, 3, -1>::Zero(3, numCols);
    for (int i = 0; i < (int)ids.size(); ++i)
    {
        target.col(ids[i]) = input.col(i);
    }
    return target;
}


void BodyShapeEditor::SetCustomGeometryToState(State& State, std::shared_ptr<const BodyGeometry<float>> Geometry, bool Fit)
{
    if (!Geometry)
    {
        return;
    }

    if (Fit)
    {
        FitToTargetOptions fitToTargetOptions;

        const int numVertices = Geometry->GetMesh(0).NumVertices();
        std::vector<int> mapping(numVertices);
        std::iota(mapping.begin(), mapping.end(), 0);
        Eigen::Matrix3Xf InJoints = Eigen::Matrix3Xf::Zero(3, Geometry->NumJoints());
        for (int i = 0; i < Geometry->NumJoints(); ++i)
        {
            InJoints.col(i) = Geometry->GetBindMatrices()[i].translation();
        }
        SolveForTemplateMesh(State, Geometry->GetMesh(0).Vertices(),fitToTargetOptions);
        SetNeutralJointsTranslations(State, InJoints);
    }
    else
    {
        State.m->RigMeshes.resize(Geometry->GetNumLODs());
        for (int lod = 0; lod < Geometry->GetNumLODs(); ++lod)
        {
            State.m->RigMeshes[lod].SetTriangles(m->meshTriangles[lod]);
            State.m->RigMeshes[lod].SetVertices(Geometry->GetMesh(lod).Vertices());
            State.m->RigMeshes[lod].CalculateVertexNormals(false, VertexNormalComputationType::AreaWeighted, /*stableNormalize=*/true, m->threadPool.get());
        }
        State.m->JointBindMatrices = Geometry->GetBindMatrices();
    }
}

const std::vector<std::string>& BodyShapeEditor::GetRegionNames() const
{
    return m->regionNames;
}

bool BodyShapeEditor::Blend(State& state, int RegionIndex, const std::vector<std::pair<float, const State*>>& States, BodyAttribute Type)
{
    const int numRegions = (int)m->regionNames.size();
    Eigen::VectorXf rawControls = state.m->RawControls;
    Eigen::Matrix3Xf VertexDeltas = state.m->VertexDeltas;
    Eigen::Matrix3Xf JointDeltas = state.m->JointDeltas;
    if (VertexDeltas.size() == 0)
    {
        VertexDeltas = Eigen::Matrix3Xf::Zero(3, m->rigGeometry->GetMesh(0).NumVertices());
    }
    if (JointDeltas.size() == 0)
    {
        JointDeltas = Eigen::Matrix3Xf::Zero(3, m->rigGeometry->NumJoints());
    }

    auto BlendRegion = [&](int idx)
    {
        if ((idx < 0) || (idx >= (int)m->regionNames.size()))
        {
            return;
        }
        for (const auto& [alpha, otherState] : States)
        {
            if ((Type == BodyAttribute::Skeleton) || (Type == BodyAttribute::Both))
            {
                auto it = m->skeletonPcaControls.find("joint_" + m->regionNames[idx]);
                if (it != m->skeletonPcaControls.end())
                {
                    rawControls(it->second) += alpha * (otherState->m->RawControls(it->second) - rawControls(it->second));
                }
                if ((otherState->m->JointDeltas.size() > 0) || (state.m->JointDeltas.size() > 0))
                {
                    for (int ji : m->regionToJoints[m->regionNames[idx]])
                    {
                        if ((ji < otherState->m->JointDeltas.cols()) && (ji < state.m->JointDeltas.cols()))
                        {
                            JointDeltas.col(ji) += alpha * (otherState->m->VertexDeltaScale * otherState->m->JointDeltas.col(ji)) - state.m->JointDeltas.col(ji);
                        }
                        else if (ji < otherState->m->JointDeltas.cols())
                        {
                            JointDeltas.col(ji) += alpha * (otherState->m->VertexDeltaScale * otherState->m->JointDeltas.col(ji));
                        }
                        else
                        {
                            JointDeltas.col(ji) -= alpha * state.m->JointDeltas.col(ji);
                        }
                    }
                }
            }
            if ((Type == BodyAttribute::Shape) || (Type == BodyAttribute::Both))
            {
                auto it = m->shapePcaControls.find(m->regionNames[idx]);
                if (it != m->shapePcaControls.end())
                {
                    rawControls(it->second) += alpha * (otherState->m->RawControls(it->second) - rawControls(it->second));
                }

                if ((otherState->m->VertexDeltas.size() > 0) || (state.m->VertexDeltas.size() > 0))
                {
                    auto it2 = m->partWeights.find(m->regionNames[idx]);
                    if (it2 != m->partWeights.end())
                    {
                        for (const auto& [vID, weight] : it2->second.NonzeroVerticesAndWeights())
                        {
                            if ((vID < otherState->m->VertexDeltas.cols()) && (vID < state.m->VertexDeltas.cols()))
                            {
                                VertexDeltas.col(vID) += weight * alpha * ((otherState->m->VertexDeltaScale * otherState->m->VertexDeltas.col(vID)) - state.m->VertexDeltas.col(vID));
                            }
                            else if (vID < otherState->m->VertexDeltas.cols())
                            {
                                VertexDeltas.col(vID) += (weight * alpha * otherState->m->VertexDeltaScale) * (otherState->m->VertexDeltas.col(vID));
                            }
                            else
                            {
                                VertexDeltas.col(vID) -= weight * alpha * (state.m->VertexDeltas.col(vID));
                            }
                        }
                    }
                }
            }
        }
    };

    if ((RegionIndex < 0) || (RegionIndex >= numRegions))
    {
        for (int idx = 0; idx < numRegions; ++idx)
        {
            BlendRegion(idx);
        }
    }
    else
    {
        BlendRegion(RegionIndex);
        if (state.m->UseSymmetry)
        {
            auto it = m->symmetricPartMapping.find(m->regionNames[RegionIndex]);
            if (it != m->symmetricPartMapping.end())
            {
                const int SymmetricRegionIndex = GetItemIndex(m->regionNames, it->second);
                if ((SymmetricRegionIndex != RegionIndex) && (SymmetricRegionIndex >= 0))
                {
                    BlendRegion(SymmetricRegionIndex);
                }
            }
        }
    }

    state.m->RawControls = rawControls;
    if (VertexDeltas.squaredNorm() > 0)
    {
        state.m->VertexDeltas = VertexDeltas;
    }
    else
    {
        state.m->VertexDeltas.resize(3, 0);
    }

    UpdateGuiFromRawControls(state);
    EvaluateState(state);
    state.m->GuiControlsPrior = state.m->GuiControls;
    state.m->TargetMeasurements.clear();

    return true;
}

bool BodyShapeEditor::GetMeasurements(Eigen::Ref<const Eigen::Matrix<float, 3, -1>> combinedBodyAndFaceVertices, Eigen::VectorXf& measurements,
    std::vector<std::string>& measurementNames) const
{
    if ((int)combinedBodyAndFaceVertices.cols() != m->rigGeometry->GetMesh(0).NumVertices())
    {
        CARBON_CRITICAL("vertices have incorrect size for combined body and face: {}, but expected {}",
            combinedBodyAndFaceVertices.cols(),
            m->rigGeometry->GetMesh(0).NumVertices());
    }

    std::vector<BodyMeasurement> Constraints;
    measurementNames.clear();
    for (int i = 0; i < (int)m->Constraints.size(); ++i)
    {
        if (m->Constraints[i].GetType() != BodyMeasurement::type_t::Semantic)
        {
            Constraints.push_back(m->Constraints[i]);
            measurementNames.push_back(m->Constraints[i].GetName());
        }
    }
    Eigen::Matrix<float, 3, -1> vertexNormals;
    m->triTopology->CalculateVertexNormals(combinedBodyAndFaceVertices,
        vertexNormals,
        VertexNormalComputationType::AreaWeighted,
        /*stableNormalize*/ true,
        m->threadPool.get());
    BodyMeasurement::UpdateBodyMeasurementPoints(Constraints, combinedBodyAndFaceVertices, vertexNormals, *m->heTopology, m->threadPool.get());
    measurements = BodyMeasurement::GetBodyMeasurements(Constraints, combinedBodyAndFaceVertices, Eigen::VectorXf());

    return true;
}

bool BodyShapeEditor::GetMeasurements(Eigen::Ref<const Eigen::Matrix<float, 3, -1>> faceVertices,
    Eigen::Ref<const Eigen::Matrix<float, 3, -1>> bodyVertices,
    Eigen::VectorXf& measurements,
    std::vector<std::string>& measurementNames) const
{
    if (m->bodyToCombinedMapping.empty())
    {
        CARBON_CRITICAL("body to combined mapping is missing");
    }
    if ((int)bodyVertices.cols() != (int)m->bodyToCombinedMapping.front().size())
    {
        CARBON_CRITICAL("incorrect body vertices size: {}, but expected {}", bodyVertices.cols(), m->bodyToCombinedMapping.front().size());
    }
    Eigen::Matrix<float, 3, -1> combinedBodyAndFaceVertices = m->rigGeometry->GetMesh(0).Vertices();
    if (faceVertices.cols() > combinedBodyAndFaceVertices.cols())
    {
        CARBON_CRITICAL("invalid number of face vertices: {}", faceVertices.cols());
    }
    combinedBodyAndFaceVertices.leftCols(faceVertices.cols()) = faceVertices;
    combinedBodyAndFaceVertices(Eigen::all, m->bodyToCombinedMapping.front()) = bodyVertices;
    return GetMeasurements(combinedBodyAndFaceVertices, measurements, measurementNames);
}

SnapConfig<float> BodyShapeEditor::Private::CalcNeckSeamSkinningWeightsSnapConfig(int lod) const
{
    SnapConfig<float> curSnapConfig;
    curSnapConfig.sourceVertexIndices = neckSeamIndices[0];

    const Eigen::Matrix<float, 3, -1>& curLodMeshVertices = combinedBodyArchetypeRigGeometry->GetMesh(lod).Vertices();
    const Eigen::Matrix<float, 3, -1>& lod0MeshVertices = combinedBodyArchetypeRigGeometry->GetMesh(0).Vertices();

    // find closest vertex in lod N for each sourceVertexIndex, and ensure the distance is close to zero
    for (size_t sInd = 0; sInd < curSnapConfig.sourceVertexIndices.size(); ++sInd)
    {
        Eigen::Matrix<float, 3, 1> curSourceVert = lod0MeshVertices.col(curSnapConfig.sourceVertexIndices[sInd]);
        float closestDist2 = std::numeric_limits<float>::max();
        int closestVInd = 0;
        for (int tInd = 0; tInd < curLodMeshVertices.cols(); ++tInd)
        {
            float curDist2 = (curSourceVert - curLodMeshVertices.col(tInd)).squaredNorm();
            if (curDist2 < closestDist2)
            {
                closestDist2 = curDist2;
                closestVInd = tInd;
            }
        }

        curSnapConfig.targetVertexIndices.emplace_back(closestVInd);
    }

    return curSnapConfig;
}

void BodyShapeEditor::GetVertexInfluenceWeights(const State& state, std::vector<SparseMatrix<float>>& vertexInfluenceWeights) const
{
    if (m->skinWeightsPCA.mean.size() > 0u)
    {
        vertexInfluenceWeights.resize(size_t(NumLODs()));
        vertexInfluenceWeights.resize(NumLODs());
        if (state.m->CustomSkinning.size() > 0)
        {
            vertexInfluenceWeights[0] = state.m->CustomSkinning; 
        }
        else 
        {
            vertexInfluenceWeights[0] =  m->skinWeightsPCA.calculateResult(state.m->GuiControls(m->globalIndices));
        }
        skinningweightutils::SortPruneAndRenormalizeSkinningWeights(vertexInfluenceWeights[0], GetMaxSkinWeights()[0]);

        // now propagate the skinning weights to higher lods
        std::map<std::string, std::vector<BarycentricCoordinates<float>>> lod0MeshClosestPointBarycentricCoordinates;
        if (m->combinedLodGenerationData)
        {
            m->combinedLodGenerationData->GetDriverMeshClosestPointBarycentricCoordinates(lod0MeshClosestPointBarycentricCoordinates);
        }

        for (int lod = 1; lod < NumLODs(); ++lod)
        {
            std::vector<BarycentricCoordinates<float>> curLodBarycentricCoordinates = lod0MeshClosestPointBarycentricCoordinates.at(
                m->combinedLodGenerationData->HigherLodMeshNames()[lod - 1]);
            skinningweightutils::PropagateSkinningWeightsToHigherLOD<float>(curLodBarycentricCoordinates,
                m->combinedBodyArchetypeRigGeometry->GetMesh(0).Vertices(),
                vertexInfluenceWeights[0],
                m->jointSkinningWeightLodPropagationMap[lod - 1],
                m->skinningWeightSnapConfigs[size_t(lod - 1)],
                *m->combinedBodyArchetypeRigGeometry,
                GetMaxSkinWeights()[size_t(lod)],
                vertexInfluenceWeights[size_t(lod)]);
        }
    }
}

int BodyShapeEditor::GetJointIndex(const std::string& JointName) const
{
    return m->combinedBodyArchetypeRigGeometry->GetJointIndex(JointName);
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)

