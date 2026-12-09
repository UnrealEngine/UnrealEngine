// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnactests/Defs.h"
#include "dnactests/commands/FakeDNACReader.h"
#include "dnactests/types/FakeRDFReader.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/TypeDefs.h"
#include "dnacalib/dna/DNA.h"
#include "dnacalib/dna/DNACalibDNAReaderImpl.h"
#include "dnacalib/types/Joint.h"
#include "dnacalib/types/Mesh.h"
#include "dnacalib/types/deformers/BlendShapeDeformer.h"
#include "dnacalib/types/deformers/SkinWeightDeformer.h"
#include "dnacalib/types/expressions/ExpressionBuilder.h"
#include "dnacalib/types/expressions/ExpressionCalculationDataBuilder.h"
#include "dnacalib/types/expressions/ExpressionTree.h"
#include "dnacalib/types/expressions/ExpressionUtils.h"
#include "dnacalib/utils/Algorithm.h"

#include <array>
#include <cstdint>

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

namespace {

class DNAReader : public FakeDNACReader {
public:
    explicit DNAReader(dnac2::MemoryResource* memRes = nullptr) :
        jointNames{memRes},
        neutralJointRotations{memRes},
        neutralJointTranslations{memRes},
        meshNames{memRes},
        skinWeightsJointIndices{memRes},
        skinWeightsValues{memRes},
        vertexPositions{memRes},
        rawControlNames{memRes},
        jointGroupLods{memRes},
        jointGroupValues{memRes},
        jointGroupInputIndices{memRes},
        jointGroupOutputIndices{memRes},
        blendShapeChannelNames{memRes},
        blendShapeChannelIndices{memRes},
        bsTargetDeltaXs{memRes},
        bsTargetDeltaYs{memRes},
        bsTargetDeltaZs{memRes},
        bsTargetVertexIndices{memRes} {

        jointHierarchy = {0, 0};
        jointNames = {"joint_1", "joint_2"};

        float jtxs[] = {1.0f, 2.5f};
        float jtys[] = {3.0f, 4.5f};
        float jtzs[] = {4.0f, 8.0f};
        neutralJointTranslations.xs.assign(jtxs, jtxs + 2u);
        neutralJointTranslations.ys.assign(jtys, jtys + 2u);
        neutralJointTranslations.zs.assign(jtzs, jtzs + 2u);

        float jrxs[] = {1.0f, 2.5f};
        float jrys[] = {3.0f, 4.5f};
        float jrzs[] = {4.0f, 8.0f};
        neutralJointRotations.xs.assign(jrxs, jrxs + 2u);
        neutralJointRotations.ys.assign(jrys, jrys + 2u);
        neutralJointRotations.zs.assign(jrzs, jrzs + 2u);

        meshNames = {"mesh_1", "mesh_2", "mesh_3", "mesh_4"};

        vertexPositions.clear();
        vertexPositions.resize(4, dnac2::RawVector3Vector{memRes});
        float vxs1[] = {4.0f, 12.0f, 23.5f, -4.0f, 2.0f};
        float vys1[] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
        float vzs1[] = {11.0f, -5.5f, 22.0f, 3.0f, 6.1f};
        vertexPositions[0].xs.assign(vxs1, vxs1 + 5u);
        vertexPositions[0].ys.assign(vys1, vys1 + 5u);
        vertexPositions[0].zs.assign(vzs1, vzs1 + 5u);

        float vxs2[] = {23.5f, -4.0f, 2.0f};
        float vys2[] = {2.0f, 3.0f, 4.0f};
        float vzs2[] = {11.0f, 3.0f, 6.1f};
        vertexPositions[1].xs.assign(vxs2, vxs2 + 3u);
        vertexPositions[1].ys.assign(vys2, vys2 + 3u);
        vertexPositions[1].zs.assign(vzs2, vzs2 + 3u);

        float vxs3[] = {4.0f, 5.0f, 6.5f, -7.0f, 8.0f};
        float vys3[] = {1.0f, 12.0f, 3.0f, 14.0f, 5.0f};
        float vzs3[] = {1.0f, -15.5f, -2.0f, 3.0f, 7.1f};
        vertexPositions[2].xs.assign(vxs3, vxs3 + 5u);
        vertexPositions[2].ys.assign(vys3, vys3 + 5u);
        vertexPositions[2].zs.assign(vzs3, vzs3 + 5u);

        float vxs4[] = {-4.0f, 2.0f};
        float vys4[] = {4.0f, 5.0f};
        float vzs4[] = {3.0f, 6.1f};
        vertexPositions[3].xs.assign(vxs4, vxs4 + 2u);
        vertexPositions[3].ys.assign(vys4, vys4 + 2u);
        vertexPositions[3].zs.assign(vzs4, vzs4 + 2u);

        skinWeightsValues = {{{0.5f, 0.5f}, {1.0f}, {1.0f}, {}, {0.92f, 0.08f}},
                             {{1.0f}, {1.0f}, {1.0f}},
                             {{1.0f}, {0.45f, 0.55f}, {1.0f}, {1.0f}, {}},
                             {{1.0f}, {}}};
        skinWeightsJointIndices = {{{0u, 1u}, {0u}, {1u}, {}, {0u, 1u}},
                                   {{0u}, {0u}, {1u}},
                                   {{1u}, {0u, 1u}, {1u}, {0u}, {}},
                                   {{1u}, {}}};

        rawControlNames = {"control_1", "control_2", "control_3", "control_4", "control_5", "control_6"};

        jointGroupLods = {{11u}};
        jointGroupValues = {{15.732252f,    13.80654872f, -8.19798687f, 10.891071f,    -18.64692198f, -13.13770645f, 29.960298f,
                             29.41857676f,  22.44287346f, 20.669302f,   -18.6557808f,  29.83534639f,  18.561240f,    22.96815544f,
                             -17.29334585f, 16.115040f,   -9.59105375f, -13.09852286f, 14.475262f,    -12.0617626f,  7.38696714f,
                             7.3166962f,    14.2583255f,  4.18806171f,  14.892142f,    23.51850661f,  7.98245982f,   12.344447f,
                             28.53527503f,  9.74634856f,  5.0853813f,   -15.39847377f, 10.98631023f}};
        jointGroupInputIndices = {{1u, 4u, 5u}};
        jointGroupOutputIndices = {{0u, 1u, 3u, 4u, 5u, 6u, 8u, 11u, 13u, 14u, 15u}};
        jointGroupJointIndices = {{0u, 1u}};
        psdRowIndices = {5, 5};
        psdColumnIndices = {0, 4};
        psdValues = {0.2f, 0.3f};

        jointsPerLOD = {{0, 1}};
        blendShapeChannelNames = {"expression_1", "expression_2", "expression_3", "expression_4", "expression_5", "expression_6"};
        blendShapeChannelIndices = {{0, 1, 2, 3, 4, 5}, {0}, {}, {}};

        bsTargetDeltaXs.clear();
        bsTargetDeltaYs.clear();
        bsTargetDeltaZs.clear();

        bsTargetDeltaXs.resize(meshNames.size());
        bsTargetDeltaYs.resize(meshNames.size());
        bsTargetDeltaZs.resize(meshNames.size());

        float deltaXsm1e1[] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        float deltaYsm1e1[] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        float deltaZsm1e1[] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f};

        float deltaXsm1e2[] = {10.0f, 7.0f, 5.0f, 14.0f, 12.0f};
        float deltaYsm1e2[] = {1.0f, -13.0f, 3.0f, -4.0f, 0.5f};
        float deltaZsm1e2[] = {-1.0f, -12.0f, 6.0f, 4.0f, -4.0f};

        float deltaXsm1e3[] = {-2.0f, 8.0f, -2.0f, 4.0f};
        float deltaYsm1e3[] = {-9.0f, 3.0f, 7.0f, 0.2f};
        float deltaZsm1e3[] = {2.0f, 3.0f, 5.5f, 1.6f};

        float deltaXsm1e4[] = {16.0f, -12.0f, 2.0f, 2.4f, -1.0f};
        float deltaYsm1e4[] = {-5.0f, 3.0f, 6.9f, 8.7f, 0.45f};
        float deltaZsm1e4[] = {5.0f, -2.0f, 4.0f, -7.0f, -1.5f};

        float deltaXsm1e5[] = {-0.1f, 1.0f, -4.0f, 14.0f};
        float deltaYsm1e5[] = {5.0f, 3.5f, 27.0f, 0.12f};
        float deltaZsm1e5[] = {22.0f, 3.0f, 52.5f, 1.46f};

        float deltaXsm1e6[] = {-0.4f, 5.0f, 1.0f, 1.0f};
        float deltaYsm1e6[] = {1.0f, 1.5f, 2.0f, 0.0f};
        float deltaZsm1e6[] = {4.42f, 3.11f, 1.5f, 10.9f};

        bsTargetDeltaXs[0].resize(6);
        bsTargetDeltaYs[0].resize(6);
        bsTargetDeltaZs[0].resize(6);

