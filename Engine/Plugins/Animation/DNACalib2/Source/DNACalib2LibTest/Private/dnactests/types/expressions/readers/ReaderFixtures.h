// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnactests/commands/FakeDNACReader.h"
#include "dnactests/types/FakeRDFReader.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/TypeDefs.h"
#include "dnacalib/dna/DNA.h"

#include <array>
#include <cstdint>
#include <numeric>

#ifdef __clang__
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wexit-time-destructors"
#endif

namespace expressionstest {

class DNAReader : public dnac2::FakeDNACReader {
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
        jointGroupJointIndices{memRes},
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

        rawControlNames = {"control_1", "control_2", "control_3", "control_4"};

        jointIndicesPerLods = {{0, 1}};

        jointGroupLods = {{11u}};
        jointGroupValues = {{1.0f,  2.0f,  3.0f,  4.0f,  5.0f,  6.0f,  7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f,
                             13.0f, 14.0f, 15.0f, 1.0f,  2.0f,  3.0f,  4.0f, 5.0f, 6.0f, 7.0f,  8.0f,  9.0f,
                             10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 1.0f, 2.0f, 3.0f, 4.0f,  5.0f,  6.0f,  // scale
                             7.0f,  8.0f,  9.0f,  10.0f, 11.0f, 12.0f,                                        // scale
                             13.0f, 14.0f, 15.0f, 1.0f,  2.0f,  3.0f,  4.0f, 5.0f, 6.0f, 7.0f,  8.0f,  9.0f,
                             7.0f,  8.0f,  9.0f,  10.0f, 11.0f, 12.0f, 4.0f, 5.0f, 6.0f, 7.0f,  8.0f,  9.0f}};  // scale
        jointGroupInputIndices = {{1u, 2u, 4u, 5u, 10u, 11u}};
        jointGroupOutputIndices = {{0u, 1u, 3u, 4u, 5u, 6u, 8u, 11u, 13u, 14u, 15u}};
        jointGroupJointIndices = {{0u, 1u}};
        psdRowIndices = {4, 4, 5, 5, 6, 6, 6, 7, 7, 8, 8, 8, 9, 9, 9, 10, 10, 10, 11, 11, 11, 11};
        psdColumnIndices = {0, 1, 0, 2, 0, 1, 2, 1, 3, 0, 1, 3, 0, 2, 3, 1, 2, 3, 0, 1, 2, 3};
        psdValues = {0.1f, 0.2f, 0.3f, 0.3f, 0.1f, 0.2f, 0.5f, 0.6f, 0.7f,  0.8f, 1.0f,
                     0.2f, 0.8f, 0.7f, 0.3f, 0.2f, 0.5f, 0.8f, 1.0f, 0.12f, 0.5f, 0.2f};

        blendShapeChannelNames = {"expression_1", "expression_2", "expression_3", "expression_4"};
        blendShapeChannelIndices = {{0, 1, 2, 3}, {0}, {}, {}};

        bsTargetDeltaXs.clear();
        bsTargetDeltaYs.clear();
        bsTargetDeltaZs.clear();

        bsTargetDeltaXs.resize(meshNames.size());
        bsTargetDeltaYs.resize(meshNames.size());
        bsTargetDeltaZs.resize(meshNames.size());

        float deltaXsm1e1[] = {1.0f, 2.0f, 3.0f, 4.0f, 1.0f};
        float deltaYsm1e1[] = {-1.0f, 7.0f, -3.0f, 4.0f, -10.0f};
        float deltaZsm1e1[] = {1.0f, -2.0f, 3.0f, -4.0f, -1.0f};

        float deltaXsm1e2[] = {10.0f, 7.0f, 5.0f, 14.0f, 12.0f};
        float deltaYsm1e2[] = {1.0f, -13.0f, 3.0f, -4.0f, 0.5f};
        float deltaZsm1e2[] = {-1.0f, -12.0f, 6.0f, 4.0f, -4.0f};

        float deltaXsm1e3[] = {-2.0f, 8.0f, -2.0f, 4.0f};
        float deltaYsm1e3[] = {-9.0f, 3.0f, 7.0f, 0.2f};
        float deltaZsm1e3[] = {2.0f, 3.0f, 5.5f, 1.6f};

        float deltaXsm1e4[] = {16.0f, -12.0f, 2.0f, 2.4f, -1.0f};
        float deltaYsm1e4[] = {-5.0f, 3.0f, 6.9f, 8.7f, 0.45f};
        float deltaZsm1e4[] = {5.0f, -2.0f, 4.0f, -7.0f, -1.5f};

        bsTargetDeltaXs[0].resize(4);
        bsTargetDeltaYs[0].resize(4);
        bsTargetDeltaZs[0].resize(4);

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

        float deltaXsm2e1[] = {-3.0f, 4.0f, 1.0f};
        float deltaYsm2e1[] = {-1.0f, 4.0f, -1.0f};
        float deltaZsm2e1[] = {1.0f, -3.0f, 4.0f};

        bsTargetDeltaXs[1].resize(1);
        bsTargetDeltaYs[1].resize(1);
        bsTargetDeltaZs[1].resize(1);

        bsTargetDeltaXs[1][0].assign(deltaXsm2e1, deltaXsm2e1 + 3);
        bsTargetDeltaYs[1][0].assign(deltaYsm2e1, deltaYsm2e1 + 3);
        bsTargetDeltaZs[1][0].assign(deltaZsm2e1, deltaZsm2e1 + 3);

        bsTargetVertexIndices = {{{0, 1, 2, 3, 4}, {0, 1, 2, 3, 4}, {1, 2, 3, 4}, {0, 1, 2, 3, 4}}, {{0, 1, 2}}, {{}}, {{}}};

        bsChannelLODs = {4u};
        bsChannelInputOutputIndices = {0u, 1u, 2u, 3u};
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

    std::uint16_t getMaximumInfluencePerVertex(std::uint16_t /*unused*/) const override {
        return 4u;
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

    dnac2::ConstArrayView<std::uint16_t> getJointIndicesForLOD(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<std::uint16_t>{jointIndicesPerLods[0].data(), jointIndicesPerLods[0].size()};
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

    dnac2::ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<std::uint16_t>{jointGroupJointIndices[0].data(), jointGroupJointIndices[0].size()};
    }

    dnac2::ConstArrayView<float> getJointGroupValues(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<float>{jointGroupValues[0].data(), jointGroupValues[0].size()};
    }

    std::uint16_t getPSDCount() const override {
        return 8u;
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

    dnac2::ConstArrayView<std::uint16_t> getBlendShapeChannelLODs() const override {
        return {bsChannelLODs};
    }

    dnac2::ConstArrayView<std::uint16_t> getBlendShapeChannelInputIndices() const override {
        return {bsChannelInputOutputIndices};
    }

    dnac2::ConstArrayView<std::uint16_t> getBlendShapeChannelOutputIndices() const override {
        return {bsChannelInputOutputIndices};
    }

    dnac2::ConstArrayView<std::uint16_t> getBlendShapeChannelIndicesForLOD(std::uint16_t /*unused*/) const override {
        return {bsChannelInputOutputIndices};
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
    dnac2::Matrix<std::uint16_t> jointIndicesPerLods;
    dnac2::Matrix<std::uint16_t> jointGroupLods;
    dnac2::Matrix<float> jointGroupValues;
    dnac2::Matrix<std::uint16_t> jointGroupInputIndices;
    dnac2::Matrix<std::uint16_t> jointGroupOutputIndices;
    dnac2::Matrix<std::uint16_t> jointGroupJointIndices;
    std::array<std::uint16_t, 22> psdRowIndices;
    std::array<std::uint16_t, 22> psdColumnIndices;
    std::array<float, 22> psdValues;
    dnac2::Vector<dnac2::String<char>> blendShapeChannelNames;
    dnac2::Matrix<std::uint16_t> blendShapeChannelIndices;
    dnac2::Matrix<dnac2::Vector<float>> bsTargetDeltaXs;
    dnac2::Matrix<dnac2::Vector<float>> bsTargetDeltaYs;
    dnac2::Matrix<dnac2::Vector<float>> bsTargetDeltaZs;
    dnac2::Matrix<dnac2::Vector<std::uint32_t>> bsTargetVertexIndices;
    dnac2::Vector<std::uint16_t> bsChannelInputOutputIndices;
    dnac2::Vector<std::uint16_t> bsChannelLODs;
};

class RDFReader : public dnac2::FakeRDFReader {
public:
    explicit RDFReader(dnac2::MemoryResource* memRes = nullptr) :
        jointNames{memRes},
        meshNames{memRes},
        expressionNames{memRes},
        meshIndices{memRes},
        meshVertexCount{memRes},
        meshMaximumInfluencePerVertex{memRes},
        deformationTypes{memRes},
        jointIndicesAffectedByExpression{memRes},
        bsChannelIndices{memRes},
        jointIndicesPerLOD{memRes} {

        jointNames = {"joint_1", "joint_2"};
        meshNames = {"mesh_1", "mesh_2", "mesh_3", "mesh_4"};
        jointHierarchy = {0, 0};
        expressionNames = {"expression_1", "expression_2", "expression_3", "expression_4"};
        meshIndices = {{0u, 2u}, {0u}, {0u, 2u, 3u}, {0u}};
        meshVertexCount = {5u, 3u, 5u, 2u};
        meshMaximumInfluencePerVertex = {4u, 4u, 4u, 4u};
        deformationTypes = {{dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::BlendShapesOnly},
                            {dnac2::DeformationType::JointsAndBlendShapes},
                            {dnac2::DeformationType::JointsAndBlendShapes,
                             dnac2::DeformationType::BlendShapesOnly,
                             dnac2::DeformationType::JointsOnly},
                            {dnac2::DeformationType::JointsAndBlendShapes}};
        controlIndices = {0u, 1u, 5u, 11u};
        controlNames = {"control_1", "control_2", "control_3", "control_4"};
        expressionTypes = {dnac2::ExpressionType::Split,
                           dnac2::ExpressionType::Split,
                           dnac2::ExpressionType::Corrective,
                           dnac2::ExpressionType::Corrective};
        phaseCounts = {1u, 1u, 1u, 1u};
        divideFunctionSourceIndices = {2u, 2u};
        jointIndicesAffectedByExpression = {{0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}};
        bsChannelIndices = {0u, 1u, 2u, 3u};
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
        return 8u;
    }

    std::uint16_t getJointCount() const override {
        return static_cast<std::uint16_t>(jointHierarchy.size());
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

    std::uint16_t getMeshMaximumInfluencePerVertex(std::uint16_t meshIndex) const override {
        if (meshIndex < getMeshCount()) {
            return meshMaximumInfluencePerVertex[meshIndex];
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

    std::uint16_t getExpressionCount() const override {
        return static_cast<std::uint16_t>(expressionNames.size());
    }

    std::uint16_t getExpressionControlIndex(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return controlIndices[expressionIndex];
        }
        return {};
    }

    bool getExpressionExportedToRig(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return true;
        }
        return {};
    }

    rdf::StringView getExpressionName(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return {expressionNames[expressionIndex].data(), expressionNames[expressionIndex].size()};
        }
        return {};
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

    dnac2::ExpressionType getExpressionType(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return expressionTypes[expressionIndex];
        }
        return {};
    }

    std::uint16_t getExpressionPhaseCount(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return phaseCounts[expressionIndex];
        }
        return {};
    }

    std::uint16_t getSplitExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex) const override {
        assert(functionIndex < divideFunctionSourceIndices.size());
        return divideFunctionSourceIndices[functionIndex];
    }

    rdf::ConstArrayView<std::uint16_t> getJointIndicesAffectedByExpression(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return {jointIndicesAffectedByExpression[expressionIndex].data(),
                    jointIndicesAffectedByExpression[expressionIndex].size()};
        }
        return {};
    }

