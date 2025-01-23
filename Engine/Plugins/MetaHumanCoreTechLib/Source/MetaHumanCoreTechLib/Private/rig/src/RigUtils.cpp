// Copyright Epic Games, Inc. All Rights Reserved.

#include <rig/RigUtils.h>
#include <nls/geometry/EulerAngles.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::rigutils)

// hardcoded joint names where skin weights vary between rigs
const std::vector<std::string> jointsWithVarSkinLeft = {
    "FACIAL_L_EyelidUpperA1", "FACIAL_L_EyelidUpperA2", "FACIAL_L_EyelidUpperA3",
    "FACIAL_L_EyelidUpperB1", "FACIAL_L_EyelidUpperB2", "FACIAL_L_EyelidUpperB3",
    "FACIAL_L_EyelidLowerA1", "FACIAL_L_EyelidLowerA2", "FACIAL_L_EyelidLowerA3",
    "FACIAL_L_EyelidLowerB1", "FACIAL_L_EyelidLowerB2", "FACIAL_L_EyelidLowerB3",
    "FACIAL_L_EyelidUpperFurrow1", "FACIAL_L_EyelidUpperFurrow2", "FACIAL_L_EyelidUpperFurrow3"
};

const std::vector<std::string> jointsWithVarSkinRight = {
    "FACIAL_R_EyelidUpperA1", "FACIAL_R_EyelidUpperA2", "FACIAL_R_EyelidUpperA3",
    "FACIAL_R_EyelidUpperB1", "FACIAL_R_EyelidUpperB2", "FACIAL_R_EyelidUpperB3",
    "FACIAL_R_EyelidLowerA1", "FACIAL_R_EyelidLowerA2", "FACIAL_R_EyelidLowerA3",
    "FACIAL_R_EyelidLowerB1", "FACIAL_R_EyelidLowerB2", "FACIAL_R_EyelidLowerB3",
    "FACIAL_R_EyelidUpperFurrow1", "FACIAL_R_EyelidUpperFurrow2", "FACIAL_R_EyelidUpperFurrow3"
};

template <class T>
std::map<std::string, int> JointNameToIndexMap(const RigGeometry<T>& rigGeometry)
{
    std::map<std::string, int> jointNameToIndex;

    const JointRig2<T>& jointRig = rigGeometry.GetJointRig();

    for (const std::string& jointName : jointRig.GetJointNames())
    {
        jointNameToIndex[jointName] = jointRig.GetJointIndex(jointName);
    }

    return jointNameToIndex;
}

template std::map<std::string, int> JointNameToIndexMap(const RigGeometry<float>& rigGeometry);
template std::map<std::string, int> JointNameToIndexMap(const RigGeometry<double>& rigGeometry);

template <class T>
std::vector<Affine<T, 3, 3>> JointWorldTransforms(const RigGeometry<T>& rigGeometry)
{
    const std::uint16_t numJoints = std::uint16_t(rigGeometry.GetJointRig().NumJoints());

    std::vector<Affine<T, 3, 3>> jointsTransformMatrices(numJoints);
    for (std::uint16_t jointIndex = 0; jointIndex < numJoints; jointIndex++)
    {
        Affine<T, 3, 3> jointWorldTransform(rigGeometry.GetBindMatrix(jointIndex));
        jointsTransformMatrices[jointIndex] = jointWorldTransform;
    }

    return jointsTransformMatrices;
}

template std::vector<Affine<float, 3, 3>> JointWorldTransforms(const RigGeometry<float>& rigGeometry);
template std::vector<Affine<double, 3, 3>> JointWorldTransforms(const RigGeometry<double>& rigGeometry);


template <class T>
std::pair<Eigen::Matrix<T, 3, -1>, Eigen::Matrix<T, 3, -1>> CalculateLocalJointRotationAndTranslation(const RigGeometry<T>& rigGeometry,
                                                                                                      const std::vector<Affine<T, 3, 3>>& worldTransforms)
{
    const JointRig2<T>& jointRig = rigGeometry.GetJointRig();
    const std::uint16_t numJoints = std::uint16_t(jointRig.NumJoints());

    Eigen::Matrix<T, 3, -1> jointTranslations(3, numJoints);
    Eigen::Matrix<T, 3, -1> jointRotations(3, numJoints);
    for (std::uint16_t jointIndex = 0; jointIndex < numJoints; jointIndex++)
    {
        Affine<T, 3, 3> localTransform;
        const int parentJointIndex = jointRig.GetParentIndex(jointIndex);
        if (parentJointIndex >= 0)
        {
            Affine<T, 3, 3> parentTransform = worldTransforms[parentJointIndex];
            localTransform = parentTransform.Inverse() * worldTransforms[jointIndex];
        }
        else
        {
            localTransform = worldTransforms[jointIndex];
        }

        jointTranslations.col(jointIndex) = localTransform.Translation();

        constexpr T rad2deg = T(180.0 / CARBON_PI);
        jointRotations.col(jointIndex) = rad2deg * RotationMatrixToEulerXYZ<T>(localTransform.Linear());
    }

    return std::pair<Eigen::Matrix<T, 3, -1>, Eigen::Matrix<T, 3, -1>>(jointRotations, jointTranslations);
}