        bsTargetDeltaXs[0][0].assign(deltaXsm1e1, deltaXsm1e1 + 5);
        bsTargetDeltaYs[0][0].assign(deltaYsm1e1, deltaYsm1e1 + 5);
        bsTargetDeltaZs[0][0].assign(deltaZsm1e1, deltaZsm1e1 + 5);

        bsTargetDeltaXs[0][1].assign(deltaXsm1e2, deltaXsm1e2 + 5);
        bsTargetDeltaYs[0][1].assign(deltaYsm1e2, deltaYsm1e2 + 5);
        bsTargetDeltaZs[0][1].assign(deltaZsm1e2, deltaZsm1e2 + 5);

        bsTargetDeltaXs[0][2].assign(deltaXsm1e3, deltaXsm1e3 + 4);
        bsTargetDeltaYs[0][2].assign(deltaYsm1e3, deltaYsm1e3 + 4);
        bsTargetDeltaZs[0][2].assign(deltaZsm1e3, deltaZsm1e3 + 4);

        bsTargetDeltaXs[0][3].assign(deltaXsm1e4, deltaXsm1e4 + 5);
        bsTargetDeltaYs[0][3].assign(deltaYsm1e4, deltaYsm1e4 + 5);
        bsTargetDeltaZs[0][3].assign(deltaZsm1e4, deltaZsm1e4 + 5);

        bsTargetDeltaXs[0][4].assign(deltaXsm1e5, deltaXsm1e5 + 4);
        bsTargetDeltaYs[0][4].assign(deltaYsm1e5, deltaYsm1e5 + 4);
        bsTargetDeltaZs[0][4].assign(deltaZsm1e5, deltaZsm1e5 + 4);

        bsTargetDeltaXs[0][5].assign(deltaXsm1e6, deltaXsm1e6 + 4);
        bsTargetDeltaYs[0][5].assign(deltaYsm1e6, deltaYsm1e6 + 4);
        bsTargetDeltaZs[0][5].assign(deltaZsm1e6, deltaZsm1e6 + 4);

        float deltaXsm2e1[] = {-3.0f, 4.0f, 1.0f};
        float deltaYsm2e1[] = {-1.0f, 4.0f, -1.0f};
        float deltaZsm2e1[] = {1.0f, -3.0f, 4.0f};

        bsTargetDeltaXs[1].resize(1);
        bsTargetDeltaYs[1].resize(1);
        bsTargetDeltaZs[1].resize(1);

        bsTargetDeltaXs[1][0].assign(deltaXsm2e1, deltaXsm2e1 + 3);
        bsTargetDeltaYs[1][0].assign(deltaYsm2e1, deltaYsm2e1 + 3);
        bsTargetDeltaZs[1][0].assign(deltaZsm2e1, deltaZsm2e1 + 3);

        bsTargetVertexIndices = {{{0, 1, 2, 3, 4}, {0, 1, 2, 3, 4}, {1, 2, 3, 4}, {0, 1, 2, 3, 4}, {0, 1, 2, 3}, {0, 1, 2, 3}},
                                 {{0, 1, 2}},
                                 {{}},
                                 {{}}};
    }

    std::uint16_t getRawControlCount() const override {
        return static_cast<std::uint16_t>(rawControlNames.size());
    }

    dnac2::StringView getRawControlName(std::uint16_t index) const override {
        if (index < rawControlNames.size()) {
            return {rawControlNames[index].data(), rawControlNames[index].size()};
        }
        return {};
    }

    std::uint16_t getJointCount() const override {
        return static_cast<std::uint16_t>(jointHierarchy.size());
    }

    std::uint16_t getJointParentIndex(std::uint16_t index) const override {
        return jointHierarchy[index];
    }

    dnac2::StringView getJointName(std::uint16_t jointIndex) const override {
        if (jointIndex < jointNames.size()) {
            return dnac2::StringView{jointNames[jointIndex].data(), jointNames[jointIndex].size()};
        }
        return {};
    }

    std::uint16_t getMeshCount() const override {
        return static_cast<std::uint16_t>(meshNames.size());
    }

    dnac2::StringView getMeshName(std::uint16_t meshIndex) const override {
        if (meshIndex < getMeshCount()) {
            return dnac2::StringView{meshNames[meshIndex].data(), meshNames[meshIndex].size()};
        }
        return {};
    }

    dnac2::Vector3 getNeutralJointTranslation(std::uint16_t index) const override {
        return dnac2::Vector3{neutralJointTranslations.xs[index],
                              neutralJointTranslations.ys[index],
                              neutralJointTranslations.zs[index]};
    }

    dnac2::ConstArrayView<float> getNeutralJointTranslationXs() const override {
        return dnac2::ConstArrayView<float>{neutralJointTranslations.xs};
    }

    dnac2::ConstArrayView<float> getNeutralJointTranslationYs() const override {
        return dnac2::ConstArrayView<float>{neutralJointTranslations.ys};
    }

    dnac2::ConstArrayView<float> getNeutralJointTranslationZs() const override {
        return dnac2::ConstArrayView<float>{neutralJointTranslations.zs};
    }

    dnac2::Vector3 getNeutralJointRotation(std::uint16_t index) const override {
        if (index >= getJointCount()) {
            return {};
        }
        return dnac2::Vector3{neutralJointRotations.xs[index], neutralJointRotations.ys[index], neutralJointRotations.zs[index]};
    }

    dnac2::ConstArrayView<float> getNeutralJointRotationXs() const override {
        return dnac2::ConstArrayView<float>{neutralJointRotations.xs};
    }

    dnac2::ConstArrayView<float> getNeutralJointRotationYs() const override {
        return dnac2::ConstArrayView<float>{neutralJointRotations.ys};
    }

    dnac2::ConstArrayView<float> getNeutralJointRotationZs() const override {
        return dnac2::ConstArrayView<float>{neutralJointRotations.zs};
    }

    std::uint32_t getVertexPositionCount(std::uint16_t meshIndex) const override {
        if (meshIndex >= getMeshCount()) {
            return {};
        }
        return static_cast<std::uint32_t>(vertexPositions[meshIndex].size());
    }

    dnac2::Vector3 getVertexPosition(std::uint16_t meshIndex, std::uint32_t vertexIndex) const override {
        if (meshIndex >= getMeshCount()) {
            return {};
        }
        return dnac2::Vector3{vertexPositions[meshIndex].xs[vertexIndex],
                              vertexPositions[meshIndex].ys[vertexIndex],
                              vertexPositions[meshIndex].zs[vertexIndex]};
    }

    dnac2::ConstArrayView<float> getVertexPositionXs(std::uint16_t meshIndex) const override {
        if (meshIndex >= getMeshCount()) {
            return {};
        }
        return dnac2::ConstArrayView<float>{vertexPositions[meshIndex].xs};
    }

    dnac2::ConstArrayView<float> getVertexPositionYs(std::uint16_t meshIndex) const override {
        if (meshIndex >= getMeshCount()) {
            return {};
        }
        return dnac2::ConstArrayView<float>{vertexPositions[meshIndex].ys};
    }

    dnac2::ConstArrayView<float> getVertexPositionZs(std::uint16_t meshIndex) const override {
        if (meshIndex >= getMeshCount()) {
            return {};
        }
        return dnac2::ConstArrayView<float>{vertexPositions[meshIndex].zs};
    }

    std::uint32_t getSkinWeightsCount(std::uint16_t meshIndex) const override {
        if (meshIndex >= getMeshCount()) {
            return {};
        }
        return static_cast<std::uint32_t>(skinWeightsValues[meshIndex].size());
    }

    dnac2::ConstArrayView<float> getSkinWeightsValues(std::uint16_t meshIndex, std::uint32_t vertexIndex) const override {
        if (meshIndex >= getMeshCount()) {
            return {};
        }
        if (vertexIndex < getVertexPositionCount(meshIndex)) {
            return {skinWeightsValues[meshIndex][vertexIndex].data(), skinWeightsValues[meshIndex][vertexIndex].size()};
        }
        return {};
    }

    dnac2::ConstArrayView<std::uint16_t> getSkinWeightsJointIndices(std::uint16_t meshIndex,
                                                                    std::uint32_t vertexIndex) const override {
        if (meshIndex >= getMeshCount()) {
            return {};
        }
        if (vertexIndex < getVertexPositionCount(meshIndex)) {
            return {skinWeightsJointIndices[meshIndex][vertexIndex].data(),
                    skinWeightsJointIndices[meshIndex][vertexIndex].size()};
        }
        return {};
    }

    std::uint16_t getLODCount() const override {
        return static_cast<std::uint16_t>(jointGroupLods[0].size());
    }

    std::uint16_t getJointRowCount() const override {
        return static_cast<std::uint16_t>(getJointCount() * 9u);
    }

    std::uint16_t getJointColumnCount() const override {
        return static_cast<std::uint16_t>(getRawControlCount() + getPSDCount());
    }

    std::uint16_t getJointGroupCount() const override {
        return 1u;
    }