    rdf::ConstArrayView<std::uint16_t> getLODBlendShapeChannelIndices(std::uint16_t /*unused*/) const override {
        return {bsChannelIndices};
    }

private:
    dnac2::Vector<dnac2::String<char>> jointNames;
    dnac2::Vector<dnac2::String<char>> meshNames;
    std::array<std::uint16_t, 2> jointHierarchy;
    dnac2::Vector<dnac2::String<char>> expressionNames;
    dnac2::Matrix<std::uint16_t> meshIndices;
    dnac2::Vector<std::uint32_t> meshVertexCount;
    dnac2::Vector<std::uint16_t> meshMaximumInfluencePerVertex;
    dnac2::Matrix<dnac2::DeformationType> deformationTypes;
    std::array<std::uint16_t, 4u> controlIndices;
    std::array<dnac2::String<char>, 4u> controlNames;
    std::array<dnac2::ExpressionType, 4u> expressionTypes;
    std::array<std::uint16_t, 4u> phaseCounts;
    std::array<std::uint16_t, 2u> divideFunctionSourceIndices;
    dnac2::Matrix<std::uint16_t> jointIndicesAffectedByExpression;
    dnac2::Vector<std::uint16_t> bsChannelIndices;
    dnac2::Matrix<std::uint16_t> jointIndicesPerLOD;
};

// each expression, each joint
const dnac2::Matrix<tdm::fvec3> expectedDeltaTranslations = {{{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
                                                             {{1.0f, 7.0f, 0.0f}, {0.0f, 0.0f, 13.0f}},
                                                             {{4.0f, 10.0f, 0.0f}, {0.0f, 0.0f, 1.0f}},
                                                             {{6.0f, 12.0f, 0.0f}, {0.0f, 0.0f, 3.0f}}};
const dnac2::Matrix<tdm::fvec3> expectedDeltaRotations = {{{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
                                                          {{13.0f, 4.0f, 10.0f}, {0.0f, 4.0f, 7.0f}},
                                                          {{1.0f, 7.0f, 13.0f}, {0.0f, 7.0f, 10.0f}},
                                                          {{3.0f, 9.0f, 15.0f}, {0.0f, 9.0f, 12.0f}}};
const dnac2::Matrix<tdm::fvec3> expectedDeltaScale = {{{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},
                                                      {{1.0f, 0.0f, 7.0f}, {4.0f, 0.0f, 0.0f}},
                                                      {{4.0f, 0.0f, 10.0f}, {7.0f, 0.0f, 0.0f}},
                                                      {{6.0f, 0.0f, 12.0f}, {9.0f, 0.0f, 0.0f}}};

}  // namespace expressionstest

namespace ecdtest {

class DNAReader : public dnac2::FakeDNACReader {
public:
    explicit DNAReader(dnac2::MemoryResource* memRes = nullptr) :
        neutralJointRotations{memRes},
        neutralJointTranslations{memRes},
        skinWeightsJointIndices{memRes},
        skinWeightsValues{memRes},
        vertexPositions{memRes} {

        jointHierarchy = {0, 0};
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

        float vxs[] = {4.0f, 12.0f, 23.5f, -4.0f, 2.0f};
        float vys[] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
        float vzs[] = {11.0f, -5.5f, 22.0f, 3.0f, 6.1f};
        vertexPositions.xs.assign(vxs, vxs + 5u);
        vertexPositions.ys.assign(vys, vys + 5u);
        vertexPositions.zs.assign(vzs, vzs + 5u);

        skinWeightsValues = {{0.5f, 0.5f}, {1.0f}, {1.0f}, {}, {0.92f, 0.08f}};
        skinWeightsJointIndices = {{0u, 1u}, {0u}, {1u}, {}, {0u, 1u}};
    }

    std::uint16_t getJointCount() const override {
        return static_cast<std::uint16_t>(jointHierarchy.size());
    }

    std::uint16_t getJointParentIndex(std::uint16_t index) const override {
        return jointHierarchy[index];
    }

    dnac2::StringView getJointName(std::uint16_t /*unused*/) const override {
        return dnac2::StringView{"A", 1u};
    }

    std::uint16_t getMeshCount() const override {
        return 1U;
    }

    dnac2::StringView getMeshName(std::uint16_t /*unused*/) const override {
        return dnac2::StringView{"M", 1u};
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

    std::uint32_t getVertexPositionCount(std::uint16_t /*unused*/) const override {
        return static_cast<std::uint32_t>(vertexPositions.size());
    }

    dnac2::Vector3 getVertexPosition(std::uint16_t /*unused*/, std::uint32_t vertexIndex) const override {
        return dnac2::Vector3{vertexPositions.xs[vertexIndex], vertexPositions.ys[vertexIndex], vertexPositions.zs[vertexIndex]};
    }

    dnac2::ConstArrayView<float> getVertexPositionXs(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<float>{vertexPositions.xs};
    }

    dnac2::ConstArrayView<float> getVertexPositionYs(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<float>{vertexPositions.ys};
    }

    dnac2::ConstArrayView<float> getVertexPositionZs(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<float>{vertexPositions.zs};
    }

    std::uint32_t getSkinWeightsCount(std::uint16_t /*unused*/) const override {
        return static_cast<std::uint32_t>(skinWeightsValues.size());
    }

    dnac2::ConstArrayView<float> getSkinWeightsValues(std::uint16_t /*unused*/, std::uint32_t vertexIndex) const override {
        if (vertexIndex < getVertexPositionCount(0u)) {
            return {skinWeightsValues[vertexIndex].data(), skinWeightsValues[vertexIndex].size()};
        }
        return {};
    }

    dnac2::ConstArrayView<std::uint16_t> getSkinWeightsJointIndices(std::uint16_t /*unused*/,
                                                                    std::uint32_t vertexIndex) const override {
        if (vertexIndex < getVertexPositionCount(0u)) {
            return {skinWeightsJointIndices[vertexIndex].data(), skinWeightsJointIndices[vertexIndex].size()};
        }
        return {};
    }

private:
    std::array<std::uint16_t, 2> jointHierarchy;
    dnac2::RawVector3Vector neutralJointRotations;
    dnac2::RawVector3Vector neutralJointTranslations;
    dnac2::Matrix<std::uint16_t> skinWeightsJointIndices;
    dnac2::Matrix<float> skinWeightsValues;
    dnac2::RawVector3Vector vertexPositions;
};

class RDFReader : public dnac2::FakeRDFReader {
public:
    explicit RDFReader(dnac2::MemoryResource* memRes = nullptr) :
        meshIndices{memRes},
        deformationTypes{memRes},
        jointGroupJointIndices{memRes},
        splitMapWeights{memRes} {
        meshIndices = {{0u, 1u}, {0u}, {0u, 2u, 3u}, {0u}};
        deformationTypes = {{dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::BlendShapesOnly},
                            {dnac2::DeformationType::JointsAndBlendShapes},
                            {dnac2::DeformationType::JointsAndBlendShapes,
                             dnac2::DeformationType::JointsOnly,
                             dnac2::DeformationType::JointsOnly},
                            {dnac2::DeformationType::JointsAndBlendShapes}};
        jointGroupJointIndices = {{0u}, {0u, 1u}, {1u}};
        splitJointsJointGroupIndices = {0u, 1u};
        splitJointsMultipliers = {1.0f, 0.0f};
        splitJointsRotations = {rdf::Vector3{5.0f, 6.7f, 10.6f}, rdf::Vector3{3.6f, 0.5f, 2.0f}};
        splitMapMeshIndices = {0u, 0u};
        splitMapWeights = {{1.0f, 1.0f, 0.0f, 0.5f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f, 0.5f, 1.0f, 0.0f}};
    }

    std::uint16_t getExpressionCount() const override {
        return 4u;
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

    std::uint16_t getJointGroupCount() const override {
        return 3u;
    }

    rdf::ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t jointGroupIndex) const override {
        if (jointGroupIndex < getJointGroupCount()) {
            return {jointGroupJointIndices[jointGroupIndex].data(), jointGroupJointIndices[jointGroupIndex].size()};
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
        return 2u;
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

private:
    dnac2::Matrix<std::uint16_t> meshIndices;
    dnac2::Matrix<dnac2::DeformationType> deformationTypes;
    dnac2::Matrix<std::uint16_t> jointGroupJointIndices;
    std::array<std::uint16_t, 2> splitJointsJointGroupIndices;
    std::array<float, 2> splitJointsMultipliers;
    std::array<rdf::Vector3, 2> splitJointsRotations;
    std::array<std::uint16_t, 2> splitMapMeshIndices;
    dnac2::Matrix<float> splitMapWeights;
};
}  // namespace ecdtest

namespace rigcalculatetest {

class DNAReader : public dnac2::FakeDNACReader {
public:
    explicit DNAReader(dnac2::MemoryResource* memRes = nullptr) :
        jointNames{memRes},
        neutralJointRotations{memRes},
        neutralJointTranslations{memRes},
        meshNames{memRes},
        skinWeightsJointIndices{memRes},
        skinWeightsValues{memRes},
        vertexPositions{memRes},
        blendShapeChannelNames{memRes},
        blendShapeChannelIndices{memRes},
        bsTargetDeltaXs{memRes},
        bsTargetDeltaYs{memRes},
        bsTargetDeltaZs{memRes},
        bsTargetVertexIndices{memRes} {

        jointHierarchy = {0, 0};
        jointIndices = {0, 1};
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

        meshNames = {"mesh_1", "mesh_2"};

        vertexPositions.clear();
        vertexPositions.resize(2);
        vertexPositions[0].resize(1, dnac2::RawVector3Vector{memRes});
        vertexPositions[1].resize(1, dnac2::RawVector3Vector{memRes});
        float vxs1[] = {4.0f, 12.0f, 23.5f, -4.0f, 2.0f};
        float vys1[] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
        float vzs1[] = {11.0f, -5.5f, 22.0f, 3.0f, 6.1f};
        vertexPositions[0][0].xs.assign(vxs1, vxs1 + 5u);
        vertexPositions[0][0].ys.assign(vys1, vys1 + 5u);
        vertexPositions[0][0].zs.assign(vzs1, vzs1 + 5u);

        float vxs2[] = {1.0f, 2.0f, 3.0f, 5.0f, 6.0f};
        float vys2[] = {6.0f, 7.0f, 8.0f, 9.0f, 10.0f};
        float vzs2[] = {11.0f, 12.0f, 13.0f, 14.0f, 15.0f};

        vertexPositions[1][0].xs.assign(vxs2, vxs2 + 5u);
        vertexPositions[1][0].ys.assign(vys2, vys2 + 5u);
        vertexPositions[1][0].zs.assign(vzs2, vzs2 + 5u);

        skinWeightsValues = {{{0.5f, 0.5f}, {1.0f}, {1.0f}, {}, {0.92f, 0.08f}},
                             {{0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}}};
        skinWeightsJointIndices = {{{0u, 1u}, {0u}, {1u}, {}, {0u, 1u}}, {{0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}}};

        blendShapeChannelNames = {"neck_stretch",
                                  "neck_stretch_L",
                                  "neck_stretch_R",
                                  "mouth_stretch_left",
                                  "mouth_stretch_right",
                                  "jaw_open",
                                  "NKstretch_Jopen_cmx",
                                  "NKstretch_Jopen_cor",
                                  "NKstretch_Jopen_tgt",
                                  "NKstretch_Jopen_L",
                                  "NKstretch_Jopen_R",
                                  "mouth_stretch_cmx",
                                  "mouth_stretch_cor",
                                  "mouth_stretch_tgt",
                                  "NKstretch_Mstretch_cmx",
                                  "NKstretch_Mstretch_cor",
                                  "NKstretch_Mstretch_tgt",
                                  "NKstretch_Mstretch_L",
                                  "NKstretch_Mstretch_R",
                                  "Mstretch_Jopen_cmx",
                                  "Mstretch_Jopen_cor",
                                  "Mstretch_Jopen_tgt",
                                  "Mstretch_Jopen_L",
                                  "Mstretch_Jopen_R",
                                  "NKstretch_Mstretch_Jopen_cmx",
                                  "NKstretch_Mstretch_Jopen_cor",
                                  "NKstretch_Mstretch_Jopen_tgt",
                                  "NKstretch_Mstretch_Jopen_L",
                                  "NKstretch_Mstretch_Jopen_R"};
        blendShapeChannelIndices.resize(2);
        blendShapeChannelIndices[0].resize(29);
        std::iota(blendShapeChannelIndices[0].begin(), blendShapeChannelIndices[0].end(), static_cast<std::uint16_t>(0u));

        bsTargetDeltaXs.clear();
        bsTargetDeltaYs.clear();
        bsTargetDeltaZs.clear();

        bsTargetDeltaXs.resize(meshNames.size());
        bsTargetDeltaYs.resize(meshNames.size());
        bsTargetDeltaZs.resize(meshNames.size());

        float deltaXs[] = {1.0f, 2.0f, 3.0f, 4.0f, 1.0f};
        float deltaYs[] = {-1.0f, 7.0f, -3.0f, 4.0f, -10.0f};
        float deltaZs[] = {1.0f, -2.0f, 3.0f, -4.0f, -1.0f};

        bsTargetDeltaXs[0].resize(blendShapeChannelIndices[0].size());
        bsTargetDeltaYs[0].resize(blendShapeChannelIndices[0].size());
        bsTargetDeltaZs[0].resize(blendShapeChannelIndices[0].size());

        for (std::size_t i = 0; i < bsTargetDeltaXs[0].size(); ++i) {
            bsTargetDeltaXs[0][i].assign(deltaXs, deltaXs + 5);
            bsTargetDeltaYs[0][i].assign(deltaYs, deltaYs + 5);
            bsTargetDeltaZs[0][i].assign(deltaZs, deltaZs + 5);
        }

        bsTargetVertexIndices.resize(1);
        bsTargetVertexIndices[0].resize(blendShapeChannelIndices[0].size());
        for (std::size_t i = 0; i < bsTargetVertexIndices[0].size(); ++i) {
            bsTargetVertexIndices[0][i] = {0, 1, 2, 3, 4};
        }
    }

    std::uint16_t getLODCount() const override {
        return static_cast<std::uint16_t>(1);
    }

    std::uint16_t getJointCount() const override {
        return static_cast<std::uint16_t>(jointHierarchy.size());
    }

    std::uint16_t getJointGroupCount() const override {
        return 1u;
    }

    dnac2::ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<std::uint16_t>{jointIndices};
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
        return static_cast<std::uint32_t>(vertexPositions[meshIndex][0].size());
    }

    dnac2::Vector3 getVertexPosition(std::uint16_t meshIndex, std::uint32_t vertexIndex) const override {
        if (meshIndex >= getMeshCount()) {
            return {};
        }
        return dnac2::Vector3{vertexPositions[meshIndex][0].xs[vertexIndex],
                              vertexPositions[meshIndex][0].ys[vertexIndex],
                              vertexPositions[meshIndex][0].zs[vertexIndex]};
    }

    dnac2::ConstArrayView<float> getVertexPositionXs(std::uint16_t meshIndex) const override {
        if (meshIndex >= getMeshCount()) {
            return {};
        }
        return dnac2::ConstArrayView<float>{vertexPositions[meshIndex][0].xs};
    }

    dnac2::ConstArrayView<float> getVertexPositionYs(std::uint16_t meshIndex) const override {
        if (meshIndex >= getMeshCount()) {
            return {};
        }
        return dnac2::ConstArrayView<float>{vertexPositions[meshIndex][0].ys};
    }

    dnac2::ConstArrayView<float> getVertexPositionZs(std::uint16_t meshIndex) const override {
        if (meshIndex >= getMeshCount()) {
            return {};
        }
        return dnac2::ConstArrayView<float>{vertexPositions[meshIndex][0].zs};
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
    std::array<std::uint16_t, 2> jointIndices;
    dnac2::Vector<dnac2::String<char>> jointNames;
    dnac2::RawVector3Vector neutralJointRotations;
    dnac2::RawVector3Vector neutralJointTranslations;
    dnac2::Vector<dnac2::String<char>> meshNames;
    dnac2::Matrix<dnac2::Vector<std::uint16_t>> skinWeightsJointIndices;
    dnac2::Matrix<dnac2::Vector<float>> skinWeightsValues;
    dnac2::Matrix<dnac2::RawVector3Vector> vertexPositions;
    dnac2::Vector<dnac2::String<char>> blendShapeChannelNames;
    dnac2::Matrix<std::uint16_t> blendShapeChannelIndices;
    dnac2::Matrix<dnac2::Vector<float>> bsTargetDeltaXs;
    dnac2::Matrix<dnac2::Vector<float>> bsTargetDeltaYs;
    dnac2::Matrix<dnac2::Vector<float>> bsTargetDeltaZs;
    dnac2::Matrix<dnac2::Vector<std::uint32_t>> bsTargetVertexIndices;
};

class RDFReader : public dnac2::FakeRDFReader {
public:
    explicit RDFReader(dnac2::MemoryResource* memRes = nullptr) :
        jointNames{memRes},
        meshNames{memRes},
        expressionNames{memRes},
        meshIndices{memRes},
        deformationTypes{memRes},
        expressionTypes{memRes},
        phaseCounts{memRes},
        expressionFunctionTypes{memRes},
        expressionExportedToRig(memRes),
        psdDefinitionNames{memRes},
        psdDefinitionLayers{memRes},
        psdDefinitionExpressionIndices{memRes},
        expressionFunctionIndices{memRes},
        divideFunctionSourceIndices{memRes},
        divideExpressionSplitMapIndices{memRes},
        divideExpressionSplitJointsIndices{memRes},
        subtractFunctionTargetIndices{memRes},
        subtractFunctionComplexIndices{memRes},
        subtractFunctionTargetMultipliers{memRes},
        subtractFunctionComplexMultipliers{memRes},
        complexFunctionIndices{memRes},
        complexFunctionMultipliers{memRes},
        jointIndicesAffectedByExpression{memRes},
        jointGroupJointIndices{memRes},
        splitJointsJointGroupIndices{memRes},
        splitJointsMultipliers{memRes},
        splitJointsRotations{memRes},
        splitMapMeshIndices{memRes},
        splitMapWeights{memRes} {

        jointNames = {"joint_1", "joint_2"};
        meshNames = {"mesh_1", "mesh_2"};

        jointHierarchy = {0u, 0u};
        expressionNames = {"neck_stretch",
                           "neck_stretch_L",
                           "neck_stretch_R",
                           "mouth_stretch_left",
                           "mouth_stretch_right",
                           "jaw_open",
                           // neck_stretch + jaw_open
                           "NKstretch_Jopen_cmx",
                           "NKstretch_Jopen_cor",
                           "NKstretch_Jopen_tgt",
                           "NKstretch_Jopen_L",
                           "NKstretch_Jopen_R",
                           // mouth_stretch_left + mouth_stretch_right
                           "mouth_stretch_cmx",
                           "mouth_stretch_cor",
                           "mouth_stretch_tgt",
                           // neck_stretch + mouth_stretch_left + mouth_stretch_right
                           "NKstretch_Mstretch_cmx",
                           "NKstretch_Mstretch_cor",
                           "NKstretch_Mstretch_tgt",
                           "NKstretch_Mstretch_L",
                           "NKstretch_Mstretch_R",
                           // mouth_stretch_left + mouth_stretch_right + jaw_open
                           "Mstretch_Jopen_cmx",
                           "Mstretch_Jopen_cor",
                           "Mstretch_Jopen_tgt",
                           "Mstretch_Jopen_L",
                           "Mstretch_Jopen_R",
                           // neck_stretch + mouth_stretch_left + mouth_stretch_right + jaw_open
                           "NKstretch_Mstretch_Jopen_cmx",
                           "NKstretch_Mstretch_Jopen_cor",
                           "NKstretch_Mstretch_Jopen_tgt",
                           "NKstretch_Mstretch_Jopen_L",
                           "NKstretch_Mstretch_Jopen_R",
                           "jaw_openExtreme",
                           "jaw_openExtreme_cmx",
                           "jaw_openExtreme_cor",
                           "jaw_openExtreme_tgt"};
        meshIndices.resize(expressionNames.size(), {0u, 1u});
        meshIndices[29] = {0u, 1u};
        meshIndices[30] = {0u, 1u};
        meshIndices[31] = {0u, 1u};
        meshIndices[32] = {0u, 1u};

        meshIndices[24] = {1u, 0u};

        deformationTypes.resize(expressionNames.size(),
                                {dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::JointsOnly});
        deformationTypes[29] = {dnac2::DeformationType::JointsOnly, dnac2::DeformationType::JointsOnly};
        deformationTypes[30] = {dnac2::DeformationType::JointsOnly, dnac2::DeformationType::JointsOnly};
        deformationTypes[31] = {dnac2::DeformationType::JointsOnly, dnac2::DeformationType::JointsOnly};
        deformationTypes[32] = {dnac2::DeformationType::JointsOnly, dnac2::DeformationType::JointsOnly};

        deformationTypes[24] = {dnac2::DeformationType::JointsOnly, dnac2::DeformationType::JointsAndBlendShapes};

        expressionTypes = {
            dnac2::ExpressionType::Main,       dnac2::ExpressionType::Split,      dnac2::ExpressionType::Split,
            dnac2::ExpressionType::Main,       dnac2::ExpressionType::Main,       dnac2::ExpressionType::Main,
            dnac2::ExpressionType::Complex,    dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Target,
            dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Complex,
            dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Target,     dnac2::ExpressionType::Complex,
            dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Target,     dnac2::ExpressionType::Corrective,
            dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Complex,    dnac2::ExpressionType::Corrective,
            dnac2::ExpressionType::Target,     dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Corrective,
            dnac2::ExpressionType::Complex,    dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Target,
            dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Main,
            dnac2::ExpressionType::Complex,    dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Target};

        phaseCounts.resize(expressionNames.size(), 1u);

        expressionFunctionTypes = {dnac2::ExpressionFunctionType::NoOperation, dnac2::ExpressionFunctionType::Split,
                                   dnac2::ExpressionFunctionType::Split,       dnac2::ExpressionFunctionType::NoOperation,
                                   dnac2::ExpressionFunctionType::NoOperation, dnac2::ExpressionFunctionType::NoOperation,
                                   dnac2::ExpressionFunctionType::Sum,         dnac2::ExpressionFunctionType::Subtract,
                                   dnac2::ExpressionFunctionType::NoOperation, dnac2::ExpressionFunctionType::Split,
                                   dnac2::ExpressionFunctionType::Split,       dnac2::ExpressionFunctionType::Sum,
                                   dnac2::ExpressionFunctionType::Subtract,    dnac2::ExpressionFunctionType::NoOperation,
                                   dnac2::ExpressionFunctionType::Sum,         dnac2::ExpressionFunctionType::Subtract,
                                   dnac2::ExpressionFunctionType::NoOperation, dnac2::ExpressionFunctionType::Split,
                                   dnac2::ExpressionFunctionType::Split,       dnac2::ExpressionFunctionType::Sum,
                                   dnac2::ExpressionFunctionType::Subtract,    dnac2::ExpressionFunctionType::NoOperation,
                                   dnac2::ExpressionFunctionType::Split,       dnac2::ExpressionFunctionType::Split,
                                   dnac2::ExpressionFunctionType::Sum,         dnac2::ExpressionFunctionType::Subtract,
                                   dnac2::ExpressionFunctionType::NoOperation, dnac2::ExpressionFunctionType::Split,
                                   dnac2::ExpressionFunctionType::Split,       dnac2::ExpressionFunctionType::NoOperation,
                                   dnac2::ExpressionFunctionType::Sum,         dnac2::ExpressionFunctionType::Subtract,
                                   dnac2::ExpressionFunctionType::NoOperation};

        expressionExportedToRig = {false, true, true,  true,  true,  true,  false, false, false, true,  true,
                                   false, true, false, false, false, false, true,  true,  false, false, false,
                                   true,  true, false, false, false, true,  true,  true,  false, true,  false};

        psdDefinitionNames = {"NKstretch_Jopen",
                              "mouth_stretch",
                              "NKstretch_Mstretch",
                              "Mstretch_Jopen",
                              "NKstretch_Mstretch_Jopen"};
        psdDefinitionLayers = {1u, 1u, 2u, 2u, 3u};
        psdDefinitionExpressionIndices = {{6u, 7u, 8u}, {11u, 12u, 13u}, {14u, 15u, 16u}, {19u, 20u, 21u}, {24u, 25u, 26u}};

        const auto invalidFunctionIndex = std::numeric_limits<std::uint16_t>::max();
        expressionFunctionIndices = {invalidFunctionIndex,
                                     0u,
                                     1u,
                                     invalidFunctionIndex,
                                     invalidFunctionIndex,
                                     invalidFunctionIndex,
                                     0u,
                                     0u,
                                     invalidFunctionIndex,
                                     2u,
                                     3u,
                                     1u,
                                     1u,
                                     invalidFunctionIndex,
                                     2u,
                                     2u,
                                     invalidFunctionIndex,
                                     4u,
                                     5u,
                                     3u,
                                     3u,
                                     invalidFunctionIndex,
                                     6u,
                                     7u,
                                     4u,
                                     4u,
                                     invalidFunctionIndex,
                                     8u,
                                     9u,
                                     invalidFunctionIndex,
                                     5u,
                                     5u,
                                     invalidFunctionIndex};

        divideFunctionSourceIndices = {0u, 0u, 7u, 7u, 15u, 15u, 20u, 20u, 25u, 25u};
        divideExpressionSplitMapIndices = {0u};
        divideExpressionSplitJointsIndices = {0u};
        subtractFunctionTargetIndices = {8u, 13u, 16u, 21u, 26u, 32u};
        subtractFunctionComplexIndices = {6u, 11u, 14u, 19u, 24u, 30u};
        subtractFunctionTargetMultipliers = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
        subtractFunctionComplexMultipliers = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
        complexFunctionIndices =
            {{0u, 5u}, {3u, 4u}, {0u, 3u, 4u, 12u}, {3u, 4u, 5u, 12u}, {0u, 3u, 4u, 5u, 7u, 12u, 15u, 20u}, {29u}};
        complexFunctionMultipliers = {{1.0f, 1.0f},
                                      {1.0f, 1.0f},
                                      {1.0f, 1.0f, 1.0f, 1.0f},
                                      {1.0f, 1.0f, 1.0f, 1.0f},
                                      {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f},
                                      {1.0f}};
        jointIndicesAffectedByExpression = {
            {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u},
            {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u},
            {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}};

        jointGroupJointIndices = {{0u, 1u}};
        splitJointsJointGroupIndices = {0u, 0u};
        splitJointsMultipliers = {1.0f, 1.0f};
        splitJointsRotations = {rdf::Vector3{0.0f, 0.0f, 0.0f}, rdf::Vector3{0.0f, 0.0f, 0.0f}};
        splitMapMeshIndices = {0u};
        splitMapWeights = {{1.0f, 1.0f, 1.0f, 1.0f, 1.0f}};
    }

    std::uint16_t getExpressionCount() const override {
        return static_cast<std::uint16_t>(expressionNames.size());
    }

    std::uint16_t getJointCount() const override {
        return static_cast<std::uint16_t>(jointHierarchy.size());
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
        return 2u;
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

    std::uint32_t getMeshVertexCount(std::uint16_t /*unused*/) const override {
        return 5u;
    }

    std::uint16_t getLODCount() const override {
        return 1u;
    }

    bool getExpressionExportedToRig(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return expressionExportedToRig[expressionIndex];
        }
        return {};
    }

    rdf::StringView getExpressionName(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return {expressionNames[expressionIndex].data(), expressionNames[expressionIndex].size()};
        }
        return {};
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

    dnac2::ExpressionType getExpressionType(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return expressionTypes[expressionIndex];
        }
        return {};
    }

    std::uint16_t getExpressionPhaseCount(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return phaseCounts[expressionIndex];
        }
        return {};
    }

    dnac2::ExpressionFunctionType getExpressionFunctionType(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return expressionFunctionTypes[expressionIndex];
        }
        return {};
    }

    std::uint16_t getExpressionFunctionIndex(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return expressionFunctionIndices[expressionIndex];
        }
        return {};
    }

    rdf::ConstArrayView<std::uint16_t> getJointIndicesAffectedByExpression(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return {jointIndicesAffectedByExpression[expressionIndex].data(),
                    jointIndicesAffectedByExpression[expressionIndex].size()};
        }
        return {};
    }

    std::uint16_t getSplitExpressionFunctionCount() const override {
        return static_cast<std::uint16_t>(divideFunctionSourceIndices.size());
    }

    std::uint16_t getSplitExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex) const override {
        assert(functionIndex < divideFunctionSourceIndices.size());
        return divideFunctionSourceIndices[functionIndex];
    }

    rdf::ConstArrayView<std::uint16_t> getSplitExpressionFunctionSplitMapIndices(std::uint16_t /*unused*/) const override {
        return rdf::ConstArrayView<std::uint16_t>{divideExpressionSplitMapIndices.data(), divideExpressionSplitMapIndices.size()};
    }

    rdf::ConstArrayView<std::uint16_t> getSplitExpressionFunctionSplitJointsIndices(std::uint16_t /*unused*/) const override {
        return rdf::ConstArrayView<std::uint16_t>{divideExpressionSplitJointsIndices.data(),
                                                  divideExpressionSplitJointsIndices.size()};
    }

    std::uint16_t getSubtractExpressionFunctionCount() const override {
        return static_cast<std::uint16_t>(subtractFunctionTargetIndices.size());
    }

    std::uint16_t getSubtractExpressionFunctionMinuendExpressionIndex(std::uint16_t functionIndex) const override {
        if (functionIndex < getSubtractExpressionFunctionCount()) {
            return subtractFunctionTargetIndices[functionIndex];
        }
        return {};
    }

    std::uint16_t getSubtractExpressionFunctionSubtrahendExpressionIndex(std::uint16_t functionIndex) const override {
        if (functionIndex < getSubtractExpressionFunctionCount()) {
            return subtractFunctionComplexIndices[functionIndex];
        }
        return {};
    }

    float getSubtractExpressionFunctionMinuendMultiplier(std::uint16_t functionIndex) const override {
        if (functionIndex < getSubtractExpressionFunctionCount()) {
            return subtractFunctionTargetMultipliers[functionIndex];
        }
        return {};
    }

    float getSubtractExpressionFunctionSubtrahendMultiplier(std::uint16_t functionIndex) const override {
        if (functionIndex < getSubtractExpressionFunctionCount()) {
            return subtractFunctionComplexMultipliers[functionIndex];
        }
        return {};
    }

    std::uint16_t getSumExpressionFunctionCount() const override {
        return static_cast<std::uint16_t>(complexFunctionIndices.size());
    }

    rdf::ConstArrayView<std::uint16_t> getSumExpressionFunctionExpressionIndices(std::uint16_t functionIndex) const override {
        if (functionIndex < getSumExpressionFunctionCount()) {
            return {complexFunctionIndices[functionIndex].data(), complexFunctionIndices[functionIndex].size()};
        }
        return {};
    }

    rdf::ConstArrayView<float> getSumExpressionFunctionMultipliers(std::uint16_t functionIndex) const override {
        if (functionIndex < getSumExpressionFunctionCount()) {
            return {complexFunctionMultipliers[functionIndex].data(), complexFunctionMultipliers[functionIndex].size()};
        }
        return {};
    }

    rdf::ConstArrayView<std::uint16_t> getSumExpressionFunctionExpressionIndicesWithCorrectives(
        std::uint16_t functionIndex) const override {
        return getSumExpressionFunctionExpressionIndices(functionIndex);
    }

    rdf::ConstArrayView<float> getSumExpressionFunctionMultipliersWithCorrectives(std::uint16_t functionIndex) const override {
        return getSumExpressionFunctionMultipliers(functionIndex);
    }

    std::uint16_t getPSDDefinitionCount() const override {
        return static_cast<std::uint16_t>(psdDefinitionNames.size());
    }

    rdf::StringView getPSDDefinitionName(std::uint16_t psdDefinitionIndex) const override {
        if (psdDefinitionIndex < getPSDDefinitionCount()) {
            return {psdDefinitionNames[psdDefinitionIndex].data(), psdDefinitionNames[psdDefinitionIndex].size()};
        }
        return {};
    }

    std::uint16_t getPSDDefinitionLayer(std::uint16_t psdDefinitionIndex) const override {
        assert(psdDefinitionIndex < psdDefinitionLayers.size());
        return psdDefinitionLayers[psdDefinitionIndex];
    }

    std::uint16_t getPSDDefinitionComplexExpressionIndex(std::uint16_t psdDefinitionIndex) const override {
        if (psdDefinitionIndex < getPSDDefinitionCount()) {
            return psdDefinitionExpressionIndices[psdDefinitionIndex][0];
        }
        return {};
    }

    std::uint16_t getPSDDefinitionCorrectiveExpressionIndex(std::uint16_t psdDefinitionIndex) const override {
        if (psdDefinitionIndex < getPSDDefinitionCount()) {
            return psdDefinitionExpressionIndices[psdDefinitionIndex][1];
        }
        return {};
    }

    std::uint16_t getPSDDefinitionTargetExpressionIndex(std::uint16_t psdDefinitionIndex) const override {
        if (psdDefinitionIndex < getPSDDefinitionCount()) {
            return psdDefinitionExpressionIndices[psdDefinitionIndex][2];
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

    std::uint16_t getSplitJointsCount() const override {
        return 1u;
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
        return 1u;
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

private:
    dnac2::Vector<dnac2::String<char>> jointNames;
    dnac2::Vector<dnac2::String<char>> meshNames;
    std::array<std::uint16_t, 2> jointHierarchy;
    dnac2::Vector<dnac2::String<char>> expressionNames;
    dnac2::Matrix<std::uint16_t> meshIndices;
    dnac2::Matrix<dnac2::DeformationType> deformationTypes;
    dnac2::Vector<dnac2::ExpressionType> expressionTypes;
    dnac2::Vector<std::uint16_t> phaseCounts;
    dnac2::Vector<dnac2::ExpressionFunctionType> expressionFunctionTypes;
    dnac2::Vector<bool> expressionExportedToRig;
    dnac2::Vector<dnac2::String<char>> psdDefinitionNames;
    dnac2::Vector<std::uint16_t> psdDefinitionLayers;
    dnac2::Matrix<std::uint16_t> psdDefinitionExpressionIndices;
    dnac2::Vector<std::uint16_t> expressionFunctionIndices;
    dnac2::Vector<std::uint16_t> divideFunctionSourceIndices;
    dnac2::Vector<std::uint16_t> divideExpressionSplitMapIndices;
    dnac2::Vector<std::uint16_t> divideExpressionSplitJointsIndices;
    dnac2::Vector<std::uint16_t> subtractFunctionTargetIndices;
    dnac2::Vector<std::uint16_t> subtractFunctionComplexIndices;
    dnac2::Vector<float> subtractFunctionTargetMultipliers;
    dnac2::Vector<float> subtractFunctionComplexMultipliers;
    dnac2::Matrix<std::uint16_t> complexFunctionIndices;
    dnac2::Matrix<float> complexFunctionMultipliers;
    dnac2::Matrix<std::uint16_t> jointIndicesAffectedByExpression;
    dnac2::Matrix<std::uint16_t> jointGroupJointIndices;
    dnac2::Vector<std::uint16_t> splitJointsJointGroupIndices;
    dnac2::Vector<float> splitJointsMultipliers;
    dnac2::Vector<rdf::Vector3> splitJointsRotations;
    dnac2::Vector<std::uint16_t> splitMapMeshIndices;
    dnac2::Matrix<float> splitMapWeights;
};

}  // namespace rigcalculatetest

namespace expressionregionstest {

class DNAReader : public dnac2::FakeDNACReader {
public:
    explicit DNAReader(dnac2::MemoryResource* memRes = nullptr) :
        jointNames{memRes},
        jointGroupJointIndices{memRes},
        neutralJointRotations{memRes},
        neutralJointTranslations{memRes},
        meshNames{memRes},
        skinWeightsJointIndices{memRes},
        skinWeightsValues{memRes},
        vertexPositions{memRes},
        blendShapeChannelNames{memRes},
        blendShapeChannelIndices{memRes},
        bsTargetDeltaXs{memRes},
        bsTargetDeltaYs{memRes},
        bsTargetDeltaZs{memRes},
        bsTargetVertexIndices{memRes} {

        jointHierarchy = {0, 0, 0, 1, 1, 2, 2, 5};
        jointNames = {"joint_1", "joint_2", "joint_3", "joint_4", "joint_5", "joint_6", "joint_7", "joint_8"};
        jointGroupJointIndices = {{0, 1, 3}, {2, 5}, {4, 6, 7}};

        const auto jointCount = static_cast<std::uint16_t>(jointNames.size());
        float jtxs[] = {1.0f, 2.5f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f};
        float jtys[] = {3.0f, 4.5f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f};
        float jtzs[] = {4.0f, 8.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f};
        neutralJointTranslations.xs.assign(jtxs, jtxs + jointCount);
        neutralJointTranslations.ys.assign(jtys, jtys + jointCount);
        neutralJointTranslations.zs.assign(jtzs, jtzs + jointCount);

        float jrxs[] = {1.0f, 2.5f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f};
        float jrys[] = {3.0f, 4.5f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f};
        float jrzs[] = {4.0f, 8.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f};
        neutralJointRotations.xs.assign(jrxs, jrxs + jointCount);
        neutralJointRotations.ys.assign(jrys, jrys + jointCount);
        neutralJointRotations.zs.assign(jrzs, jrzs + jointCount);

        meshNames = {"mesh_1"};

        vertexPositions.clear();
        vertexPositions.resize(1, dnac2::RawVector3Vector{memRes});
        float vxs1[] = {4.0f, 12.0f, 23.5f, -4.0f, 2.0f};
        float vys1[] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
        float vzs1[] = {11.0f, -5.5f, 22.0f, 3.0f, 6.1f};
        vertexPositions[0].xs.assign(vxs1, vxs1 + 5u);
        vertexPositions[0].ys.assign(vys1, vys1 + 5u);
        vertexPositions[0].zs.assign(vzs1, vzs1 + 5u);

        skinWeightsValues = {{{0.5f, 0.5f}, {1.0f}, {1.0f}, {}, {0.92f, 0.08f}}};
        skinWeightsJointIndices = {{{0u, 1u}, {0u}, {1u}, {}, {0u, 1u}}};

        blendShapeChannelNames = {"neck_stretch",
                                  "neck_stretch_L",
                                  "neck_stretch_R",
                                  "mouth_stretch_left",
                                  "mouth_stretch_right",
                                  "jaw_open",
                                  "NKstretch_Jopen_cmx",
                                  "NKstretch_Jopen_cor",
                                  "NKstretch_Jopen_tgt",
                                  "NKstretch_Jopen_L",
                                  "NKstretch_Jopen_R",
                                  "mouth_stretch_cmx",
                                  "mouth_stretch_cor",
                                  "mouth_stretch_tgt",
                                  "NKstretch_Mstretch_cmx",
                                  "NKstretch_Mstretch_cor",
                                  "NKstretch_Mstretch_tgt",
                                  "NKstretch_Mstretch_L",
                                  "NKstretch_Mstretch_R",
                                  "Mstretch_Jopen_cmx",
                                  "Mstretch_Jopen_cor",
                                  "Mstretch_Jopen_tgt",
                                  "Mstretch_Jopen_L",
                                  "Mstretch_Jopen_R",
                                  "NKstretch_Mstretch_Jopen_cmx",
                                  "NKstretch_Mstretch_Jopen_cor",
                                  "NKstretch_Mstretch_Jopen_tgt",
                                  "NKstretch_Mstretch_Jopen_L",
                                  "NKstretch_Mstretch_Jopen_R"};
        blendShapeChannelIndices.resize(1);
        blendShapeChannelIndices[0].resize(29);
        std::iota(blendShapeChannelIndices[0].begin(), blendShapeChannelIndices[0].end(), static_cast<std::uint16_t>(0u));

        bsTargetDeltaXs.clear();
        bsTargetDeltaYs.clear();
        bsTargetDeltaZs.clear();

        bsTargetDeltaXs.resize(meshNames.size());
        bsTargetDeltaYs.resize(meshNames.size());
        bsTargetDeltaZs.resize(meshNames.size());

        float deltaXs[] = {1.0f, 2.0f, 3.0f, 4.0f, 1.0f};
        float deltaYs[] = {-1.0f, 7.0f, -3.0f, 4.0f, -10.0f};
        float deltaZs[] = {1.0f, -2.0f, 3.0f, -4.0f, -1.0f};

        bsTargetDeltaXs[0].resize(blendShapeChannelIndices[0].size());
        bsTargetDeltaYs[0].resize(blendShapeChannelIndices[0].size());
        bsTargetDeltaZs[0].resize(blendShapeChannelIndices[0].size());

        for (std::size_t i = 0; i < bsTargetDeltaXs[0].size(); ++i) {
            bsTargetDeltaXs[0][i].assign(deltaXs, deltaXs + 5);
            bsTargetDeltaYs[0][i].assign(deltaYs, deltaYs + 5);
            bsTargetDeltaZs[0][i].assign(deltaZs, deltaZs + 5);
        }

        bsTargetVertexIndices.resize(1);
        bsTargetVertexIndices[0].resize(blendShapeChannelIndices[0].size());
        for (std::size_t i = 0; i < bsTargetVertexIndices[0].size(); ++i) {
            bsTargetVertexIndices[0][i] = {0, 1, 2, 3, 4};
        }
    }

    std::uint16_t getLODCount() const override {
        return static_cast<std::uint16_t>(1);
    }

    std::uint16_t getJointCount() const override {
        return static_cast<std::uint16_t>(jointHierarchy.size());
    }

    std::uint16_t getJointGroupCount() const override {
        return static_cast<std::uint16_t>(jointGroupJointIndices.size());
    }

    dnac2::ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t jointGroupIndex) const override {
        if (jointGroupIndex < getJointGroupCount()) {
            return dnac2::ConstArrayView<std::uint16_t>{jointGroupJointIndices[jointGroupIndex]};
        }
        return {};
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
    std::array<std::uint16_t, 8> jointHierarchy;
    dnac2::Vector<dnac2::String<char>> jointNames;
    dnac2::Matrix<std::uint16_t> jointGroupJointIndices;
    dnac2::RawVector3Vector neutralJointRotations;
    dnac2::RawVector3Vector neutralJointTranslations;
    dnac2::Vector<dnac2::String<char>> meshNames;
    dnac2::Matrix<dnac2::Vector<std::uint16_t>> skinWeightsJointIndices;
    dnac2::Matrix<dnac2::Vector<float>> skinWeightsValues;
    dnac2::Vector<dnac2::RawVector3Vector> vertexPositions;
    dnac2::Vector<dnac2::String<char>> blendShapeChannelNames;
    dnac2::Matrix<std::uint16_t> blendShapeChannelIndices;
    dnac2::Matrix<dnac2::Vector<float>> bsTargetDeltaXs;
    dnac2::Matrix<dnac2::Vector<float>> bsTargetDeltaYs;
    dnac2::Matrix<dnac2::Vector<float>> bsTargetDeltaZs;
    dnac2::Matrix<dnac2::Vector<std::uint32_t>> bsTargetVertexIndices;
};

class RDFReader : public dnac2::FakeRDFReader {
public:
    explicit RDFReader(dnac2::MemoryResource* memRes = nullptr) :
        jointNames{memRes},
        meshNames{memRes},
        expressionNames{memRes},
        meshIndices{memRes},
        deformationTypes{memRes},
        expressionTypes{memRes},
        expressionFunctionTypes{memRes},
        expressionExportedToRig(memRes),
        psdDefinitionNames{memRes},
        psdDefinitionLayers{memRes},
        psdDefinitionExpressionIndices{memRes},
        expressionFunctionIndices{memRes},
        divideFunctionSourceIndices{memRes},
        subtractFunctionTargetIndices{memRes},
        subtractFunctionComplexIndices{memRes},
        subtractFunctionTargetMultipliers{memRes},
        subtractFunctionComplexMultipliers{memRes},
        complexFunctionIndices{memRes},
        complexFunctionMultipliers{memRes} {

        jointNames = {"joint_1", "joint_2", "joint_3", "joint_4", "joint_5", "joint_6", "joint_7", "joint_8"};
        meshNames = {"mesh_1"};
        jointHierarchy = {0, 0, 0, 1, 1, 2, 2, 5};
        expressionNames = {"neck_stretch",
                           "neck_stretch_L",
                           "neck_stretch_R",
                           "mouth_stretch_left",
                           "mouth_stretch_right",
                           "jaw_open",
                           // neck_stretch + jaw_open
                           "NKstretch_Jopen_cmx",
                           "NKstretch_Jopen_cor",
                           "NKstretch_Jopen_tgt",
                           "NKstretch_Jopen_L",
                           "NKstretch_Jopen_R",
                           // mouth_stretch_left + mouth_stretch_right
                           "mouth_stretch_cmx",
                           "mouth_stretch_cor",
                           "mouth_stretch_tgt",
                           // neck_stretch + mouth_stretch_left + mouth_stretch_right
                           "NKstretch_Mstretch_cmx",
                           "NKstretch_Mstretch_cor",
                           "NKstretch_Mstretch_tgt",
                           "NKstretch_Mstretch_L",
                           "NKstretch_Mstretch_R",
                           // mouth_stretch_left + mouth_stretch_right + jaw_open
                           "Mstretch_Jopen_cmx",
                           "Mstretch_Jopen_cor",
                           "Mstretch_Jopen_tgt",
                           "Mstretch_Jopen_L",
                           "Mstretch_Jopen_R",
                           // neck_stretch + mouth_stretch_left + mouth_stretch_right + jaw_open
                           "NKstretch_Mstretch_Jopen_cmx",
                           "NKstretch_Mstretch_Jopen_cor",
                           "NKstretch_Mstretch_Jopen_tgt",
                           "NKstretch_Mstretch_Jopen_L",
                           "NKstretch_Mstretch_Jopen_R"};
        meshIndices.resize(expressionNames.size(), {0u});
        deformationTypes.resize(expressionNames.size(), {dnac2::DeformationType::JointsAndBlendShapes});

        expressionTypes = {
            dnac2::ExpressionType::Main,       dnac2::ExpressionType::Split,      dnac2::ExpressionType::Split,
            dnac2::ExpressionType::Main,       dnac2::ExpressionType::Main,       dnac2::ExpressionType::Main,
            dnac2::ExpressionType::Complex,    dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Target,
            dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Complex,
            dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Target,     dnac2::ExpressionType::Complex,
            dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Target,     dnac2::ExpressionType::Corrective,
            dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Complex,    dnac2::ExpressionType::Corrective,
            dnac2::ExpressionType::Target,     dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Corrective,
            dnac2::ExpressionType::Complex,    dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Target,
            dnac2::ExpressionType::Corrective, dnac2::ExpressionType::Corrective};

        phaseCounts.resize(expressionNames.size(), 1u);

        expressionFunctionTypes = {dnac2::ExpressionFunctionType::NoOperation, dnac2::ExpressionFunctionType::Split,
                                   dnac2::ExpressionFunctionType::Split,       dnac2::ExpressionFunctionType::NoOperation,
                                   dnac2::ExpressionFunctionType::NoOperation, dnac2::ExpressionFunctionType::NoOperation,
                                   dnac2::ExpressionFunctionType::Sum,         dnac2::ExpressionFunctionType::Subtract,
                                   dnac2::ExpressionFunctionType::NoOperation, dnac2::ExpressionFunctionType::Split,
                                   dnac2::ExpressionFunctionType::Split,       dnac2::ExpressionFunctionType::Sum,
                                   dnac2::ExpressionFunctionType::Subtract,    dnac2::ExpressionFunctionType::NoOperation,
                                   dnac2::ExpressionFunctionType::Sum,         dnac2::ExpressionFunctionType::Subtract,
                                   dnac2::ExpressionFunctionType::NoOperation, dnac2::ExpressionFunctionType::Split,
                                   dnac2::ExpressionFunctionType::Split,       dnac2::ExpressionFunctionType::Sum,
                                   dnac2::ExpressionFunctionType::Subtract,    dnac2::ExpressionFunctionType::NoOperation,
                                   dnac2::ExpressionFunctionType::Split,       dnac2::ExpressionFunctionType::Split,
                                   dnac2::ExpressionFunctionType::Sum,         dnac2::ExpressionFunctionType::Subtract,
                                   dnac2::ExpressionFunctionType::NoOperation, dnac2::ExpressionFunctionType::Split,
                                   dnac2::ExpressionFunctionType::Split};

        expressionExportedToRig = {
            false, true,  true, true, true,  true,  false, false, false, true,  true,  false, true, false, false,
            false, false, true, true, false, false, false, true,  true,  false, false, false, true, true,
        };

        psdDefinitionNames = {"NKstretch_Jopen",
                              "mouth_stretch",
                              "NKstretch_Mstretch",
                              "Mstretch_Jopen",
                              "NKstretch_Mstretch_Jopen"};
        psdDefinitionLayers = {1u, 1u, 2u, 2u, 3u};
        psdDefinitionExpressionIndices = {{6u, 7u, 8u}, {11u, 12u, 13u}, {14u, 15u, 16u}, {19u, 20u, 21u}, {24u, 25u, 26u}};

        const auto invalidFunctionIndex = std::numeric_limits<std::uint16_t>::max();
        expressionFunctionIndices = {invalidFunctionIndex,
                                     0u,
                                     1u,
                                     invalidFunctionIndex,
                                     invalidFunctionIndex,
                                     invalidFunctionIndex,
                                     0u,
                                     0u,
                                     invalidFunctionIndex,
                                     2u,
                                     3u,
                                     1u,
                                     1u,
                                     invalidFunctionIndex,
                                     2u,
                                     2u,
                                     invalidFunctionIndex,
                                     4u,
                                     5u,
                                     3u,
                                     3u,
                                     invalidFunctionIndex,
                                     6u,
                                     7u,
                                     4u,
                                     4u,
                                     invalidFunctionIndex,
                                     8u,
                                     9u};

        divideFunctionSourceIndices = {0u, 0u, 7u, 7u, 15u, 15u, 20u, 20u, 25u, 25u};
        subtractFunctionTargetIndices = {8u, 13u, 16u, 21u, 26u};
        subtractFunctionComplexIndices = {6u, 11u, 14u, 19u, 24u};
        subtractFunctionTargetMultipliers = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
        subtractFunctionComplexMultipliers = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
        complexFunctionIndices = {{0u, 5u}, {3u, 4u}, {0u, 3u, 4u, 12u}, {3u, 4u, 5u, 12u}, {0u, 3u, 4u, 5u, 7u, 12u, 15u, 20u}};
        complexFunctionMultipliers = {{1.0f, 1.0f},
                                      {1.0f, 1.0f},
                                      {1.0f, 1.0f, 1.0f, 1.0f},
                                      {1.0f, 1.0f, 1.0f, 1.0f},
                                      {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}};
        jointIndicesAffectedByExpression = {{0, 1, 2, 3, 5},
                                            {0, 1, 3},
                                            {2, 5},
                                            {0, 1, 3},
                                            {4, 6, 7},
                                            {0, 1, 3},
                                            {0, 1, 2, 3, 5},
                                            {0, 1, 2, 3, 5},
                                            {0, 1, 2, 3, 5},
                                            {0, 1, 2, 3, 5},
                                            {0, 1, 2, 3, 5},
                                            {0, 1, 3, 4, 6, 7},
                                            {0, 1, 3, 4, 6, 7},
                                            {0, 1, 3, 4, 6, 7},
                                            {0, 1, 2, 3, 4, 5, 6, 7},
                                            {0, 1, 2, 3, 4, 5, 6, 7},
                                            {0, 1, 2, 3, 4, 5, 6, 7},
                                            {0, 1, 3, 4, 6, 7},
                                            {0, 1, 2, 3, 5},
                                            {0, 1, 3, 4, 6, 7},
                                            {0, 1, 3, 4, 6, 7},
                                            {0, 1, 3, 4, 6, 7},
                                            {0, 1, 3},
                                            {4, 6, 7},
                                            {0, 1, 2, 3, 4, 5, 6, 7},
                                            {0, 1, 2, 3, 4, 5, 6, 7},
                                            {0, 1, 2, 3, 4, 5, 6, 7},
                                            {0, 1, 2, 3, 5},
                                            {0, 1, 2, 3, 4, 5, 6, 7}};
    }

    std::uint16_t getJointCount() const override {
        return static_cast<std::uint16_t>(jointHierarchy.size());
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
        return 1u;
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

    std::uint32_t getMeshVertexCount(std::uint16_t /*unused*/) const override {
        return 5u;
    }

    std::uint16_t getLODCount() const override {
        return 1u;
    }

    std::uint16_t getExpressionCount() const override {
        return static_cast<std::uint16_t>(expressionNames.size());
    }

    bool getExpressionExportedToRig(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return expressionExportedToRig[expressionIndex];
        }
        return {};
    }

    rdf::StringView getExpressionName(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return {expressionNames[expressionIndex].data(), expressionNames[expressionIndex].size()};
        }
        return {};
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

    dnac2::ExpressionType getExpressionType(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return expressionTypes[expressionIndex];
        }
        return {};
    }

    std::uint16_t getExpressionPhaseCount(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return phaseCounts[expressionIndex];
        }
        return {};
    }

    dnac2::ExpressionFunctionType getExpressionFunctionType(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return expressionFunctionTypes[expressionIndex];
        }
        return {};
    }

    std::uint16_t getExpressionFunctionIndex(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return expressionFunctionIndices[expressionIndex];
        }
        return {};
    }

    rdf::ConstArrayView<std::uint16_t> getJointIndicesAffectedByExpression(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return {jointIndicesAffectedByExpression[expressionIndex].data(),
                    jointIndicesAffectedByExpression[expressionIndex].size()};
        }
        return {};
    }

    std::uint16_t getSplitExpressionFunctionCount() const override {
        return static_cast<std::uint16_t>(divideFunctionSourceIndices.size());
    }

    std::uint16_t getSplitExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex) const override {
        assert(functionIndex < divideFunctionSourceIndices.size());
        return divideFunctionSourceIndices[functionIndex];
    }