template std::pair<Eigen::Matrix<float, 3, -1>, Eigen::Matrix<float, 3, -1>> CalculateLocalJointRotationAndTranslation(
    const RigGeometry<float>& rigGeometry,
    const std::vector<Affine<float, 3, 3>>& worldTransforms);
template std::pair<Eigen::Matrix<double, 3, -1>, Eigen::Matrix<double, 3, -1>> CalculateLocalJointRotationAndTranslation(
    const RigGeometry<double>& rigGeometry,
    const std::vector<Affine<double, 3, 3>>& worldTransforms);

template <class T>
std::vector<Affine<T, 3, 3>> WorldToLocalJointDeltas(const RigGeometry<T>& rigGeometry, const std::vector<Affine<T, 3, 3>>& worldJointDeltas)
{
    const int numJoints = (int)worldJointDeltas.size();
    if (numJoints != rigGeometry.GetJointRig().NumJoints())
    {
        CARBON_CRITICAL("Input joint delta number {} but rig contains {}", numJoints, rigGeometry.GetJointRig().NumJoints());
    }

    const JointRig2<T>& jointRig = rigGeometry.GetJointRig();
    const int jointHiearchyLevels = (int)jointRig.GetJointsPerHierarchyLevel().size();
    std::vector<Affine<T, 3, 3>> worldJointAbsolute(numJoints);
    std::vector<Affine<T, 3, 3>> localJointDeltas(numJoints);

    for (int jointIndex = 0; jointIndex < numJoints; ++jointIndex)
    {
        worldJointAbsolute[jointIndex] = Affine<T, 3, 3>(rigGeometry.GetBindMatrix(jointIndex)) * worldJointDeltas[jointIndex];
    }

    for (int h = 0; h < jointHiearchyLevels; ++h)
    {
        auto jointIndicesForLevel = jointRig.GetJointsPerHierarchyLevel()[h];
        for (int j = 0; j < (int)jointIndicesForLevel.size(); j++)
        {
            auto jointIndex = jointIndicesForLevel[j];
            const int parentJointIndex = jointRig.GetParentIndex(jointIndex);
            if (parentJointIndex >= 0)
            {
                const auto parentTransform = worldJointAbsolute[parentJointIndex];
                localJointDeltas[jointIndex] = parentTransform.Inverse() * worldJointAbsolute[jointIndex];
            }
            else
            {
                localJointDeltas[jointIndex] = worldJointAbsolute[jointIndex];
            }

            const auto restAffine = Affine<T, 3, 3>(rigGeometry.GetRestMatrix(jointIndex));
            localJointDeltas[jointIndex].SetLinear(restAffine.Linear().transpose() * localJointDeltas[jointIndex].Linear());
            localJointDeltas[jointIndex].SetTranslation(localJointDeltas[jointIndex].Translation() - restAffine.Translation());
        }
    }

    return localJointDeltas;
}

template std::vector<Affine<float, 3, 3>> WorldToLocalJointDeltas(const RigGeometry<float>& rigGeometry,
                                                                  const std::vector<Affine<float, 3, 3>>& worldTransforms);
template std::vector<Affine<double, 3, 3>> WorldToLocalJointDeltas(const RigGeometry<double>& rigGeometry,
                                                                   const std::vector<Affine<double, 3, 3>>& worldTransforms);