    dnac2::ConstArrayView<std::uint16_t> getJointGroupLODs(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<std::uint16_t>{jointGroupLods[0].data(), jointGroupLods[0].size()};
    }

    dnac2::ConstArrayView<std::uint16_t> getJointGroupInputIndices(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<std::uint16_t>{jointGroupInputIndices[0].data(), jointGroupInputIndices[0].size()};
    }

    dnac2::ConstArrayView<std::uint16_t> getJointGroupOutputIndices(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<std::uint16_t>{jointGroupOutputIndices[0].data(), jointGroupOutputIndices[0].size()};
    }

    dnac2::ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t jointGroupIndex) const override {
        if (jointGroupIndex < getJointGroupCount()) {
            return {jointGroupJointIndices[jointGroupIndex].data(), jointGroupJointIndices[jointGroupIndex].size()};
        }
        return {};
    }

    dnac2::ConstArrayView<float> getJointGroupValues(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<float>{jointGroupValues[0].data(), jointGroupValues[0].size()};
    }

    std::uint16_t getPSDCount() const override {
        return 1u;
    }

    dnac2::ConstArrayView<std::uint16_t> getPSDRowIndices() const override {
        return {psdRowIndices.data(), psdRowIndices.size()};
    }

    dnac2::ConstArrayView<std::uint16_t> getPSDColumnIndices() const override {
        return {psdColumnIndices.data(), psdColumnIndices.size()};
    }

    dnac2::ConstArrayView<float> getPSDValues() const override {
        return {psdValues.data(), psdValues.size()};
    }

    dnac2::ConstArrayView<std::uint16_t> getJointIndicesForLOD(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<std::uint16_t>{jointsPerLOD[0].data(), jointsPerLOD[0].size()};
    }

    std::uint16_t getBlendShapeChannelCount() const override {
        return static_cast<std::uint16_t>(blendShapeChannelNames.size());
    }

    dnac2::StringView getBlendShapeChannelName(std::uint16_t index) const override {
        if (index < getBlendShapeChannelCount()) {
            return {blendShapeChannelNames[index].data(), blendShapeChannelNames[index].size()};
        }
        return {};
    }

    std::uint16_t getBlendShapeTargetCount(std::uint16_t meshIndex) const override {
        if (meshIndex < getMeshCount()) {
            return static_cast<std::uint16_t>(blendShapeChannelIndices[meshIndex].size());
        }
        return {};
    }

    std::uint16_t getBlendShapeChannelIndex(std::uint16_t meshIndex, std::uint16_t blendShapeTargetIndex) const override {
        if ((meshIndex < getMeshCount()) && (blendShapeTargetIndex < getBlendShapeTargetCount(meshIndex))) {
            return blendShapeChannelIndices[meshIndex][blendShapeTargetIndex];
        }
        return {};
    }

    std::uint32_t getBlendShapeTargetDeltaCount(std::uint16_t meshIndex, std::uint16_t blendShapeTargetIndex) const override {
        if ((meshIndex < getMeshCount()) && (blendShapeTargetIndex < getBlendShapeTargetCount(meshIndex))) {
            return static_cast<std::uint32_t>(bsTargetVertexIndices[meshIndex][blendShapeTargetIndex].size());
        }
        return {};
    }

    dnac2::Delta getBlendShapeTargetDelta(std::uint16_t meshIndex,
                                          std::uint16_t blendShapeTargetIndex,
                                          std::uint32_t deltaIndex) const override {
        if ((meshIndex < getMeshCount()) && (blendShapeTargetIndex < getBlendShapeTargetCount(meshIndex)) &&
            (deltaIndex < getBlendShapeTargetDeltaCount(meshIndex, blendShapeTargetIndex))) {
            return {bsTargetDeltaXs[meshIndex][blendShapeTargetIndex][deltaIndex],
                    bsTargetDeltaYs[meshIndex][blendShapeTargetIndex][deltaIndex],
                    bsTargetDeltaZs[meshIndex][blendShapeTargetIndex][deltaIndex]};
        }
        return {};
    }

    dnac2::ConstArrayView<float> getBlendShapeTargetDeltaXs(std::uint16_t meshIndex,
                                                            std::uint16_t blendShapeTargetIndex) const override {
        if ((meshIndex < getMeshCount()) && (blendShapeTargetIndex < getBlendShapeTargetCount(meshIndex))) {
            return {bsTargetDeltaXs[meshIndex][blendShapeTargetIndex].data(),
                    bsTargetDeltaXs[meshIndex][blendShapeTargetIndex].size()};
        }
        return {};
    }

    dnac2::ConstArrayView<float> getBlendShapeTargetDeltaYs(std::uint16_t meshIndex,
                                                            std::uint16_t blendShapeTargetIndex) const override {
        if ((meshIndex < getMeshCount()) && (blendShapeTargetIndex < getBlendShapeTargetCount(meshIndex))) {
            return {bsTargetDeltaYs[meshIndex][blendShapeTargetIndex].data(),
                    bsTargetDeltaYs[meshIndex][blendShapeTargetIndex].size()};
        }
        return {};
    }

    dnac2::ConstArrayView<float> getBlendShapeTargetDeltaZs(std::uint16_t meshIndex,
                                                            std::uint16_t blendShapeTargetIndex) const override {
        if ((meshIndex < getMeshCount()) && (blendShapeTargetIndex < getBlendShapeTargetCount(meshIndex))) {
            return {bsTargetDeltaZs[meshIndex][blendShapeTargetIndex].data(),
                    bsTargetDeltaZs[meshIndex][blendShapeTargetIndex].size()};
        }
        return {};
    }

    dnac2::ConstArrayView<std::uint32_t> getBlendShapeTargetVertexIndices(std::uint16_t meshIndex,
                                                                          std::uint16_t blendShapeTargetIndex) const override {
        if ((meshIndex < getMeshCount()) && (blendShapeTargetIndex < getBlendShapeTargetCount(meshIndex))) {
            return {bsTargetVertexIndices[meshIndex][blendShapeTargetIndex].data(),
                    bsTargetVertexIndices[meshIndex][blendShapeTargetIndex].size()};
        }
        return {};
    }

private:
    std::array<std::uint16_t, 2> jointHierarchy;
    dnac2::Vector<dnac2::String<char>> jointNames;
    dnac2::RawVector3Vector neutralJointRotations;
    dnac2::RawVector3Vector neutralJointTranslations;
    dnac2::Vector<dnac2::String<char>> meshNames;
    dnac2::Matrix<dnac2::Vector<std::uint16_t>> skinWeightsJointIndices;
    dnac2::Matrix<dnac2::Vector<float>> skinWeightsValues;
    dnac2::Vector<dnac2::RawVector3Vector> vertexPositions;
    dnac2::Vector<dnac2::String<char>> rawControlNames;
    dnac2::Matrix<std::uint16_t> jointGroupLods;
    dnac2::Matrix<float> jointGroupValues;
    dnac2::Matrix<std::uint16_t> jointGroupInputIndices;
    dnac2::Matrix<std::uint16_t> jointGroupOutputIndices;
    dnac2::Matrix<std::uint16_t> jointGroupJointIndices;
    dnac2::Vector<std::uint16_t> psdRowIndices;
    dnac2::Vector<std::uint16_t> psdColumnIndices;
    dnac2::Vector<float> psdValues;
    dnac2::Matrix<std::uint16_t> jointsPerLOD;
    dnac2::Vector<dnac2::String<char>> blendShapeChannelNames;
    dnac2::Matrix<std::uint16_t> blendShapeChannelIndices;
    dnac2::Matrix<dnac2::Vector<float>> bsTargetDeltaXs;
    dnac2::Matrix<dnac2::Vector<float>> bsTargetDeltaYs;
    dnac2::Matrix<dnac2::Vector<float>> bsTargetDeltaZs;
    dnac2::Matrix<dnac2::Vector<std::uint32_t>> bsTargetVertexIndices;
};