    std::uint16_t getSubtractExpressionFunctionCount() const override {
        return static_cast<std::uint16_t>(subtractFunctionTargetIndices.size());
    }

    std::uint16_t getSubtractExpressionFunctionMinuendExpressionIndex(std::uint16_t functionIndex) const override {
        if (functionIndex < getSubtractExpressionFunctionCount()) {
            return subtractFunctionTargetIndices[functionIndex];
        }
        return {};
    }

    std::uint16_t getSubtractExpressionFunctionSubtrahendExpressionIndex(std::uint16_t functionIndex) const override {
        if (functionIndex < getSubtractExpressionFunctionCount()) {
            return subtractFunctionComplexIndices[functionIndex];
        }
        return {};
    }

    float getSubtractExpressionFunctionMinuendMultiplier(std::uint16_t functionIndex) const override {
        if (functionIndex < getSubtractExpressionFunctionCount()) {
            return subtractFunctionTargetMultipliers[functionIndex];
        }
        return {};
    }

    float getSubtractExpressionFunctionSubtrahendMultiplier(std::uint16_t functionIndex) const override {
        if (functionIndex < getSubtractExpressionFunctionCount()) {
            return subtractFunctionComplexMultipliers[functionIndex];
        }
        return {};
    }

    std::uint16_t getSumExpressionFunctionCount() const override {
        return static_cast<std::uint16_t>(complexFunctionIndices.size());
    }

