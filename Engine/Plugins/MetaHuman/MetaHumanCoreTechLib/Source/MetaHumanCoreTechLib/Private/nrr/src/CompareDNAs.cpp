// Copyright Epic Games, Inc. All Rights Reserved.

#include <nrr/CompareDNAs.h>
#include <carbon/common/Log.h>
#include <cmath>


CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

static float AngleDiff(float angle1, float angle2)
{
    float diff = std::fmod(angle1 - angle2 + 540.0f, 360.0f) - 180.0f;
    return std::fabs(diff); // in range [-180, 180)
}

bool CompareDNAs(dna::BinaryStreamReader* goldDataReader, dna::BinaryStreamReader* outputReader, float positionTolerance, float angleTolerance, float weightTolerance, bool bCompareSkinningWeights)
{
    const uint16_t jointCount = outputReader->getJointCount();
    const uint16_t jointCount2 = goldDataReader->getJointCount();
    bool bResult = true;

    if (jointCount != jointCount2)
    {
        LOG_ERROR("Different number of joints for current DNA and gold data DNA: {} vs {}", jointCount, jointCount2);
        bResult = false;
    }
    else
    {
        for (uint16_t jointIndex = 0; jointIndex < jointCount; ++jointIndex)
        {
            const auto jointPosition = outputReader->getNeutralJointTranslation(jointIndex);
            const auto jointPositionGold = goldDataReader->getNeutralJointTranslation(jointIndex);
            auto diff = jointPosition - jointPositionGold;
            if (std::sqrt(diff.x * diff.x + diff.y * diff.y + diff.z * diff.z) >= positionTolerance)
            {
                LOG_ERROR("Joint {} has different neutral translation values, current = {}, {}, {}, gold data = {}, {}, {}", jointIndex,
                    jointPosition.x, jointPosition.y, jointPosition.z, jointPositionGold.x, jointPositionGold.y, jointPositionGold.z);
                bResult = false;
            }

            const auto jointRotation = outputReader->getNeutralJointRotation(jointIndex);
            const auto jointRotationGold = goldDataReader->getNeutralJointRotation(jointIndex);

            if (AngleDiff(jointRotation.x, jointRotationGold.x) >= angleTolerance || AngleDiff(jointRotation.y, jointRotationGold.y) >= angleTolerance
                || AngleDiff(jointRotation.z, jointRotationGold.z) >= angleTolerance)
            {
                LOG_ERROR("Joint {} has different neutral rotation values, current = {}, {}, {}, gold data = {}, {}, {}", jointIndex,
                    jointRotation.x, jointRotation.y, jointRotation.z, jointRotationGold.x, jointRotationGold.y, jointRotationGold.z);
                bResult = false;
            }
        }
    }


    const int meshCount = outputReader->getMeshCount();
    for (int meshIndex = 0; meshIndex < meshCount; meshIndex++)
    {
        const int vertexCount = outputReader->getVertexPositionCount(uint16_t(meshIndex));
        const int vertexNormalCount = outputReader->getVertexNormalCount(uint16_t(meshIndex));
        const int vertexCount2 = goldDataReader->getVertexPositionCount(uint16_t(meshIndex));
        const int vertexNormalCount2 = goldDataReader->getVertexNormalCount(uint16_t(meshIndex));
        if (!(vertexCount == vertexCount2 && vertexNormalCount == vertexNormalCount2 && vertexCount == vertexNormalCount))
        {
            LOG_ERROR("Mesh {} has different number of vertices or vertex normals than gold data: current = {}, {}, gold data = {}, {}", meshIndex, vertexCount, vertexNormalCount, vertexCount2, vertexNormalCount2);
            bResult = false;
        }
        else
        {    
            for (int dnaVertexIndex = 0; dnaVertexIndex < vertexCount; dnaVertexIndex++)
            {
                const auto positionOutput = outputReader->getVertexPosition(uint16_t(meshIndex), uint32_t(dnaVertexIndex));
                const auto positionGoldData = goldDataReader->getVertexPosition(uint16_t(meshIndex), uint32_t(dnaVertexIndex));
                auto diff = positionOutput - positionGoldData;
                if (std::sqrt(diff.x * diff.x + diff.y * diff.y + diff.z * diff.z) >= positionTolerance)
                {
                    LOG_ERROR("Mesh {} vertex {} has different values, current = {}, {}, {}, gold data = {}, {}, {}", meshIndex, vertexCount,
                        positionOutput.x, positionOutput.y, positionOutput.z, positionGoldData.x, positionGoldData.y, positionGoldData.z);
                    bResult = false;
                }

                const auto normalOutput = outputReader->getVertexNormal(uint16_t(meshIndex), uint32_t(dnaVertexIndex));
                const auto normalGoldData = goldDataReader->getVertexNormal(uint16_t(meshIndex), uint32_t(dnaVertexIndex));
                diff = normalOutput - normalGoldData;
                if (std::sqrt(diff.x * diff.x + diff.y * diff.y + diff.z * diff.z) >= positionTolerance) // TODO could be done better
                {
                    LOG_ERROR("Mesh {} normal {} has different values, current = {}, {}, {}, gold data = {}, {}, {}", meshIndex, vertexCount,
                        normalOutput.x, normalOutput.y, normalOutput.z, normalGoldData.x, normalGoldData.y, normalGoldData.z);
                    bResult = false;
                }

                if (bCompareSkinningWeights)
                {
                    const auto skinWeightValuesOutput = outputReader->getSkinWeightsValues(uint16_t(meshIndex), uint32_t(dnaVertexIndex));
                    const auto skinWeightValuesGoldData = goldDataReader->getSkinWeightsValues(uint16_t(meshIndex), uint32_t(dnaVertexIndex));
                    if (skinWeightValuesOutput.size() != skinWeightValuesGoldData.size())
                    {
                        LOG_ERROR("Mesh {} skin weights for vertex {} have different numbers of values, current = {}, gold = {}", meshIndex, dnaVertexIndex, skinWeightValuesOutput.size(), skinWeightValuesGoldData.size());
                        bResult = false;
                    }
                    else
                    {
                        for (size_t i = 0; i < skinWeightValuesOutput.size(); ++i)
                        {
                            if (std::fabs(skinWeightValuesGoldData[i] - skinWeightValuesOutput[i]) >= weightTolerance)
                            {
                                LOG_ERROR("Mesh {} skin weights for vertex {}, value {} have different values", meshIndex, dnaVertexIndex, i);
                                bResult = false;
                            }
                        }
                    }
                }
            }
        }
    }
    return bResult;
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)