class RDFReader : public FakeRDFReader {
public:
    explicit RDFReader(dnac2::MemoryResource* memRes = nullptr) :
        jointNames{memRes},
        meshNames{memRes},
        expressionNames{memRes},
        exportedToRig(memRes),
        meshIndices{memRes},
        meshVertexCount{memRes},
        deformationTypes{memRes},
        controlIndices{memRes},
        controlNames{memRes},
        expressionTypes{memRes},
        expressionFunctionTypes{memRes},
        jointGroupJointIndices{memRes},
        splitMapMeshIndices{memRes},
        splitMapWeights{memRes},
        mainExpressionIndices{memRes},
        mainExpressionMultipliers{memRes},
        divideExpressionSplitMapIndices{memRes},
        divideExpressionSplitJointsIndices{memRes},
        jointIndicesPerLOD{memRes} {
        jointNames = {"joint_1", "joint_2"};
        meshNames = {"mesh_1", "mesh_2", "mesh_3", "mesh_4"};
        expressionNames = {"expression_1", "expression_2", "expression_3", "expression_4", "expression_5", "expression_6"};
        exportedToRig = {false, true, true, false, false, true};
        meshIndices = {{0u, 1u}, {0u}, {0u}, {0u}, {0u}, {0u}};
        meshVertexCount = {5u, 3u, 5u, 2u};
        deformationTypes = {{dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::BlendShapesOnly},
                            {dnac2::DeformationType::JointsAndBlendShapes},
                            {dnac2::DeformationType::JointsAndBlendShapes},
                            {dnac2::DeformationType::JointsAndBlendShapes},
                            {dnac2::DeformationType::JointsAndBlendShapes},
                            {dnac2::DeformationType::JointsAndBlendShapes}};
        controlIndices = {0u, 1u, 5u, 2u, 3u, 4u};
        controlNames = {"control_1", "control_2", "control_3", "control_4", "control_5", "control_6"};
        expressionTypes = {dnac2::ExpressionType::Main,
                           dnac2::ExpressionType::Split,
                           dnac2::ExpressionType::Corrective,
                           dnac2::ExpressionType::Complex,
                           dnac2::ExpressionType::Target,
                           dnac2::ExpressionType::Main};
        expressionFunctionTypes = {dnac2::ExpressionFunctionType::NoOperation,
                                   dnac2::ExpressionFunctionType::Split,
                                   dnac2::ExpressionFunctionType::Subtract,
                                   dnac2::ExpressionFunctionType::Sum,
                                   dnac2::ExpressionFunctionType::Sum,
                                   dnac2::ExpressionFunctionType::NoOperation};

        jointGroupJointIndices = {{0u, 1u}};
        jointHierarchy = {0u, 0u};
        splitJointsJointGroupIndices = {0u, 1u};
        splitJointsMultipliers = {1.0f, 0.0f};
        splitJointsRotations = {rdf::Vector3{5.0f, 6.7f, 10.6f}, rdf::Vector3{3.6f, 0.5f, 2.0f}};
        splitMapMeshIndices = {0u, 0u, 0u};
        splitMapWeights = {{1.0f, 1.0f, 0.0f, 0.5f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.5f, 1.0f}, {0.5f, 1.0f, 1.0f, 0.5f, 0.5f}};

        mainExpressionIndices.assign({0u, 5u});
        mainExpressionMultipliers.assign({0.5f, 1.0f});
        complexExpressionIndex = 3u;
        mainExpressionIndex = 0u;
        targetExpressionIndex = 4u;
        divideExpressionSplitMapIndices = {2u};
        divideExpressionSplitJointsIndices = {0u};
        jointIndicesPerLOD = {{0u, 1u}};
    }

    std::uint16_t getControlCount() const override {
        return static_cast<std::uint16_t>(controlIndices.size());
    }

    rdf::StringView getControlName(std::uint16_t controlIndex) const override {
        if (controlIndex < getControlCount()) {
            return {controlNames[controlIndex].data(), controlNames[controlIndex].size()};
        }
        return {};
    }

    rdf::ControlType getControlType(std::uint16_t /*unused*/) const override {
        return rdf::ControlType::Raw;
    }

    bool getControlExportedToRig(std::uint16_t /*unused*/) const override {
        return true;
    }

    std::uint16_t getPSDNetCount() const override {
        return 1u;
    }

    std::uint16_t getExpressionCount() const override {
        return static_cast<std::uint16_t>(expressionNames.size());
    }

    rdf::ConstArrayView<std::uint16_t> getExpressionMeshIndices(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return {meshIndices[expressionIndex].data(), meshIndices[expressionIndex].size()};
        }
        return {};
    }

    rdf::ConstArrayView<dnac2::DeformationType> getExpressionMeshDeformationTypes(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return {deformationTypes[expressionIndex].data(), deformationTypes[expressionIndex].size()};
        }
        return {};
    }

    std::uint16_t getExpressionPhaseCount(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return static_cast<std::uint16_t>(1);
        }
        return {};
    }

    std::uint16_t getJointGroupCount() const override {
        return 1u;
    }

    rdf::ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t jointGroupIndex) const override {
        if (jointGroupIndex < getJointGroupCount()) {
            return {jointGroupJointIndices[jointGroupIndex].data(), jointGroupJointIndices[jointGroupIndex].size()};
        }
        return {};
    }

    std::uint16_t getJointCount() const override {
        return static_cast<std::uint16_t>(jointNames.size());
    }

    rdf::StringView getJointName(std::uint16_t jointIndex) const override {
        if (jointIndex < getJointCount()) {
            return {jointNames[jointIndex].data(), jointNames[jointIndex].size()};
        }
        return {};
    }

    rdf::ConstArrayView<std::uint16_t> getJointHierarchy() const override {
        return {jointHierarchy.data(), jointHierarchy.size()};
    }

    std::uint16_t getMeshCount() const override {
        return static_cast<std::uint16_t>(meshNames.size());
    }

    rdf::StringView getMeshName(std::uint16_t meshIndex) const override {
        if (meshIndex < getMeshCount()) {
            return {meshNames[meshIndex].data(), meshNames[meshIndex].size()};
        }
        return {};
    }

    bool getMeshExportedToRig(std::uint16_t /*unused*/) const override {
        return true;
    }

    std::uint32_t getMeshVertexCount(std::uint16_t meshIndex) const override {
        if (meshIndex < getMeshCount()) {
            return meshVertexCount[meshIndex];
        }
        return {};
    }

    std::uint16_t getLODCount() const override {
        return 1u;
    }

    dnac2::ConstArrayView<std::uint16_t> getLODJointIndices(std::uint16_t lod) const override {
        if (lod < getLODCount()) {
            return dnac2::ConstArrayView<std::uint16_t>{jointIndicesPerLOD[lod].data(), jointIndicesPerLOD[lod].size()};
        }
        return {};
    }

    std::uint16_t getSplitJointsCount() const override {
        return 2u;
    }

    std::uint16_t getSplitJointsJointGroupIndex(std::uint16_t splitJointsIndex) const override {
        if (splitJointsIndex < getSplitJointsCount()) {
            return splitJointsJointGroupIndices[splitJointsIndex];
        }
        return {};
    }

    float getSplitJointsMultiplier(std::uint16_t splitJointsIndex) const override {
        if (splitJointsIndex < getSplitJointsCount()) {
            return splitJointsMultipliers[splitJointsIndex];
        }
        return {};
    }

    rdf::Vector3 getSplitJointsRotation(std::uint16_t splitJointsIndex) const override {
        if (splitJointsIndex < getSplitJointsCount()) {
            return splitJointsRotations[splitJointsIndex];
        }
        return {};
    }

    std::uint16_t getSplitMapCount() const override {
        return static_cast<std::uint16_t>(splitMapMeshIndices.size());
    }

    std::uint16_t getSplitMapMeshIndex(std::uint16_t splitMapIndex) const override {
        if (splitMapIndex < getSplitMapCount()) {
            return splitMapMeshIndices[splitMapIndex];
        }
        return {};
    }

    rdf::ConstArrayView<float> getSplitMapWeights(std::uint16_t splitMapIndex) const override {
        if (splitMapIndex < getSplitMapCount()) {
            return {splitMapWeights[splitMapIndex].data(), splitMapWeights[splitMapIndex].size()};
        }
        return {};
    }

    std::uint16_t getExpressionControlIndex(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return controlIndices[expressionIndex];
        }
        return {};
    }

    rdf::StringView getExpressionName(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return {expressionNames[expressionIndex].data(), expressionNames[expressionIndex].size()};
        }
        return {};
    }

    bool getExpressionExportedToRig(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return exportedToRig[expressionIndex];
        }
        return {};
    }

    dnac2::ExpressionType getExpressionType(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return expressionTypes[expressionIndex];
        }
        return {};
    }

    rdf::ExpressionFunctionType getExpressionFunctionType(std::uint16_t expressionIndex) const override {
        return expressionFunctionTypes[expressionIndex];
    }

    std::uint16_t getExpressionFunctionIndex(std::uint16_t /*unused*/) const override {
        return {};
    }

    std::uint16_t getSplitExpressionFunctionSourceExpressionIndex(std::uint16_t /*unused*/) const override {
        return mainExpressionIndex;
    }

    rdf::ConstArrayView<std::uint16_t> getSplitExpressionFunctionSplitMapIndices(std::uint16_t /*unused*/) const override {
        return {divideExpressionSplitMapIndices.data(), divideExpressionSplitMapIndices.size()};
    }

    rdf::ConstArrayView<std::uint16_t> getSplitExpressionFunctionSplitJointsIndices(std::uint16_t /*unused*/) const override {
        return {divideExpressionSplitJointsIndices.data(), divideExpressionSplitJointsIndices.size()};
    }

    std::uint16_t getSubtractExpressionFunctionMinuendExpressionIndex(std::uint16_t /*unused*/) const override {
        return targetExpressionIndex;
    }

    std::uint16_t getSubtractExpressionFunctionSubtrahendExpressionIndex(std::uint16_t /*unused*/) const override {
        return complexExpressionIndex;
    }

    float getSubtractExpressionFunctionMinuendMultiplier(std::uint16_t /*unused*/) const override {
        return 1.0f;
    }

    float getSubtractExpressionFunctionSubtrahendMultiplier(std::uint16_t /*unused*/) const override {
        return 1.0f;
    }

    rdf::ConstArrayView<std::uint16_t> getSumExpressionFunctionExpressionIndices(std::uint16_t /*unused*/) const override {
        return rdf::ConstArrayView<std::uint16_t>{mainExpressionIndices};
    }

    rdf::ConstArrayView<float> getSumExpressionFunctionMultipliers(std::uint16_t /*unused*/) const override {
        return rdf::ConstArrayView<float>{mainExpressionMultipliers};
    }

    rdf::ConstArrayView<std::uint16_t> getSumExpressionFunctionExpressionIndicesWithCorrectives(
        std::uint16_t /*unused*/) const override {
        return rdf::ConstArrayView<std::uint16_t>{mainExpressionIndices};
    }

    rdf::ConstArrayView<float> getSumExpressionFunctionMultipliersWithCorrectives(std::uint16_t /*unused*/) const override {
        return rdf::ConstArrayView<float>{mainExpressionMultipliers};
    }

    dnac2::ConstArrayView<std::uint16_t> getDNAJointGroupJointIndices(std::uint16_t jointGroupIndex) const override {
        return jointGroupJointIndices[jointGroupIndex];
    }