    rdf::ConstArrayView<std::uint16_t> getSumExpressionFunctionExpressionIndices(std::uint16_t functionIndex) const override {
        if (functionIndex < getSumExpressionFunctionCount()) {
            return {complexFunctionIndices[functionIndex].data(), complexFunctionIndices[functionIndex].size()};
        }
        return {};
    }

    rdf::ConstArrayView<float> getSumExpressionFunctionMultipliers(std::uint16_t functionIndex) const override {
        if (functionIndex < getSumExpressionFunctionCount()) {
            return {complexFunctionMultipliers[functionIndex].data(), complexFunctionMultipliers[functionIndex].size()};
        }
        return {};
    }

    rdf::ConstArrayView<std::uint16_t> getSumExpressionFunctionExpressionIndicesWithCorrectives(
        std::uint16_t functionIndex) const override {
        return getSumExpressionFunctionExpressionIndices(functionIndex);
    }

    rdf::ConstArrayView<float> getSumExpressionFunctionMultipliersWithCorrectives(std::uint16_t functionIndex) const override {
        return getSumExpressionFunctionMultipliers(functionIndex);
    }

    std::uint16_t getPSDDefinitionCount() const override {
        return static_cast<std::uint16_t>(psdDefinitionNames.size());
    }

    rdf::StringView getPSDDefinitionName(std::uint16_t psdDefinitionIndex) const override {
        if (psdDefinitionIndex < getPSDDefinitionCount()) {
            return {psdDefinitionNames[psdDefinitionIndex].data(), psdDefinitionNames[psdDefinitionIndex].size()};
        }
        return {};
    }