// template <class T>
// void ApplySkinWeights(const Eigen::Matrix<T, 3, -1>& weights,
// dna::BinaryStreamWriter* outStream,
// dna::BinaryStreamReader* dnaStream,
// const std::vector<int>& headMeshRegionVertices,
// bool left,
// T inverseMultiplier) {
//
// RigGeometry<T> rigGeometry;
// rigGeometry.Init(dnaStream);
//
// std::map<std::string, int> jointNamesToIdx = rigutils::JointNameToIndexMap<T>(rigGeometry);
//// pack as 15xN matrix
// Eigen::Matrix<T, 15,-1> remapedInput = Eigen::Map<const Eigen::Matrix<T, 15, -1, Eigen::ColMajor>>((const T*)weights.data(),
// 15,
// weights.size() / 15).template cast<T>();
//
//// collect left or right eye weights
// const auto jointsWithVarSkin = left ? jointsWithVarSkinLeft : jointsWithVarSkinRight;
//
//// convert from joint names to joint ids
// std::vector<int> jointsWithVarSkinIds;
// for (const auto jointName : jointsWithVarSkin) {
// jointsWithVarSkinIds.push_back(jointNamesToIdx.find(jointName)->second);
// }
//
// if (headMeshRegionVertices.size() != (size_t)remapedInput.cols()) {
// CARBON_CRITICAL("Invalid inputs in ApplySkinWeights.");
// }
//
// if (jointsWithVarSkinIds.size() != (size_t)remapedInput.rows()) {
// CARBON_CRITICAL("Invalid inputs in ApplySkinWeights.");
// }
//
// for (uint16_t i = 0; i < headMeshRegionVertices.size(); ++i) {
// const auto skinWeights = dnaStream->getSkinWeightsValues(0, headMeshRegionVertices[i]);
// const auto jointIds = dnaStream->getSkinWeightsJointIndices(0, headMeshRegionVertices[i]);
// const auto perJointSkinWeights = remapedInput.col(i);
//
// std::vector<T> newSkinWeights(skinWeights.size());
//
// for (int j = 0; j < jointIds.size(); ++j) {
// int jointId = (int)jointIds[j];
// for (int k = 0; k < jointsWithVarSkinIds.size(); ++k) {
// if (jointId == jointsWithVarSkinIds[k]) {
// if (perJointSkinWeights[k] <= 0) {
// newSkinWeights[j] = 0;
// }
// else {
// newSkinWeights[j] = inverseMultiplier * perJointSkinWeights[k];
// }
// }
// else {
// newSkinWeights[j] = skinWeights[j];
// }
// }
// }
//
// T sum = 0;
// for (T d : newSkinWeights) {
// sum += d;
// }
// for (T& d : newSkinWeights) {
// d /= sum;
// }
//
// outStream->setSkinWeightsValues(0, (uint32_t)headMeshRegionVertices[i], (float*)newSkinWeights.data(), (uint16_t)newSkinWeights.size());
// }
//
// }
//
// template void ApplySkinWeights(const Eigen::Matrix<float, 3, -1>& weights,
// dna::BinaryStreamWriter* outStream,
// dna::BinaryStreamReader* dnaStream,
// const std::vector<int> &headMeshRegionVertices,
// bool left,
// float inverseMultiplier);
// template void ApplySkinWeights(const Eigen::Matrix<double, 3, -1>& weights,
// dna::BinaryStreamWriter* outStream,
// dna::BinaryStreamReader* dnaStream,
// const std::vector<int> &headMeshRegionVertices,
// bool left,
// double inverseMultiplier);
//
// template <class T>
// Eigen::Matrix<T,3,-1> ExtractVariableSkinWeights(dna::BinaryStreamReader* dnaStream, bool left, const std::vector<int>& headMeshRegionVertices, T multiplier)
// {
// std::vector<T> outVec;
// const int fixedWeightsSize = 15;
//
// RigGeometry<T> rigGeometry;
// rigGeometry.Init(dnaStream);
//
// std::map<std::string, int> jointNamesToIdx = rigutils::JointNameToIndexMap<T>(rigGeometry);
//
//// collect left or right eye weights
// const auto jointsWithVarSkin = left ? jointsWithVarSkinLeft : jointsWithVarSkinRight;
//
//// convert from joint names to joint ids
// std::vector<int> jointsWithVarSkinIds;
// for (const auto jointName : jointsWithVarSkin) {
// jointsWithVarSkinIds.push_back(jointNamesToIdx.find(jointName)->second);
// }
//
//// check input
// if (jointsWithVarSkinIds.size() != fixedWeightsSize) {
// CARBON_CRITICAL("Bad input in skin weights extraction.");
// }
//
//// collect data
// for (uint16_t i = 0; i < headMeshRegionVertices.size(); ++i) {
// const auto skinWeights = dnaStream->getSkinWeightsValues(0, headMeshRegionVertices[i]);
// const auto jointIds = dnaStream->getSkinWeightsJointIndices(0, headMeshRegionVertices[i]);
//
// for (uint16_t j = 0; j < jointsWithVarSkinIds.size(); ++j) {
// const int currentJointId = jointsWithVarSkinIds[j];
// bool matchFound = false;
// for (int k = 0; k < jointIds.size(); ++k) {
// if (jointIds[k] == currentJointId) {
// outVec.push_back(multiplier * (T)skinWeights[k]);
// matchFound = true;
// }
// }
// if (!matchFound) {
// outVec.push_back(T(0));
// }
// }
// }
//
//// pack as 3xN matrix for simplicity (data is in 15x)
// Eigen::Matrix3X<T> outMatrix = Eigen::Map<const Eigen::Matrix<T, 3, -1, Eigen::ColMajor>>(
// (const T*)outVec.data(),
// 3,
// outVec.size() / 3).template cast<T>();
//
// return outMatrix;
// }
//
// template Eigen::Matrix<float, 3, -1> ExtractVariableSkinWeights(dna::BinaryStreamReader* dnaStream, bool left, const std::vector<int>&
// headMeshRegionVertices, float multiplier);
// template Eigen::Matrix<double, 3, -1> ExtractVariableSkinWeights(dna::BinaryStreamReader* dnaStream, bool left, const std::vector<int>&
// headMeshRegionVertices, double multiplier);

CARBON_NAMESPACE_END(TITAN_NAMESPACE::rigutils)