private:
    dnac2::Vector<dnac2::String<char>> jointNames;
    dnac2::Vector<dnac2::String<char>> meshNames;
    dnac2::Vector<dnac2::String<char>> expressionNames;
    dnac2::Vector<bool> exportedToRig;
    dnac2::Matrix<std::uint16_t> meshIndices;
    dnac2::Vector<std::uint32_t> meshVertexCount;
    dnac2::Matrix<dnac2::DeformationType> deformationTypes;
    dnac2::Vector<std::uint16_t> controlIndices;
    dnac2::Vector<dnac2::String<char>> controlNames;
    dnac2::Vector<dnac2::ExpressionType> expressionTypes;
    dnac2::Vector<rdf::ExpressionFunctionType> expressionFunctionTypes;
    std::array<std::uint16_t, 2> jointHierarchy;
    dnac2::Matrix<std::uint16_t> jointGroupJointIndices;
    std::array<std::uint16_t, 2> splitJointsJointGroupIndices;
    std::array<float, 2> splitJointsMultipliers;
    std::array<rdf::Vector3, 2> splitJointsRotations;
    dnac2::Vector<std::uint16_t> splitMapMeshIndices;
    dnac2::Matrix<float> splitMapWeights;
    dnac2::Vector<std::uint16_t> mainExpressionIndices;
    dnac2::Vector<float> mainExpressionMultipliers;
    std::uint16_t mainExpressionIndex;
    std::uint16_t targetExpressionIndex;
    std::uint16_t complexExpressionIndex;
    dnac2::Vector<std::uint16_t> divideExpressionSplitMapIndices;
    dnac2::Vector<std::uint16_t> divideExpressionSplitJointsIndices;
    dnac2::Matrix<std::uint16_t> jointIndicesPerLOD;
};

class ReplaceExpressionCommandTest : public ::testing::Test {
protected:
    void SetUp() override {
        DNAReader fixtures;
        dnaReader = dnac2::makeScoped<dnac2::DNACalibDNAReader>(&fixtures);
        rdfReader = pma::makeScoped<RDFReader>(&memRes);
    }

    void TearDown() override {
    }

protected:
    pma::AlignedMemoryResource memRes;
    pma::ScopedPtr<RDFReader> rdfReader;
    dnac2::ScopedPtr<dnac2::DNACalibDNAReader, dnac2::FactoryDestroy<dnac2::DNACalibDNAReader>> dnaReader;
};

dnac2::Matrix<dnac2::Mesh> calculateSculptsForExpression(const dnac2::RawExpression& expression,
                                                         dnac2::ExpressionCalculationData& ecd,
                                                         dnac2::MemoryResource* memRes) {
    dnac2::RawExpression clone = expression;
    dnac2::Matrix<dnac2::Mesh> outputSculpts{
        expression.phases.size(),
        dnac2::Vector<dnac2::Mesh>{expression.meshIndices.size(), dnac2::Mesh{memRes}, memRes},
        memRes};
    for (std::uint16_t phaseIndex = {}; phaseIndex < static_cast<std::uint16_t>(expression.phases.size()); ++phaseIndex) {
        calculateSculpts(clone,
                         phaseIndex,
                         ecd,
                         dnac2::VersionForCalculation::LastClean,
                         dnac2::VersionForCalculation::LastClean,
                         memRes);
        outputSculpts[phaseIndex] = std::move(clone.phases[phaseIndex].sculpts);
    }
    return outputSculpts;
}

void convertToAbsolute(dnac2::ArrayView<dnac2::Vector3> t,
                       dnac2::ArrayView<dnac2::Vector3> r,
                       dnac2::ArrayView<dnac2::Vector3> s,
                       const dnac2::ExpressionCalculationData& ecd) {
    auto& neutralJoints = ecd.neutralJoints.back().data;
    for (std::uint16_t i = 0; i < static_cast<std::uint16_t>(neutralJoints.size()); ++i) {
        const auto& neutralTranslation = neutralJoints[i].getTranslation();
        const auto& neutralRotation = neutralJoints[i].getRotation();
        const auto& neutralScale = neutralJoints[i].getScale();
        t[i].x += neutralTranslation[0];
        t[i].y += neutralTranslation[1];
        t[i].z += neutralTranslation[2];
        r[i].x += neutralRotation[0].value;
        r[i].y += neutralRotation[1].value;
        r[i].z += neutralRotation[2].value;
        s[i].x += neutralScale[0];
        s[i].y += neutralScale[1];
        s[i].z += neutralScale[2];
    }
}

}  // namespace

using ReplaceExpressionCommandDeathTest = ReplaceExpressionCommandTest;

TEST_F(ReplaceExpressionCommandDeathTest, ReplaceSculptInvalidMeshIndex) {
    dnac2::ReplaceExpressionCommand cmd{rdfReader.get(), &memRes};
    float vxs1[] = {14.0f, 2.0f, -2.5f, 9.0f, 0.0f};
    float vys1[] = {1.0f, 2.0f, 13.0f, 4.0f, 7.0f};
    float vzs1[] = {0.0f, 5.5f, 2.0f, 8.0f, 1.1f};
    const std::uint16_t exprIndex = 5;
    const std::uint16_t meshIndex = 2;
    cmd.replaceSculpt(exprIndex, static_cast<std::uint16_t>(0), meshIndex, {vxs1, 5u}, {vys1, 5u}, {vzs1, 5u});
    cmd.run(dnaReader.get());
    ASSERT_EQ(dnac2::Status::get(), dnac2::Rig::InvalidArgumentError);
}

TEST_F(ReplaceExpressionCommandTest, ReplaceSculptMainExpressionExportedToRig) {
    dnac2::ReplaceExpressionCommand cmd{rdfReader.get(), &memRes};
    float vxs1[] = {14.0f, 2.0f, -2.5f, 9.0f, 0.0f};
    float vys1[] = {1.0f, 2.0f, 13.0f, 4.0f, 7.0f};
    float vzs1[] = {0.0f, 5.5f, 2.0f, 8.0f, 1.1f};
    const std::uint16_t exprIndex = 5;
    const std::uint16_t meshIndex = 0;
    const std::uint16_t phaseIndex = 0;
    cmd.replaceSculpt(exprIndex, phaseIndex, meshIndex, {vxs1, 5u}, {vys1, 5u}, {vzs1, 5u});
    dnac2::Vector<dnac2::fvec3> expectedSculpt{5u, {}, &memRes};

    for (std::uint32_t i = 0; i < 5u; ++i) {
        expectedSculpt[i] = {vxs1[i], vys1[i], vzs1[i]};  // -V557
    }

    cmd.run(dnaReader.get());

    dnac2::ExpressionCalculationDataBuilder ecdBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    ecdBuilder.setNeutralMeshes();
    ecdBuilder.setNeutralJoints();
    ecdBuilder.setSkinWeights();
    ecdBuilder.setSplitMaps();
    ecdBuilder.setSplitJoints();
    ecdBuilder.setJointGroups();

    dnac2::ExpressionBuilder exprBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    exprBuilder.setMetaData();
    exprBuilder.setMeshIndices();
    exprBuilder.setDeformationTypes();
    exprBuilder.setJointsAndCbs();

    dnac2::Vector<dnac2::RawExpression> expressions = exprBuilder.build();
    dnac2::ExpressionCalculationData ecd = ecdBuilder.build();

    dnac2::Matrix<dnac2::Mesh> newSculpts = calculateSculptsForExpression(expressions[exprIndex], ecd, &memRes);

    ASSERT_EQ(newSculpts[phaseIndex].size(), rdfReader.get()->getExpressionMeshIndices(exprIndex).size());
    for (std::uint32_t vi = 0; vi < static_cast<std::uint32_t>(expectedSculpt.size()); ++vi) {
        ASSERT_ELEMENTS_NEAR(expectedSculpt[vi], newSculpts[phaseIndex][0][vi], 3, 0.01f);
    }
}