    std::uint16_t getPSDDefinitionLayer(std::uint16_t psdDefinitionIndex) const override {
        assert(psdDefinitionIndex < psdDefinitionLayers.size());
        return psdDefinitionLayers[psdDefinitionIndex];
    }

    std::uint16_t getPSDDefinitionComplexExpressionIndex(std::uint16_t psdDefinitionIndex) const override {
        if (psdDefinitionIndex < getPSDDefinitionCount()) {
            return psdDefinitionExpressionIndices[psdDefinitionIndex][0];
        }
        return {};
    }

    std::uint16_t getPSDDefinitionCorrectiveExpressionIndex(std::uint16_t psdDefinitionIndex) const override {
        if (psdDefinitionIndex < getPSDDefinitionCount()) {
            return psdDefinitionExpressionIndices[psdDefinitionIndex][1];
        }
        return {};
    }

    std::uint16_t getPSDDefinitionTargetExpressionIndex(std::uint16_t psdDefinitionIndex) const override {
        if (psdDefinitionIndex < getPSDDefinitionCount()) {
            return psdDefinitionExpressionIndices[psdDefinitionIndex][2];
        }
        return {};
    }

private:
    dnac2::Vector<dnac2::String<char>> jointNames;
    dnac2::Vector<dnac2::String<char>> meshNames;
    std::array<std::uint16_t, 8> jointHierarchy;
    dnac2::Vector<dnac2::String<char>> expressionNames;
    dnac2::Matrix<std::uint16_t> meshIndices;
    dnac2::Matrix<dnac2::DeformationType> deformationTypes;
    dnac2::Vector<dnac2::ExpressionType> expressionTypes;
    dnac2::Vector<std::uint16_t> phaseCounts;
    dnac2::Vector<dnac2::ExpressionFunctionType> expressionFunctionTypes;
    dnac2::Vector<bool> expressionExportedToRig;
    dnac2::Vector<dnac2::String<char>> psdDefinitionNames;
    dnac2::Vector<std::uint16_t> psdDefinitionLayers;
    dnac2::Matrix<std::uint16_t> psdDefinitionExpressionIndices;
    dnac2::Vector<std::uint16_t> expressionFunctionIndices;
    dnac2::Vector<std::uint16_t> divideFunctionSourceIndices;
    dnac2::Vector<std::uint16_t> subtractFunctionTargetIndices;
    dnac2::Vector<std::uint16_t> subtractFunctionComplexIndices;
    dnac2::Vector<float> subtractFunctionTargetMultipliers;
    dnac2::Vector<float> subtractFunctionComplexMultipliers;
    dnac2::Matrix<std::uint16_t> complexFunctionIndices;
    dnac2::Matrix<float> complexFunctionMultipliers;
    dnac2::Matrix<std::uint16_t> jointIndicesAffectedByExpression;
};

}  // namespace expressionregionstest