TEST_F(ReplaceExpressionCommandTest, ReplaceSculptMainExpressionNotExportedToRig) {
    dnac2::ReplaceExpressionCommand cmd{rdfReader.get(), &memRes};
    float vxs1[] = {14.0f, 2.0f, -2.5f, 9.0f, 0.0f};
    float vys1[] = {1.0f, 2.0f, 13.0f, 4.0f, 7.0f};
    float vzs1[] = {0.0f, 5.5f, 2.0f, 8.0f, 1.1f};
    const std::uint16_t exprIndex = 0;
    const std::uint16_t meshIndex = 0;
    const std::uint16_t phaseIndex = 0;
    cmd.replaceSculpt(exprIndex, phaseIndex, meshIndex, {vxs1, 5u}, {vys1, 5u}, {vzs1, 5u});
    dnac2::Vector<dnac2::fvec3> expectedSculpt{5u, {}, &memRes};

    for (std::uint32_t i = 0; i < 5u; ++i) {
        expectedSculpt[i] = {vxs1[i], vys1[i], vzs1[i]};  // -V557
    }

    cmd.run(dnaReader.get());
    dnac2::ExpressionCalculationDataBuilder ecdBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    ecdBuilder.setNeutralMeshes();
    ecdBuilder.setNeutralJoints();
    ecdBuilder.setSkinWeights();
    ecdBuilder.setSplitMaps();
    ecdBuilder.setSplitJoints();
    ecdBuilder.setJointGroups();

    dnac2::ExpressionBuilder exprBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    exprBuilder.setMetaData();
    exprBuilder.setMeshIndices();
    exprBuilder.setDeformationTypes();
    exprBuilder.setJointsAndCbs();

    dnac2::Vector<dnac2::RawExpression> expressions = exprBuilder.build();
    dnac2::ExpressionCalculationData ecd = ecdBuilder.build();

    dnac2::ExpressionTree expressionTree{rdfReader.get(), &memRes};

    // evaluate reverse
    expressionTree.evaluateReverse(ecd, {expressions.data(), expressions.size()});

    dnac2::Matrix<dnac2::Mesh> newSculpts = calculateSculptsForExpression(expressions[exprIndex], ecd, &memRes);

    ASSERT_EQ(newSculpts[phaseIndex].size(), rdfReader.get()->getExpressionMeshIndices(exprIndex).size());

    for (std::uint32_t vi = 0; vi < static_cast<std::uint32_t>(expectedSculpt.size()); ++vi) {
        ASSERT_ELEMENTS_NEAR(expectedSculpt[vi], newSculpts[phaseIndex][0][vi], 3, 0.001f);
    }
}

TEST_F(ReplaceExpressionCommandTest, ReplaceSculptTargetExpressionNotExportedToRig) {
    dnac2::ReplaceExpressionCommand cmd{rdfReader.get(), &memRes};
    float vxs1[] = {14.0f, 2.0f, -2.5f, 9.0f, 0.0f};
    float vys1[] = {1.0f, 2.0f, 13.0f, 4.0f, 7.0f};
    float vzs1[] = {0.0f, 5.5f, 2.0f, 8.0f, 1.1f};
    const std::uint16_t exprIndex = 4;
    const std::uint16_t meshIndex = 0;
    const std::uint16_t phaseIndex = 0;
    cmd.replaceSculpt(exprIndex, phaseIndex, meshIndex, {vxs1, 5u}, {vys1, 5u}, {vzs1, 5u});
    dnac2::Vector<dnac2::fvec3> expectedSculpt{5u, {}, &memRes};

    for (std::uint32_t i = 0; i < 5u; ++i) {
        expectedSculpt[i] = {vxs1[i], vys1[i], vzs1[i]};  // -V557
    }

    cmd.run(dnaReader.get());

    dnac2::ExpressionCalculationDataBuilder ecdBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    ecdBuilder.setNeutralMeshes();
    ecdBuilder.setNeutralJoints();
    ecdBuilder.setSkinWeights();
    ecdBuilder.setSplitMaps();
    ecdBuilder.setSplitJoints();
    ecdBuilder.setJointGroups();
    dnac2::ExpressionCalculationData ecd = ecdBuilder.build();

    dnac2::ExpressionBuilder exprBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    exprBuilder.setMetaData();
    exprBuilder.setMeshIndices();
    exprBuilder.setDeformationTypes();
    exprBuilder.setJointsAndCbs();

    dnac2::Vector<dnac2::RawExpression> expressions = exprBuilder.build();

    dnac2::ExpressionTree expressionTree{rdfReader.get(), &memRes};

    // evaluate reverse
    expressionTree.evaluateReverse(ecd, {expressions.data(), expressions.size()});

    dnac2::Matrix<dnac2::Mesh> newSculpts = calculateSculptsForExpression(expressions[exprIndex], ecd, &memRes);

    ASSERT_EQ(newSculpts.size(), rdfReader.get()->getExpressionMeshIndices(exprIndex).size());

    for (std::uint32_t vi = 0; vi < static_cast<std::uint32_t>(expectedSculpt.size()); ++vi) {
        ASSERT_ELEMENTS_NEAR(expectedSculpt[vi], newSculpts[phaseIndex][0][vi], 3, 0.01f);
    }
}

TEST_F(ReplaceExpressionCommandTest, ReplaceJointsMainExpressionExportedToRig) {
    dnac2::ReplaceExpressionCommand cmd{rdfReader.get(), &memRes};

    dnac2::Vector3 t1{1.0f, 2.0f, 1.2f};
    dnac2::Vector3 r1{8.0f, 0.0f, 2.02f};
    dnac2::Vector3 s1{3.4f, -5.0f, 0.4f};
    dnac2::Vector3 t2{-7.0f, 0.5f, 0.52f};
    dnac2::Vector3 r2{1.0f, 0.4f, 8.7f};
    dnac2::Vector3 s2{2.06f, 0.0f, -1.0f};

    dnac2::Vector<dnac2::Vector3> t{t1, t2};
    dnac2::Vector<dnac2::Vector3> r{r1, r2};
    dnac2::Vector<dnac2::Vector3> s{s1, s2};

    const std::uint16_t exprIndex = 5;
    const std::uint16_t phaseIndex = 0;

    dnac2::ExpressionCalculationDataBuilder ecdBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    ecdBuilder.setNeutralMeshes();
    ecdBuilder.setNeutralJoints();
    ecdBuilder.setSkinWeights();
    ecdBuilder.setSplitMaps();
    ecdBuilder.setSplitJoints();
    ecdBuilder.setJointGroups();

    dnac2::ExpressionBuilder exprBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    exprBuilder.setMetaData();
    exprBuilder.setMeshIndices();
    exprBuilder.setDeformationTypes();
    exprBuilder.setJointsAndCbs();

    dnac2::Vector<dnac2::RawExpression> expressions = exprBuilder.build();
    dnac2::ExpressionCalculationData ecd = ecdBuilder.build();

    for (std::uint16_t i = 0; i < static_cast<std::uint16_t>(expressions[exprIndex].phases[phaseIndex].joints.size()); ++i) {
        expressions[exprIndex].phases[phaseIndex].joints[i].translation = {t[i].x, t[i].y, t[i].z};
        expressions[exprIndex].phases[phaseIndex].joints[i].rotation = {dnac2::rad{r[i].x},
                                                                        dnac2::rad{r[i].y},
                                                                        dnac2::rad{r[i].z}};
        expressions[exprIndex].phases[phaseIndex].joints[i].scale = {s[i].x, s[i].y, s[i].z};
    }

    convertToAbsolute(dnac2::ArrayView<dnac2::Vector3>{t},
                      dnac2::ArrayView<dnac2::Vector3>{r},
                      dnac2::ArrayView<dnac2::Vector3>{s},
                      ecd);

    dnac2::Matrix<dnac2::Mesh> expectedSculpts = calculateSculptsForExpression(expressions[exprIndex], ecd, &memRes);

    cmd.replaceJoints(exprIndex, phaseIndex, {t.data(), t.size()}, {r.data(), r.size()}, {s.data(), s.size()});
    cmd.run(dnaReader.get());

    dnac2::ExpressionCalculationDataBuilder ecdBuilder1{rdfReader.get(), dnaReader.get(), &memRes};
    ecdBuilder1.setNeutralMeshes();
    ecdBuilder1.setNeutralJoints();
    ecdBuilder1.setSkinWeights();
    ecdBuilder1.setSplitMaps();
    ecdBuilder1.setSplitJoints();
    ecdBuilder1.setJointGroups();

    dnac2::ExpressionBuilder exprBuilder1{rdfReader.get(), dnaReader.get(), &memRes};
    exprBuilder1.setMetaData();
    exprBuilder1.setMeshIndices();
    exprBuilder1.setDeformationTypes();
    exprBuilder1.setJointsAndCbs();

    dnac2::Vector<dnac2::RawExpression> expressions1 = exprBuilder1.build();
    dnac2::ExpressionCalculationData ecd1 = ecdBuilder1.build();

    dnac2::Matrix<dnac2::Mesh> newSculpts = calculateSculptsForExpression(expressions1[exprIndex], ecd1, &memRes);

    ASSERT_EQ(newSculpts[phaseIndex].size(), rdfReader.get()->getExpressionMeshIndices(exprIndex).size());

    for (std::uint32_t vi = 0; vi < expectedSculpts[phaseIndex][0].getVertexCount(); ++vi) {
        ASSERT_ELEMENTS_NEAR(expectedSculpts[phaseIndex][0][vi], newSculpts[phaseIndex][0][vi], 3, 0.0001f);
    }
}

TEST_F(ReplaceExpressionCommandTest, ReplaceJointsMainExpressionNotExportedToRig) {
    dnac2::ReplaceExpressionCommand cmd{rdfReader.get(), &memRes};

    dnac2::Vector3 t1{152.93808585f, 150.41045191f, 78.69037533f};
    dnac2::Vector3 r1{134.24840392f, 147.68845386f, -53.22412089f};
    dnac2::Vector3 s1{-19.30748307f, -96.12174402f, -77.96717524f};
    dnac2::Vector3 t2{101.74144083f, 161.01435332f, -45.74854092f};
    dnac2::Vector3 r2{-5.14709651f, 60.13055271f, 42.64271657f};
    dnac2::Vector3 s2{102.41992095f, -73.14169909f, 11.01638332f};

    dnac2::Vector<dnac2::Vector3> t{t1, t2};
    dnac2::Vector<dnac2::Vector3> r{r1, r2};
    dnac2::Vector<dnac2::Vector3> s{s1, s2};

    std::uint16_t exprIndex = 0;

    dnac2::ExpressionCalculationDataBuilder ecdBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    ecdBuilder.setNeutralMeshes();
    ecdBuilder.setNeutralJoints();
    ecdBuilder.setSkinWeights();
    ecdBuilder.setSplitMaps();
    ecdBuilder.setSplitJoints();
    ecdBuilder.setJointGroups();

    dnac2::ExpressionBuilder exprBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    exprBuilder.setMetaData();
    exprBuilder.setMeshIndices();
    exprBuilder.setDeformationTypes();
    exprBuilder.setJointsAndCbs();

    dnac2::Vector<dnac2::RawExpression> expressions = exprBuilder.build();
    dnac2::ExpressionCalculationData ecd = ecdBuilder.build();

    dnac2::ExpressionTree expressionTree0{rdfReader.get(), &memRes};
    // evaluate reverse
    expressionTree0.evaluateReverse(ecd, {expressions.data(), expressions.size()});

    const std::uint16_t phaseIndex = 0;
    for (std::uint16_t i = 0; i < static_cast<std::uint16_t>(expressions[exprIndex].phases[phaseIndex].joints.size()); ++i) {
        expressions[exprIndex].phases[phaseIndex].joints[i].translation = {t[i].x, t[i].y, t[i].z};
        expressions[exprIndex].phases[phaseIndex].joints[i].rotation = {dnac2::rad{r[i].x},
                                                                        dnac2::rad{r[i].y},
                                                                        dnac2::rad{r[i].z}};
        expressions[exprIndex].phases[phaseIndex].joints[i].scale = {s[i].x, s[i].y, s[i].z};
    }

    convertToAbsolute(dnac2::ArrayView<dnac2::Vector3>{t},
                      dnac2::ArrayView<dnac2::Vector3>{r},
                      dnac2::ArrayView<dnac2::Vector3>{s},
                      ecd);

    dnac2::Vector<dnac2::Mesh> expectedSculpts = expressions[exprIndex].phases[phaseIndex].sculpts;
    cmd.replaceJoints(exprIndex, phaseIndex, {t.data(), t.size()}, {r.data(), r.size()}, {s.data(), s.size()});
    cmd.run(dnaReader.get());

    dnac2::ExpressionCalculationDataBuilder ecdBuilder1{rdfReader.get(), dnaReader.get(), &memRes};
    ecdBuilder1.setNeutralMeshes();
    ecdBuilder1.setNeutralJoints();
    ecdBuilder1.setSkinWeights();
    ecdBuilder1.setSplitMaps();
    ecdBuilder1.setSplitJoints();
    ecdBuilder1.setJointGroups();

    dnac2::ExpressionBuilder exprBuilder1{rdfReader.get(), dnaReader.get(), &memRes};
    exprBuilder1.setMetaData();
    exprBuilder1.setMeshIndices();
    exprBuilder1.setDeformationTypes();
    exprBuilder1.setJointsAndCbs();

    dnac2::Vector<dnac2::RawExpression> expressions1 = exprBuilder1.build();
    dnac2::ExpressionCalculationData ecd1 = ecdBuilder1.build();
    dnac2::ExpressionTree expressionTree{rdfReader.get(), &memRes};

    // evaluate reverse
    expressionTree.evaluateReverse(ecd1, {expressions1.data(), expressions1.size()});

    dnac2::Matrix<dnac2::Mesh> newSculpts = calculateSculptsForExpression(expressions1[exprIndex], ecd1, &memRes);
    ASSERT_EQ(newSculpts[phaseIndex].size(), rdfReader.get()->getExpressionMeshIndices(exprIndex).size());

    for (std::uint32_t vi = 0; vi < expectedSculpts[0].getVertexCount(); ++vi) {
        ASSERT_ELEMENTS_NEAR(expectedSculpts[0][vi], newSculpts[phaseIndex][0][vi], 3, 0.05f);
    }
}

TEST_F(ReplaceExpressionCommandTest, ReplaceJointsTargetExpressionNotExportedToRig) {
    dnac2::ReplaceExpressionCommand cmd{rdfReader.get(), &memRes};

    dnac2::Vector3 t1{1.0f, 2.0f, 1.2f};
    dnac2::Vector3 r1{8.0f, 0.0f, 2.02f};
    dnac2::Vector3 s1{3.4f, -5.0f, 0.4f};
    dnac2::Vector3 t2{-7.0f, 0.5f, 0.52f};
    dnac2::Vector3 r2{1.0f, 0.04f, 8.7f};
    dnac2::Vector3 s2{2.06f, 0.0f, -1.0f};

    dnac2::Vector<dnac2::Vector3> t{t1, t2};
    dnac2::Vector<dnac2::Vector3> r{r1, r2};
    dnac2::Vector<dnac2::Vector3> s{s1, s2};

    const std::uint16_t exprIndex = 5;
    const std::uint16_t phaseIndex = 0;

    dnac2::ExpressionCalculationDataBuilder ecdBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    ecdBuilder.setNeutralMeshes();
    ecdBuilder.setNeutralJoints();
    ecdBuilder.setSkinWeights();
    ecdBuilder.setSplitMaps();
    ecdBuilder.setSplitJoints();
    ecdBuilder.setJointGroups();

    dnac2::ExpressionBuilder exprBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    exprBuilder.setMetaData();
    exprBuilder.setMeshIndices();
    exprBuilder.setDeformationTypes();
    exprBuilder.setJointsAndCbs();

    dnac2::Vector<dnac2::RawExpression> expressions = exprBuilder.build();
    dnac2::ExpressionCalculationData ecd = ecdBuilder.build();

    dnac2::ExpressionTree expressionTree0{rdfReader.get(), &memRes};
    // evaluate reverse
    expressionTree0.evaluateReverse(ecd, {expressions.data(), expressions.size()});

    for (std::uint16_t i = 0; i < static_cast<std::uint16_t>(expressions[exprIndex].phases[phaseIndex].joints.size()); ++i) {
        expressions[exprIndex].phases[phaseIndex].joints[i].translation = {t[i].x, t[i].y, t[i].z};
        expressions[exprIndex].phases[phaseIndex].joints[i].rotation = {dnac2::rad{r[i].x},
                                                                        dnac2::rad{r[i].y},
                                                                        dnac2::rad{r[i].z}};
        expressions[exprIndex].phases[phaseIndex].joints[i].scale = {s[i].x, s[i].y, s[i].z};
    }

    convertToAbsolute(dnac2::ArrayView<dnac2::Vector3>{t},
                      dnac2::ArrayView<dnac2::Vector3>{r},
                      dnac2::ArrayView<dnac2::Vector3>{s},
                      ecd);

    dnac2::Matrix<dnac2::Mesh> expectedSculpts = calculateSculptsForExpression(expressions[exprIndex], ecd, &memRes);

    cmd.replaceJoints(exprIndex, phaseIndex, {t.data(), t.size()}, {r.data(), r.size()}, {s.data(), s.size()});
    cmd.run(dnaReader.get());

    dnac2::ExpressionCalculationDataBuilder ecdBuilder1{rdfReader.get(), dnaReader.get(), &memRes};
    ecdBuilder1.setNeutralMeshes();
    ecdBuilder1.setNeutralJoints();
    ecdBuilder1.setSkinWeights();
    ecdBuilder1.setSplitMaps();
    ecdBuilder1.setSplitJoints();
    ecdBuilder1.setJointGroups();

    dnac2::ExpressionBuilder exprBuilder1{rdfReader.get(), dnaReader.get(), &memRes};
    exprBuilder1.setMetaData();
    exprBuilder1.setMeshIndices();
    exprBuilder1.setDeformationTypes();
    exprBuilder1.setJointsAndCbs();

    dnac2::Vector<dnac2::RawExpression> expressions1 = exprBuilder1.build();
    dnac2::ExpressionCalculationData ecd1 = ecdBuilder1.build();
    dnac2::ExpressionTree expressionTree{rdfReader.get(), &memRes};

    // evaluate reverse
    expressionTree.evaluateReverse(ecd1, {expressions1.data(), expressions1.size()});

    dnac2::Matrix<dnac2::Mesh> newSculpts = calculateSculptsForExpression(expressions1[exprIndex], ecd1, &memRes);

    ASSERT_EQ(newSculpts[phaseIndex].size(), rdfReader.get()->getExpressionMeshIndices(exprIndex).size());

    for (std::uint32_t vi = 0; vi < expectedSculpts[phaseIndex][0].getVertexCount(); ++vi) {
        ASSERT_ELEMENTS_NEAR(expectedSculpts[phaseIndex][0][vi], newSculpts[phaseIndex][0][vi], 3, 0.001f);
    }
}