namespace invalidrigtest {

class NoBlendshapesDNAReader : public dnac2::FakeDNACReader {
public:
    explicit NoBlendshapesDNAReader(dnac2::MemoryResource* memRes = nullptr) :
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
        jointGroupJointIndices{memRes} {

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

        rawControlNames = {"control_1", "control_2", "control_3", "control_4"};

        jointIndicesPerLods = {{0, 1}};

        jointGroupLods = {{11u}};
        jointGroupValues = {{1.0f,  2.0f,  3.0f,  4.0f,  5.0f,  6.0f,  7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f,
                             13.0f, 14.0f, 15.0f, 1.0f,  2.0f,  3.0f,  4.0f, 5.0f, 6.0f, 7.0f,  8.0f,  9.0f,
                             10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 1.0f, 2.0f, 3.0f, 4.0f,  5.0f,  6.0f,  // scale
                             7.0f,  8.0f,  9.0f,  10.0f, 11.0f, 12.0f,                                        // scale
                             13.0f, 14.0f, 15.0f, 1.0f,  2.0f,  3.0f,  4.0f, 5.0f, 6.0f, 7.0f,  8.0f,  9.0f,
                             7.0f,  8.0f,  9.0f,  10.0f, 11.0f, 12.0f, 4.0f, 5.0f, 6.0f, 7.0f,  8.0f,  9.0f}};  // scale
        jointGroupInputIndices = {{1u, 2u, 4u, 5u, 10u, 11u}};
        jointGroupOutputIndices = {{0u, 1u, 3u, 4u, 5u, 6u, 8u, 11u, 13u, 14u, 15u}};
        jointGroupJointIndices = {{0u, 1u}};
        psdRowIndices = {4, 4, 5, 5, 6, 6, 6, 7, 7, 8, 8, 8, 9, 9, 9, 10, 10, 10, 11, 11, 11, 11};
        psdColumnIndices = {0, 1, 0, 2, 0, 1, 2, 1, 3, 0, 1, 3, 0, 2, 3, 1, 2, 3, 0, 1, 2, 3};
        psdValues = {0.1f, 0.2f, 0.3f, 0.3f, 0.1f, 0.2f, 0.5f, 0.6f, 0.7f,  0.8f, 1.0f,
                     0.2f, 0.8f, 0.7f, 0.3f, 0.2f, 0.5f, 0.8f, 1.0f, 0.12f, 0.5f, 0.2f};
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

    std::uint16_t getMaximumInfluencePerVertex(std::uint16_t /*unused*/) const override {
        return 4u;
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

    dnac2::ConstArrayView<std::uint16_t> getJointIndicesForLOD(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<std::uint16_t>{jointIndicesPerLods[0].data(), jointIndicesPerLods[0].size()};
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

    dnac2::ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<std::uint16_t>{jointGroupJointIndices[0].data(), jointGroupJointIndices[0].size()};
    }

    dnac2::ConstArrayView<float> getJointGroupValues(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<float>{jointGroupValues[0].data(), jointGroupValues[0].size()};
    }

    std::uint16_t getPSDCount() const override {
        return 8u;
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

    std::uint16_t getBlendShapeTargetCount(std::uint16_t /*unused*/) const override {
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
    dnac2::Matrix<std::uint16_t> jointIndicesPerLods;
    dnac2::Matrix<std::uint16_t> jointGroupLods;
    dnac2::Matrix<float> jointGroupValues;
    dnac2::Matrix<std::uint16_t> jointGroupInputIndices;
    dnac2::Matrix<std::uint16_t> jointGroupOutputIndices;
    dnac2::Matrix<std::uint16_t> jointGroupJointIndices;
    std::array<std::uint16_t, 22> psdRowIndices;
    std::array<std::uint16_t, 22> psdColumnIndices;
    std::array<float, 22> psdValues;
};

class BlendshapesRDFReader : public dnac2::FakeRDFReader {
public:
    explicit BlendshapesRDFReader(dnac2::MemoryResource* memRes = nullptr) :
        jointNames{memRes},
        meshNames{memRes},
        expressionNames{memRes},
        meshIndices{memRes},
        meshVertexCount{memRes},
        deformationTypes{memRes},
        jointIndicesAffectedByExpression{memRes},
        bsChannelIndices{memRes},
        jointIndicesPerLOD{memRes} {
        jointHierarchy = {0, 0};
        jointNames = {"joint_1", "joint_2"};
        meshNames = {"mesh_1", "mesh_2", "mesh_3", "mesh_4"};
        expressionNames = {"expression_1", "expression_2", "expression_3", "expression_4"};
        meshIndices = {{0u, 2u}, {0u}, {0u, 2u, 3u}, {0u}};
        meshVertexCount = {5u, 3u, 5u, 2u};
        deformationTypes = {{dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::BlendShapesOnly},
                            {dnac2::DeformationType::JointsAndBlendShapes},
                            {dnac2::DeformationType::JointsAndBlendShapes,
                             dnac2::DeformationType::BlendShapesOnly,
                             dnac2::DeformationType::JointsOnly},
                            {dnac2::DeformationType::JointsAndBlendShapes}};
        controlIndices = {0u, 1u, 5u, 11u};
        controlNames = {"control_1", "control_2", "control_3", "control_4"};
        expressionTypes = {dnac2::ExpressionType::Split,
                           dnac2::ExpressionType::Split,
                           dnac2::ExpressionType::Corrective,
                           dnac2::ExpressionType::Corrective};
        phaseCounts = {1u, 1u, 1u, 1u};
        divideFunctionSourceIndices = {2u, 2u};
        jointIndicesAffectedByExpression = {{0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}};
        bsChannelIndices = {0u, 1u, 2u, 3u};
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
        return 8u;
    }

    std::uint16_t getJointCount() const override {
        return static_cast<std::uint16_t>(jointHierarchy.size());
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

    std::uint16_t getMeshMaximumInfluencePerVertex(std::uint16_t /*unused*/) const override {
        return 4u;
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

    std::uint16_t getExpressionCount() const override {
        return static_cast<std::uint16_t>(expressionNames.size());
    }

    std::uint16_t getExpressionControlIndex(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return controlIndices[expressionIndex];
        }
        return {};
    }

    bool getExpressionExportedToRig(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return true;
        }
        return {};
    }

    rdf::StringView getExpressionName(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return {expressionNames[expressionIndex].data(), expressionNames[expressionIndex].size()};
        }
        return {};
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

    dnac2::ExpressionType getExpressionType(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return expressionTypes[expressionIndex];
        }
        return {};
    }

    std::uint16_t getExpressionPhaseCount(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return phaseCounts[expressionIndex];
        }
        return {};
    }

    std::uint16_t getSplitExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex) const override {
        assert(functionIndex < divideFunctionSourceIndices.size());
        return divideFunctionSourceIndices[functionIndex];
    }

    rdf::ConstArrayView<std::uint16_t> getJointIndicesAffectedByExpression(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return {jointIndicesAffectedByExpression[expressionIndex].data(),
                    jointIndicesAffectedByExpression[expressionIndex].size()};
        }
        return {};
    }

    rdf::ConstArrayView<std::uint16_t> getLODBlendShapeChannelIndices(std::uint16_t /*unused*/) const override {
        return {bsChannelIndices};
    }

private:
    std::array<std::uint16_t, 2> jointHierarchy;
    dnac2::Vector<dnac2::String<char>> jointNames;
    dnac2::Vector<dnac2::String<char>> meshNames;
    dnac2::Vector<dnac2::String<char>> expressionNames;
    dnac2::Matrix<std::uint16_t> meshIndices;
    dnac2::Vector<std::uint32_t> meshVertexCount;
    dnac2::Matrix<dnac2::DeformationType> deformationTypes;
    std::array<std::uint16_t, 4u> controlIndices;
    std::array<dnac2::String<char>, 4u> controlNames;
    std::array<dnac2::ExpressionType, 4u> expressionTypes;
    std::array<std::uint16_t, 4u> phaseCounts;
    std::array<std::uint16_t, 2u> divideFunctionSourceIndices;
    dnac2::Matrix<std::uint16_t> jointIndicesAffectedByExpression;
    dnac2::Vector<std::uint16_t> bsChannelIndices;
    dnac2::Matrix<std::uint16_t> jointIndicesPerLOD;
};

class BlendshapesRDFReaderDifferentChannelsPerLOD : public dnac2::FakeRDFReader {
public:
    explicit BlendshapesRDFReaderDifferentChannelsPerLOD(dnac2::MemoryResource* memRes = nullptr) :
        jointNames{memRes},
        meshNames{memRes},
        expressionNames{memRes},
        meshIndices{memRes},
        meshVertexCount{memRes},
        deformationTypes{memRes},
        jointIndicesAffectedByExpression{memRes},
        bsChannelIndices{memRes},
        jointIndicesPerLOD{memRes} {

        jointHierarchy = {0, 0};
        jointNames = {"joint_1", "joint_2"};
        meshNames = {"mesh_1", "mesh_2", "mesh_3", "mesh_4"};
        expressionNames = {"expression_1", "expression_2", "expression_3", "expression_4"};
        meshIndices = {{0u, 2u}, {0u}, {0u, 2u, 3u}, {0u}};
        meshVertexCount = {5u, 3u, 5u, 2u};
        deformationTypes = {{dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::BlendShapesOnly},
                            {dnac2::DeformationType::JointsAndBlendShapes},
                            {dnac2::DeformationType::JointsAndBlendShapes,
                             dnac2::DeformationType::BlendShapesOnly,
                             dnac2::DeformationType::JointsOnly},
                            {dnac2::DeformationType::JointsAndBlendShapes}};
        controlIndices = {0u, 1u, 5u, 11u};
        controlNames = {"control_1", "control_2", "control_3", "control_4"};
        expressionTypes = {dnac2::ExpressionType::Split,
                           dnac2::ExpressionType::Split,
                           dnac2::ExpressionType::Corrective,
                           dnac2::ExpressionType::Corrective};
        phaseCounts = {1u, 1u, 1u, 1u};
        divideFunctionSourceIndices = {2u, 2u};
        jointIndicesAffectedByExpression = {{0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}};
        bsChannelIndices = {1u, 2u, 3u, 4u};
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
        return 8u;
    }

    std::uint16_t getJointCount() const override {
        return static_cast<std::uint16_t>(jointHierarchy.size());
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

    std::uint16_t getMeshMaximumInfluencePerVertex(std::uint16_t /*unused*/) const override {
        return 4u;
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

    std::uint16_t getExpressionCount() const override {
        return static_cast<std::uint16_t>(expressionNames.size());
    }

    std::uint16_t getExpressionControlIndex(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return controlIndices[expressionIndex];
        }
        return {};
    }

    bool getExpressionExportedToRig(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return true;
        }
        return {};
    }

    rdf::StringView getExpressionName(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return {expressionNames[expressionIndex].data(), expressionNames[expressionIndex].size()};
        }
        return {};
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

    dnac2::ExpressionType getExpressionType(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return expressionTypes[expressionIndex];
        }
        return {};
    }

    std::uint16_t getExpressionPhaseCount(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return phaseCounts[expressionIndex];
        }
        return {};
    }

    std::uint16_t getSplitExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex) const override {
        assert(functionIndex < divideFunctionSourceIndices.size());
        return divideFunctionSourceIndices[functionIndex];
    }

    rdf::ConstArrayView<std::uint16_t> getJointIndicesAffectedByExpression(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return {jointIndicesAffectedByExpression[expressionIndex].data(),
                    jointIndicesAffectedByExpression[expressionIndex].size()};
        }
        return {};
    }

    rdf::ConstArrayView<std::uint16_t> getLODBlendShapeChannelIndices(std::uint16_t /*unused*/) const override {
        return {bsChannelIndices};
    }

private:
    std::array<std::uint16_t, 2> jointHierarchy;
    dnac2::Vector<dnac2::String<char>> jointNames;
    dnac2::Vector<dnac2::String<char>> meshNames;
    dnac2::Vector<dnac2::String<char>> expressionNames;
    dnac2::Matrix<std::uint16_t> meshIndices;
    dnac2::Vector<std::uint32_t> meshVertexCount;
    dnac2::Matrix<dnac2::DeformationType> deformationTypes;
    std::array<std::uint16_t, 4u> controlIndices;
    std::array<dnac2::String<char>, 4u> controlNames;
    std::array<dnac2::ExpressionType, 4u> expressionTypes;
    std::array<std::uint16_t, 4u> phaseCounts;
    std::array<std::uint16_t, 2u> divideFunctionSourceIndices;
    dnac2::Matrix<std::uint16_t> jointIndicesAffectedByExpression;
    dnac2::Vector<std::uint16_t> bsChannelIndices;
    dnac2::Matrix<std::uint16_t> jointIndicesPerLOD;
};

class BlendshapesDNAReader : public dnac2::FakeDNACReader {
public:
    explicit BlendshapesDNAReader(dnac2::MemoryResource* memRes = nullptr) :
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
        jointGroupJointIndices{memRes},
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

        rawControlNames = {"control_1", "control_2", "control_3", "control_4"};