TEST_F(ReplaceExpressionCommandTest, ReplaceSculptAndJointsMainExpressionNotExportedToRig) {
    dnac2::ReplaceExpressionCommand cmd{rdfReader.get(), &memRes};
    float vxs1[] = {14.0f, 2.0f, -2.5f, 9.0f, 0.0f};
    float vys1[] = {1.0f, 2.0f, 13.0f, 4.0f, 7.0f};
    float vzs1[] = {0.0f, 5.5f, 2.0f, 8.0f, 1.1f};

    dnac2::Vector3 t1{152.93808585f, 150.41045191f, 78.69037533f};
    dnac2::Vector3 r1{134.24840392f, 147.68845386f, -53.22412089f};
    dnac2::Vector3 s1{-19.30748307f, -96.12174402f, -77.96717524f};
    dnac2::Vector3 t2{101.74144083f, 161.01435332f, -45.74854092f};
    dnac2::Vector3 r2{-5.14709651f, 60.13055271f, 42.64271657f};
    dnac2::Vector3 s2{102.41992095f, -73.14169909f, 11.01638332f};

    dnac2::Vector<dnac2::Vector3> t{t1, t2};
    dnac2::Vector<dnac2::Vector3> r{r1, r2};
    dnac2::Vector<dnac2::Vector3> s{s1, s2};

    const std::uint16_t phaseIndex = 0;

    std::uint16_t exprIndex = 0;
    std::uint16_t meshIndex = 0;
    cmd.replaceSculpt(exprIndex, phaseIndex, meshIndex, {vxs1, 5u}, {vys1, 5u}, {vzs1, 5u});
    cmd.replaceJoints(exprIndex, phaseIndex, {t.data(), t.size()}, {r.data(), r.size()}, {s.data(), s.size()});

    dnac2::Vector<dnac2::fvec3> expectedSculpt{5u, {}, &memRes};

    for (std::uint32_t i = 0; i < 5u; ++i) {
        expectedSculpt[i] = {vxs1[i], vys1[i], vzs1[i]};  // -V557
    }

    cmd.run(dnaReader.get());
    dnac2::ExpressionCalculationDataBuilder ecdBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    ecdBuilder.setNeutralMeshes();
    ecdBuilder.setNeutralJoints();
    ecdBuilder.setSkinWeights();
    ecdBuilder.setSplitMaps();
    ecdBuilder.setSplitJoints();
    ecdBuilder.setJointGroups();

    dnac2::ExpressionBuilder exprBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    exprBuilder.setMetaData();
    exprBuilder.setMeshIndices();
    exprBuilder.setDeformationTypes();
    exprBuilder.setJointsAndCbs();

    dnac2::Vector<dnac2::RawExpression> expressions = exprBuilder.build();

    dnac2::ExpressionCalculationData ecd = ecdBuilder.build();

    dnac2::ExpressionTree expressionTree{rdfReader.get(), &memRes};

    // evaluate reverse
    expressionTree.evaluateReverse(ecd, {expressions.data(), expressions.size()});

    dnac2::Matrix<dnac2::Mesh> newSculpts = calculateSculptsForExpression(expressions[exprIndex], ecd, &memRes);

    ASSERT_EQ(newSculpts[phaseIndex].size(), rdfReader.get()->getExpressionMeshIndices(exprIndex).size());

    for (std::uint32_t vi = 0; vi < static_cast<std::uint32_t>(expectedSculpt.size()); ++vi) {
        ASSERT_ELEMENTS_NEAR(expectedSculpt[vi], newSculpts[phaseIndex][0][vi], 3, 0.05f);
    }
}

TEST_F(ReplaceExpressionCommandTest, ReplaceSculptAndJointsTargetExpressionNotExportedToRig) {
    dnac2::ReplaceExpressionCommand cmd{rdfReader.get(), &memRes};
    float vxs1[] = {14.0f, 2.0f, -2.5f, 9.0f, 0.0f};
    float vys1[] = {1.0f, 2.0f, 13.0f, 4.0f, 7.0f};
    float vzs1[] = {0.0f, 5.5f, 2.0f, 8.0f, 1.1f};

    dnac2::Vector3 t1{152.93808585f, 150.41045191f, 78.69037533f};
    dnac2::Vector3 r1{134.24840392f, 147.68845386f, -53.22412089f};
    dnac2::Vector3 s1{-19.30748307f, -96.12174402f, -77.96717524f};
    dnac2::Vector3 t2{101.74144083f, 161.01435332f, -45.74854092f};
    dnac2::Vector3 r2{-5.14709651f, 60.13055271f, 42.64271657f};
    dnac2::Vector3 s2{102.41992095f, -73.14169909f, 11.01638332f};

    dnac2::Vector<dnac2::Vector3> t{t1, t2};
    dnac2::Vector<dnac2::Vector3> r{r1, r2};
    dnac2::Vector<dnac2::Vector3> s{s1, s2};

    const std::uint16_t phaseIndex = 0;
    const std::uint16_t exprIndex = 4;
    const std::uint16_t meshIndex = 0;
    cmd.replaceSculpt(exprIndex, phaseIndex, meshIndex, {vxs1, 5u}, {vys1, 5u}, {vzs1, 5u});
    cmd.replaceJoints(exprIndex, phaseIndex, {t.data(), t.size()}, {r.data(), r.size()}, {s.data(), s.size()});

    dnac2::Vector<dnac2::fvec3> expectedSculpt{5u, {}, &memRes};

    for (std::uint32_t i = 0; i < 5u; ++i) {
        expectedSculpt[i] = {vxs1[i], vys1[i], vzs1[i]};  // -V557
    }

    cmd.run(dnaReader.get());

    dnac2::ExpressionCalculationDataBuilder ecdBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    ecdBuilder.setNeutralMeshes();
    ecdBuilder.setNeutralJoints();
    ecdBuilder.setSkinWeights();
    ecdBuilder.setSplitMaps();
    ecdBuilder.setSplitJoints();
    ecdBuilder.setJointGroups();
    dnac2::ExpressionCalculationData ecd = ecdBuilder.build();

    dnac2::ExpressionBuilder exprBuilder{rdfReader.get(), dnaReader.get(), &memRes};
    exprBuilder.setMetaData();
    exprBuilder.setMeshIndices();
    exprBuilder.setDeformationTypes();
    exprBuilder.setJointsAndCbs();

    dnac2::Vector<dnac2::RawExpression> expressions = exprBuilder.build();

    dnac2::ExpressionTree expressionTree{rdfReader.get(), &memRes};

    // evaluate reverse
    expressionTree.evaluateReverse(ecd, {expressions.data(), expressions.size()});

    dnac2::Matrix<dnac2::Mesh> newSculpts = calculateSculptsForExpression(expressions[exprIndex], ecd, &memRes);
    ASSERT_EQ(newSculpts.size(), rdfReader.get()->getExpressionMeshIndices(exprIndex).size());

    for (std::uint32_t vi = 0; vi < static_cast<std::uint32_t>(expectedSculpt.size()); ++vi) {
        ASSERT_ELEMENTS_NEAR(expectedSculpt[vi], newSculpts[phaseIndex][0][vi], 3, 0.01f);
    }
}

}  // namespace dnac2