        jointIndicesPerLods = {{0, 1}};

        jointGroupLods = {{11u}};
        jointGroupValues = {{1.0f,  2.0f,  3.0f,  4.0f,  5.0f,  6.0f,  7.0f, 8.0f, 9.0f, 10.0f, 11.0f, 12.0f,
                             13.0f, 14.0f, 15.0f, 1.0f,  2.0f,  3.0f,  4.0f, 5.0f, 6.0f, 7.0f,  8.0f,  9.0f,
                             10.0f, 11.0f, 12.0f, 13.0f, 14.0f, 15.0f, 1.0f, 2.0f, 3.0f, 4.0f,  5.0f,  6.0f,  // scale
                             7.0f,  8.0f,  9.0f,  10.0f, 11.0f, 12.0f,                                        // scale
                             13.0f, 14.0f, 15.0f, 1.0f,  2.0f,  3.0f,  4.0f, 5.0f, 6.0f, 7.0f,  8.0f,  9.0f,
                             7.0f,  8.0f,  9.0f,  10.0f, 11.0f, 12.0f, 4.0f, 5.0f, 6.0f, 7.0f,  8.0f,  9.0f}};  // scale
        jointGroupInputIndices = {{1u, 2u, 4u, 5u, 10u, 11u}};
        jointGroupOutputIndices = {{0u, 1u, 3u, 4u, 5u, 6u, 8u, 11u, 13u, 14u, 15u}};
        jointGroupJointIndices = {{0u, 1u}};
        psdRowIndices = {4, 4, 5, 5, 6, 6, 6, 7, 7, 8, 8, 8, 9, 9, 9, 10, 10, 10, 11, 11, 11, 11};
        psdColumnIndices = {0, 1, 0, 2, 0, 1, 2, 1, 3, 0, 1, 3, 0, 2, 3, 1, 2, 3, 0, 1, 2, 3};
        psdValues = {0.1f, 0.2f, 0.3f, 0.3f, 0.1f, 0.2f, 0.5f, 0.6f, 0.7f,  0.8f, 1.0f,
                     0.2f, 0.8f, 0.7f, 0.3f, 0.2f, 0.5f, 0.8f, 1.0f, 0.12f, 0.5f, 0.2f};

        blendShapeChannelNames = {"expression_1", "expression_2", "expression_3", "expression_4"};
        blendShapeChannelIndices = {{0, 1, 2, 3}, {0}, {}, {}};

        bsTargetDeltaXs.clear();
        bsTargetDeltaYs.clear();
        bsTargetDeltaZs.clear();

        bsTargetDeltaXs.resize(meshNames.size());
        bsTargetDeltaYs.resize(meshNames.size());
        bsTargetDeltaZs.resize(meshNames.size());

        float deltaXsm1e1[] = {1.0f, 2.0f, 3.0f, 4.0f, 1.0f};
        float deltaYsm1e1[] = {-1.0f, 7.0f, -3.0f, 4.0f, -10.0f};
        float deltaZsm1e1[] = {1.0f, -2.0f, 3.0f, -4.0f, -1.0f};

        float deltaXsm1e2[] = {10.0f, 7.0f, 5.0f, 14.0f, 12.0f};
        float deltaYsm1e2[] = {1.0f, -13.0f, 3.0f, -4.0f, 0.5f};
        float deltaZsm1e2[] = {-1.0f, -12.0f, 6.0f, 4.0f, -4.0f};

        float deltaXsm1e3[] = {-2.0f, 8.0f, -2.0f, 4.0f};
        float deltaYsm1e3[] = {-9.0f, 3.0f, 7.0f, 0.2f};
        float deltaZsm1e3[] = {2.0f, 3.0f, 5.5f, 1.6f};

        float deltaXsm1e4[] = {16.0f, -12.0f, 2.0f, 2.4f, -1.0f};
        float deltaYsm1e4[] = {-5.0f, 3.0f, 6.9f, 8.7f, 0.45f};
        float deltaZsm1e4[] = {5.0f, -2.0f, 4.0f, -7.0f, -1.5f};

        bsTargetDeltaXs[0].resize(4);
        bsTargetDeltaYs[0].resize(4);
        bsTargetDeltaZs[0].resize(4);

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

        float deltaXsm2e1[] = {-3.0f, 4.0f, 1.0f};
        float deltaYsm2e1[] = {-1.0f, 4.0f, -1.0f};
        float deltaZsm2e1[] = {1.0f, -3.0f, 4.0f};

        bsTargetDeltaXs[1].resize(1);
        bsTargetDeltaYs[1].resize(1);
        bsTargetDeltaZs[1].resize(1);

        bsTargetDeltaXs[1][0].assign(deltaXsm2e1, deltaXsm2e1 + 3);
        bsTargetDeltaYs[1][0].assign(deltaYsm2e1, deltaYsm2e1 + 3);
        bsTargetDeltaZs[1][0].assign(deltaZsm2e1, deltaZsm2e1 + 3);

        bsTargetVertexIndices = {{{0, 1, 2, 3, 4}, {0, 1, 2, 3, 4}, {1, 2, 3, 4}, {0, 1, 2, 3, 4}}, {{0, 1, 2}}, {{}}, {{}}};

        bsChannelLODs = {4u};
        bsChannelInputOutputIndices = {0u, 1u, 2u, 3u};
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

    std::uint16_t getMaximumInfluencePerVertex(std::uint16_t /*unused*/) const override {
        return 4u;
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

    dnac2::ConstArrayView<std::uint16_t> getJointIndicesForLOD(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<std::uint16_t>{jointIndicesPerLods[0].data(), jointIndicesPerLods[0].size()};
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

    dnac2::ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<std::uint16_t>{jointGroupJointIndices[0].data(), jointGroupJointIndices[0].size()};
    }

    dnac2::ConstArrayView<float> getJointGroupValues(std::uint16_t /*unused*/) const override {
        return dnac2::ConstArrayView<float>{jointGroupValues[0].data(), jointGroupValues[0].size()};
    }

    std::uint16_t getPSDCount() const override {
        return 8u;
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

    dnac2::ConstArrayView<std::uint16_t> getBlendShapeChannelLODs() const override {
        return {bsChannelLODs};
    }

    dnac2::ConstArrayView<std::uint16_t> getBlendShapeChannelInputIndices() const override {
        return {bsChannelInputOutputIndices};
    }

    dnac2::ConstArrayView<std::uint16_t> getBlendShapeChannelOutputIndices() const override {
        return {bsChannelInputOutputIndices};
    }

    dnac2::ConstArrayView<std::uint16_t> getBlendShapeChannelIndicesForLOD(std::uint16_t /*unused*/) const override {
        return {bsChannelInputOutputIndices};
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
    dnac2::Matrix<std::uint16_t> jointIndicesPerLods;
    dnac2::Matrix<std::uint16_t> jointGroupLods;
    dnac2::Matrix<float> jointGroupValues;
    dnac2::Matrix<std::uint16_t> jointGroupInputIndices;
    dnac2::Matrix<std::uint16_t> jointGroupOutputIndices;
    dnac2::Matrix<std::uint16_t> jointGroupJointIndices;
    std::array<std::uint16_t, 22> psdRowIndices;
    std::array<std::uint16_t, 22> psdColumnIndices;
    std::array<float, 22> psdValues;
    dnac2::Vector<dnac2::String<char>> blendShapeChannelNames;
    dnac2::Matrix<std::uint16_t> blendShapeChannelIndices;
    dnac2::Matrix<dnac2::Vector<float>> bsTargetDeltaXs;
    dnac2::Matrix<dnac2::Vector<float>> bsTargetDeltaYs;
    dnac2::Matrix<dnac2::Vector<float>> bsTargetDeltaZs;
    dnac2::Matrix<dnac2::Vector<std::uint32_t>> bsTargetVertexIndices;
    dnac2::Vector<std::uint16_t> bsChannelInputOutputIndices;
    dnac2::Vector<std::uint16_t> bsChannelLODs;
};

class NoBlendshapesRDFReader : public dnac2::FakeRDFReader {
public:
    explicit NoBlendshapesRDFReader(dnac2::MemoryResource* memRes = nullptr) :
        jointNames{memRes},
        meshNames{memRes},
        expressionNames{memRes},
        meshIndices{memRes},
        deformationTypes{memRes},
        jointIndicesAffectedByExpression{memRes},
        jointIndicesPerLOD{memRes} {

        jointHierarchy = {0, 0};
        jointNames = {"joint_1", "joint_2"};
        meshNames = {"mesh_1", "mesh_2", "mesh_3", "mesh_4"};
        expressionNames = {"expression_1", "expression_2", "expression_3", "expression_4"};
        meshIndices = {{0u, 2u}, {0u}, {0u, 2u, 3u}, {0u}};
        meshVertexCount = {5u, 3u, 5u, 2u};
        deformationTypes = {
            {dnac2::DeformationType::JointsOnly, dnac2::DeformationType::JointsOnly},
            {dnac2::DeformationType::JointsOnly},
            {dnac2::DeformationType::JointsOnly, dnac2::DeformationType::JointsOnly, dnac2::DeformationType::JointsOnly},
            {dnac2::DeformationType::JointsOnly}};
        controlIndices = {0u, 1u, 5u, 11u};
        controlNames = {"control_1", "control_2", "control_3", "control_4"};
        expressionTypes = {dnac2::ExpressionType::Split,
                           dnac2::ExpressionType::Split,
                           dnac2::ExpressionType::Corrective,
                           dnac2::ExpressionType::Corrective};
        phaseCounts = {1u, 1u, 1u, 1u};
        divideFunctionSourceIndices = {2u, 2u};
        jointIndicesAffectedByExpression = {{0u, 1u}, {0u, 1u}, {0u, 1u}, {0u, 1u}};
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
        return 8u;
    }

    std::uint16_t getJointCount() const override {
        return static_cast<std::uint16_t>(jointHierarchy.size());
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

    std::uint16_t getMeshMaximumInfluencePerVertex(std::uint16_t /*unused*/) const override {
        return 4u;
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

    std::uint16_t getExpressionCount() const override {
        return static_cast<std::uint16_t>(expressionNames.size());
    }

    std::uint16_t getExpressionControlIndex(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return controlIndices[expressionIndex];
        }
        return {};
    }

    bool getExpressionExportedToRig(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return true;
        }
        return {};
    }

    rdf::StringView getExpressionName(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return {expressionNames[expressionIndex].data(), expressionNames[expressionIndex].size()};
        }
        return {};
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

    dnac2::ExpressionType getExpressionType(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return expressionTypes[expressionIndex];
        }
        return {};
    }

    std::uint16_t getExpressionPhaseCount(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return phaseCounts[expressionIndex];
        }
        return {};
    }

    std::uint16_t getSplitExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex) const override {
        assert(functionIndex < divideFunctionSourceIndices.size());
        return divideFunctionSourceIndices[functionIndex];
    }

    rdf::ConstArrayView<std::uint16_t> getJointIndicesAffectedByExpression(std::uint16_t expressionIndex) const override {
        if (expressionIndex < getExpressionCount()) {
            return {jointIndicesAffectedByExpression[expressionIndex].data(),
                    jointIndicesAffectedByExpression[expressionIndex].size()};
        }
        return {};
    }

private:
    std::array<std::uint16_t, 2> jointHierarchy;
    dnac2::Vector<dnac2::String<char>> jointNames;
    dnac2::Vector<dnac2::String<char>> meshNames;
    dnac2::Vector<dnac2::String<char>> expressionNames;
    dnac2::Matrix<std::uint16_t> meshIndices;
    dnac2::Vector<std::uint32_t> meshVertexCount;
    dnac2::Matrix<dnac2::DeformationType> deformationTypes;
    std::array<std::uint16_t, 4u> controlIndices;
    std::array<dnac2::String<char>, 4u> controlNames;
    std::array<dnac2::ExpressionType, 4u> expressionTypes;
    std::array<std::uint16_t, 4u> phaseCounts;
    std::array<std::uint16_t, 2u> divideFunctionSourceIndices;
    dnac2::Matrix<std::uint16_t> jointIndicesAffectedByExpression;
    dnac2::Matrix<std::uint16_t> jointIndicesPerLOD;
};

}  // namespace invalidrigtest
