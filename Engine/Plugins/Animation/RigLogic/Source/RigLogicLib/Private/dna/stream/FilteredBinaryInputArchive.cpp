// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dna/stream/FilteredBinaryInputArchive.h"

#include "dna/DNA.h"
#include "dna/TypeDefs.h"
#include "dna/filters/JointFilter.h"
#include "dna/filters/Remap.h"
#include "dna/layers/MachineLearnedBehaviorExt.h"
#include "dna/types/Limits.h"
#include "dna/utils/Extd.h"
#include "dna/utils/ScopedEnumEx.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace dna {

static constexpr std::uint16_t jointAttributeCount = 9u;

template<typename TContainer>
static void removeByIndex(TContainer& container, std::size_t index) {
    assert(index < container.size());
    for (std::size_t i = index; i < (container.size() - 1ul); ++i) {
        container[i] = container[i + 1ul];
    }
    container.resize(container.size() - 1ul);
}

FilteredBinaryInputArchive::FilteredBinaryInputArchive(trio::FailurePreservingStreamWrapper* stream_,
                                                       DataLayer layer_,
                                                       LODConstraint&& lodConstraint_,
                                                       MemoryResource* memRes_) :
    AnimatedMapFilter{memRes_, &malformed},
    BlendShapeFilter{memRes_, &malformed},
    JointFilter{memRes_, &malformed},
    MeshFilter{memRes_, &malformed},
    BaseArchive{this, stream_},
    stream{stream_},
    memRes{memRes_},
    layerBitmask{computeDataLayerBitmask(layer_)},
    lodConstraint{std::move(lodConstraint_)},
    loadedControls(memRes),
    unconstrainedLODCount{},
    malformed{false} {
}

bool FilteredBinaryInputArchive::isOk() {
    // A read the stream ended inside is the base archive's own verdict; a seek the stream refused leaves the base reading
    // from the wrong place without noticing, so the stream's first failure is judged as well
    return !malformed && BaseArchive::isOk() && (stream->failure() == trio::Status::Ok);
}

std::size_t FilteredBinaryInputArchive::boundSize(std::size_t size) {
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
    if (static_cast<std::uint64_t>(size) > stream->size()) {
        malformed = true;
        return 0ul;
    }
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif
    return size;
}

std::uint16_t FilteredBinaryInputArchive::boundCount(std::size_t size) {
    if (size > std::numeric_limits<std::uint16_t>::max()) {
        malformed = true;
        return {};
    }
    return static_cast<std::uint16_t>(size);
}

template<class TContainer>
void FilteredBinaryInputArchive::processSubset(TContainer& dest, std::size_t offset, std::uint64_t size) {
    using ElementType = typename TContainer::value_type;
    // The stream of a refused archive need not stand at a list
    if (malformed) {
        return;
    }
    const auto availableSize = processSize();
    // The stream stands at the list's first element, after its length: a well-formed list lies in what is left of the
    // stream, so a stored length past those bytes is refused, as is a subset past the stored list (its bounds come from
    // other fields of the file), before anything is read or allocated
    const auto startPosition = stream->tell();
    const auto streamSize = stream->size();
    // In 64 bits, as the stream's positions are: a 32-bit product wraps from a stored length of 2^30 four-byte elements
    const std::uint64_t storedLength = availableSize;
    const auto storedBytes = storedLength * sizeof(ElementType);
    if ((startPosition > streamSize) || (storedBytes > streamSize - startPosition) || (offset > availableSize) ||
        (size > availableSize - offset)) {
        malformed = true;
        return;
    }
    // Skip over first N elements
    const std::uint64_t skippedLength = offset;
    stream->seek(startPosition + skippedLength * sizeof(ElementType));
    // Read requested number of elements
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
    BaseArchive::processElements(dest, static_cast<std::size_t>(size));
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif
    // Even if not all elements were read, seek to the end of the list
    stream->seek(startPosition + storedBytes);
}

void FilteredBinaryInputArchive::process(RawDescriptor& dest) {
    BaseArchive::process(dest);
    malformed = malformed || (dest.lodCount > LODLimits::count());
    if (malformed) {
        return;
    }

    lodConstraint.clampTo(dest.lodCount);
    unconstrainedLODCount = dest.lodCount;
    dest.maxLOD = static_cast<std::uint16_t>(dest.maxLOD + lodConstraint.getMaxLOD());
    dest.lodCount = lodConstraint.getLODCount();
}

void FilteredBinaryInputArchive::process(RawDefinition& dest) {
    if (malformed) {
        return;
    }

    if (!contains(layerBitmask, DataLayerBitmask::Definition)) {
        return;
    }
    // Load all data
    BaseArchive::process(dest);

    loadedControls.resize(dest.rawControlNames.size(), true);

    // No filtering is done, unless LOD constraint may have some effect
    if (!lodConstraint.hasImpactOn(unconstrainedLODCount)) {
        return;
    }

    // Refused ahead of the walk of the joint names below, which counts in 16 bits as well
    const auto meshCount = boundCount(dest.meshNames.size());
    const auto jointCount = boundCount(dest.jointNames.size());
    const auto blendShapeChannelCount = boundCount(dest.blendShapeChannelNames.size());
    const auto animatedMapCount = boundCount(dest.animatedMapNames.size());
    if (malformed) {
        return;
    }

    // To find joints that are not in any LOD, find the joints that are not in LOD 0 (the current max LOD, at index 0), as it
    // contains joints from all lower LODs.
    Vector<std::uint16_t> jointsNotInLOD0{memRes};
    const auto jointIndicesForLOD0 = dest.lodJointMapping.getIndices(0);
    for (std::uint16_t idx = 0; idx < dest.jointNames.size(); ++idx) {
        if (std::find(jointIndicesForLOD0.begin(), jointIndicesForLOD0.end(), idx) == jointIndicesForLOD0.end()) {
            jointsNotInLOD0.push_back(idx);
        }
    }

    // Discard LOD data that is not relevant for the selected MaxLOD and MinLOD constraints
    dest.lodMeshMapping.discardLODs(lodConstraint);
    dest.lodJointMapping.discardLODs(lodConstraint);
    dest.lodBlendShapeMapping.discardLODs(lodConstraint);
    dest.lodAnimatedMapMapping.discardLODs(lodConstraint);
    MeshFilter::configure(meshCount, dest.lodMeshMapping.getCombinedDistinctIndices(memRes));
    MeshFilter::apply(dest);
    auto allowedJointIndices = dest.lodJointMapping.getCombinedDistinctIndices(memRes);
    // In order to keep joints that are not in any LOD, add them all to the list of joints to keep when filtering.
    allowedJointIndices.insert(jointsNotInLOD0.begin(), jointsNotInLOD0.end());
    JointFilter::configure(jointCount, allowedJointIndices);
    JointFilter::apply(dest);
    BlendShapeFilter::configure(blendShapeChannelCount, dest.lodBlendShapeMapping.getCombinedDistinctIndices(memRes));
    BlendShapeFilter::apply(dest);
    AnimatedMapFilter::configure(animatedMapCount, dest.lodAnimatedMapMapping.getCombinedDistinctIndices(memRes));
    AnimatedMapFilter::apply(dest);
}

void FilteredBinaryInputArchive::process(RawControls& dest) {
    BaseArchive::process(dest);
    loadedControls.resize(loadedControls.size() + dest.psdCount, true);
}

void FilteredBinaryInputArchive::process(RawJoints& dest) {
    if (malformed) {
        return;
    }
    process(dest.rowCount);
    process(dest.colCount);
    if (!lodConstraint.hasImpactOn(unconstrainedLODCount)) {
        process(dest.jointGroups);
        return;
    }
    // Perform filtered load only if LOD constraints have been set
    const auto jointGroupCount = processSize();
    dest.jointGroups.reserve(jointGroupCount);
    for (std::size_t i = 0ul; i < jointGroupCount; ++i) {
        // A refused joint index list leaves the stream inside the group before this one
        if (malformed) {
            return;
        }
        RawJointGroup jointGroup{memRes};
        process(jointGroup.lods);
        // Discard everything that falls outside the region bounded by LOD constraints
        lodConstraint.applyTo(jointGroup.lods);
        // Input indices are all loaded always (unless the whole joint group is empty)
        const auto jointGroupRowCount = (jointGroup.lods.empty() ? static_cast<std::uint16_t>(0) : jointGroup.lods[0]);
        if (jointGroupRowCount != 0u) {
            process(jointGroup.inputIndices);
        } else {
            processSubset(jointGroup.inputIndices, 0ul, 0ul);
        }
        const auto jointGroupColumnCount = jointGroup.inputIndices.size();

        processSubset(jointGroup.outputIndices, 0ul, jointGroupRowCount);
        // Remap joint attribute indices
        for (auto& attrIdx : jointGroup.outputIndices) {
            const auto jntIdx = static_cast<std::uint16_t>(attrIdx / jointAttributeCount);
            const auto relAttrIdx = attrIdx - (jntIdx * jointAttributeCount);
            attrIdx = static_cast<std::uint16_t>(JointFilter::remapped(jntIdx) * jointAttributeCount + relAttrIdx);
        }

        // A 16-bit row count times a column count held in 32 bits does not wrap in 64 bits, whatever the platform
        processSubset(jointGroup.values, 0ul, static_cast<std::uint64_t>(jointGroupRowCount) * jointGroupColumnCount);
        // The stream of a refused group stands inside it: nothing is read from there
        if (malformed) {
            return;
        }
        // Load and remap joint indices (according to the remapping created while loading the Definition layer)
        process(jointGroup.jointIndices);
        extd::filter(jointGroup.jointIndices,
                     [this](std::uint16_t jntIdx, std::size_t /*unused*/) { return JointFilter::passes(jntIdx); });
        for (auto& jntIdx : jointGroup.jointIndices) {
            jntIdx = JointFilter::remapped(jntIdx);
        }

        dest.jointGroups.push_back(std::move(jointGroup));
    }
    dest.rowCount = static_cast<std::uint16_t>(JointFilter::filteredJointCount() * jointAttributeCount);
}

void FilteredBinaryInputArchive::process(RawBlendShapeChannels& dest) {
    if (malformed) {
        return;
    }
    process(dest.lods);
    if (!lodConstraint.hasImpactOn(unconstrainedLODCount)) {
        process(dest.inputIndices);
        process(dest.outputIndices);
        return;
    }
    // Discard everything that falls outside the region bounded by LOD constraints
    lodConstraint.applyTo(dest.lods);
    const auto count = (dest.lods.empty() ? static_cast<std::uint16_t>(0) : dest.lods[0]);
    processSubset(dest.inputIndices, 0ul, count);
    processSubset(dest.outputIndices, 0ul, count);
}

void FilteredBinaryInputArchive::process(RawAnimatedMaps& dest) {
    if (malformed) {
        return;
    }
    process(dest.lods);
    if (!lodConstraint.hasImpactOn(unconstrainedLODCount)) {
        process(dest.conditionals);
        return;
    }
    // Discard everything that falls outside the region bounded by LOD constraints
    lodConstraint.applyTo(dest.lods);
    const auto rowCount = (dest.lods.empty() ? static_cast<std::uint16_t>(0) : dest.lods[0]);
    processSubset(dest.conditionals.inputIndices, 0ul, rowCount);
    processSubset(dest.conditionals.outputIndices, 0ul, rowCount);
    processSubset(dest.conditionals.fromValues, 0ul, rowCount);
    processSubset(dest.conditionals.toValues, 0ul, rowCount);
    processSubset(dest.conditionals.slopeValues, 0ul, rowCount);
    processSubset(dest.conditionals.cutValues, 0ul, rowCount);
}

void FilteredBinaryInputArchive::process(terse::Versioned<RawGeometry, terse::Version<FileVersion::v21>>&& dest) {
    process(dest);
}

void FilteredBinaryInputArchive::process(terse::Versioned<RawGeometry, terse::Version<FileVersion::v21>>& dest) {
    if (malformed) {
        return;
    }

    if (!contains(layerBitmask, DataLayerBitmask::GeometryRest)) {
        // As mesh sizes are variable, iterate over each of them, reading only the mesh
        // offsets and jumping over the actual data of the meshes.
        // This will correctly position the underlying stream (end of geometry layer),
        // while still not reading the data.
        const auto meshCount = processSize();
        decltype(RawMesh::offset) meshOffset{};
        decltype(RawMesh::offsetMarker) meshMarker{meshOffset};
        for (std::size_t i = {}; i < meshCount; ++i) {
            process(meshOffset);
            process(meshMarker);
        }
        return;
    }

    if (!lodConstraint.hasImpactOn(unconstrainedLODCount)) {
        process(dest.data.meshes);
        return;
    }

    // Perform filtered load only if a different maxLOD is set
    const auto meshCount = processSize();
    dest.data.meshes.reserve(meshCount);
    for (std::size_t i = {}; i < meshCount; ++i) {
        // Check if the mesh indices filtered for the current maxLOD permit loading this mesh
        if (MeshFilter::passes(i)) {
            RawMesh mesh{memRes};
            process(mesh);
            dest.data.meshes.push_back(std::move(mesh));
        } else {
            // Jump over the whole section of data related to this mesh
            decltype(RawMesh::offset) meshOffset{};
            decltype(RawMesh::offsetMarker) meshOffsetMarker{meshOffset};
            process(meshOffset);
            process(meshOffsetMarker);
        }
    }
}

void FilteredBinaryInputArchive::process(terse::Versioned<RawGeometry, terse::Version<FileVersion::v22>>&& dest) {
    process(dest);
}

void FilteredBinaryInputArchive::process(terse::Versioned<RawGeometry, terse::Version<FileVersion::v22>>& dest) {
    if (malformed) {
        return;
    }

    if (!contains(layerBitmask, DataLayerBitmask::GeometryRest)) {
        return;
    }

    if (!lodConstraint.hasImpactOn(unconstrainedLODCount)) {
        process(dest.data.meshes);
        return;
    }
    // Perform filtered load only if a different maxLOD is set
    const auto meshCount = processSize();
    dest.data.meshes.reserve(meshCount);
    for (std::size_t i = {}; i < meshCount; ++i) {
        // Check if the mesh indices filtered for the current maxLOD permit loading this mesh
        if (MeshFilter::passes(i)) {
            RawMesh mesh{memRes};
            process(mesh);
            dest.data.meshes.push_back(std::move(mesh));
        } else {
            // Jump over the whole section of data related to this mesh
            decltype(RawMesh::size) meshSize{};
            decltype(RawMesh::baseMarker) meshBase{};
            decltype(RawMesh::sizeMarker) meshSizeMarker{meshSize, meshBase};
            process(meshSize);
            process(meshBase);
            process(meshSizeMarker);
        }
    }
}

void FilteredBinaryInputArchive::process(Vector<RawBlendShapeTarget>& dest) {
    if (contains(layerBitmask, DataLayerBitmask::GeometryBlendShapesOnly)) {
        BaseArchive::process(dest);
        if (lodConstraint.hasImpactOn(unconstrainedLODCount)) {
            extd::filter(dest, [this](const RawBlendShapeTarget& bst, std::size_t /*unused*/) {
                return BlendShapeFilter::passes(bst.blendShapeChannelIndex);
            });
        }
    }
}

void FilteredBinaryInputArchive::process(RawVertexSkinWeights& dest) {
    process(dest.weights);
    process(dest.jointIndices);

    // Parallel arrays with independent length prefixes; JointFilter::apply walks both in lockstep bounded by jointIndices.
    if (dest.weights.size() != dest.jointIndices.size()) {
        malformed = true;
        return;
    }

    if (lodConstraint.hasImpactOn(unconstrainedLODCount)) {
        JointFilter::apply(dest);
    }
}

void FilteredBinaryInputArchive::process(RawMachineLearnedBehavior& dest) {
    if (malformed) {
        return;
    }

    if (contains(layerBitmask, DataLayerBitmask::MachineLearnedBehavior)) {
        process(dest.mlControlNames);
        process(dest.lodNeuralNetworkMapping);
        process(dest.neuralNetworkToMeshRegion);

        loadedControls.resize(loadedControls.size() + dest.mlControlNames.size(), true);

        if (!lodConstraint.hasImpactOn(unconstrainedLODCount)) {
            process(dest.neuralNetworks);
            return;
        }

        // Delete meshes and regions from neuralNetworkToMeshRegion mapping
        MeshFilter::apply(dest);

        // Perform filtered load only if a different maxLOD is set
        const auto neuralNetCount = static_cast<std::uint16_t>(processSize());

        dest.lodNeuralNetworkMapping.discardLODs(lodConstraint);
        const auto passingNetIndices = dest.lodNeuralNetworkMapping.getCombinedDistinctIndices(memRes);
        UnorderedMap<std::uint16_t, std::uint16_t> remappedIndicesLocal{memRes};
        remap(neuralNetCount, passingNetIndices, remappedIndicesLocal);
        dest.lodNeuralNetworkMapping.mapIndices(
            [this, &remappedIndicesLocal](std::uint16_t value) { return dna::remapped(remappedIndicesLocal, value, malformed); });

        // Delete and remap neural network indices in neuralNetworkToMeshRegion mapping
        for (auto& mesh : dest.neuralNetworkToMeshRegion.indices) {
            for (auto& region : mesh) {
                extd::filter(region, extd::byValue(passingNetIndices));
                for (auto& netIndex : region) {
                    netIndex = dna::remapped(remappedIndicesLocal, netIndex, malformed);
                }
            }
        }

        dest.neuralNetworks.reserve(passingNetIndices.size());
        for (std::uint16_t i = {}; i < neuralNetCount; ++i) {
            // Check if the neural net indices filtered for the current maxLOD permit loading
            // this neural network
            if (extd::contains(passingNetIndices, i)) {
                RawNeuralNetwork neuralNetwork{memRes};
                process(neuralNetwork);
                dest.neuralNetworks.push_back(std::move(neuralNetwork));
            } else {
                // Jump over neural network
                decltype(RawNeuralNetwork::size) netSize{};
                decltype(RawNeuralNetwork::baseMarker) netBase{};
                decltype(RawNeuralNetwork::sizeMarker) netSizeMarker{netSize, netBase};
                process(netSize);
                process(netBase);
                process(netSizeMarker);
            }
        }
    } else {
        const auto mlControlCount = processSize();
        loadedControls.resize(loadedControls.size() + mlControlCount, false);
    }
}

void FilteredBinaryInputArchive::process(RawMachineLearnedBehaviorExt& dest) {
    if (malformed) {
        return;
    }

    if (contains(layerBitmask, DataLayerBitmask::MachineLearnedBehavior)) {
        process(dest.mlbTypeData);
        process(dest.mlbJoints);

        // operations and lodMLOperationMappings are independently sized DNA arrays that every consumer (the constrained
        // LOD filtering below, the reader's per-set LOD queries) indexes in lockstep per operation set. Reject a mismatch
        // at deserialization time, for constrained and unconstrained reads alike, rather than subscripting a missing
        // mapping below.
        for (const auto& mlbType : dest.mlbTypeData) {
            if (mlbType.operations.size() != mlbType.lodMLOperationMappings.size()) {
                malformed = true;
                return;
            }
        }

        if (!lodConstraint.hasImpactOn(unconstrainedLODCount)) {
            return;
        }

        for (auto& mlbType : dest.mlbTypeData) {
            for (std::size_t mlOperationSetIndex = {}; mlOperationSetIndex < mlbType.operations.size(); ++mlOperationSetIndex) {
                auto& lodMapping = mlbType.lodMLOperationMappings[mlOperationSetIndex];
                auto& mlOperations = mlbType.operations[mlOperationSetIndex];

                const auto mlOperationCount = static_cast<std::uint16_t>(mlOperations.size());
                lodMapping.discardLODs(lodConstraint);
                const auto distinctIndices = lodMapping.getCombinedDistinctIndices(memRes);
                UnorderedMap<std::uint16_t, std::uint16_t> remappedIndicesLocal{memRes};
                remap(mlOperationCount, distinctIndices, remappedIndicesLocal);
                lodMapping.mapIndices([this, &remappedIndicesLocal](std::uint16_t value) {
                    return dna::remapped(remappedIndicesLocal, value, malformed);
                });

                extd::filter(mlOperations, [&distinctIndices](const RawMLOperation& operation, std::size_t index) {
                    if (!extd::contains(distinctIndices, index)) {
                        if (operation.operationType == static_cast<std::uint16_t>(MachineLearnedBehaviorOperationType::MLP)) {
                            assert(operation.parameters.size() == 1ul);
                        }
                        return false;
                    }
                    return true;
                });

                for (std::size_t mlNextOperationSetIndex = mlOperationSetIndex + 1;
                     mlNextOperationSetIndex < mlbType.operations.size();
                     ++mlNextOperationSetIndex) {
                    for (auto& operation : mlbType.operations[mlNextOperationSetIndex]) {
                        // The pairs are walked by the length of the operation indices
                        if (operation.mlOperationSetDependencyIndices.size() < operation.mlOperationDependencyIndices.size()) {
                            malformed = true;
                            return;
                        }
                        for (std::size_t i = {}; i < operation.mlOperationDependencyIndices.size(); ++i) {
                            if (operation.mlOperationSetDependencyIndices[i] == mlOperationSetIndex) {
                                auto it = remappedIndicesLocal.find(operation.mlOperationDependencyIndices[i]);
                                if (it != remappedIndicesLocal.end()) {
                                    operation.mlOperationDependencyIndices[i] = it->second;
                                }
                            }
                        }
                    }
                }
            }
        }

        JointFilter::apply(dest.mlbJoints);
    }
}

void FilteredBinaryInputArchive::process(DNA& dest) {
    BaseArchive::process(dest);
    // Don't run control-based post-load filtering for delta DNA files
    if ((dest.layers.unknownPolicy == UnknownLayerPolicy::Ignore) && (!loadedControls.empty())) {
        removeUnreferencedBlendShapes(dest);
    }
}

void FilteredBinaryInputArchive::removeUnreferencedBlendShapes(DNA& dest) {
    auto& bsc = dest.behavior.blendShapeChannels;

    // Input and output indices are parallel arrays; differing lengths are malformed rather than a shorter list.
    if (bsc.inputIndices.size() != bsc.outputIndices.size()) {
        malformed = true;
        return;
    }
    const auto originalLODs = bsc.lods;
    Vector<std::uint16_t> unreferencedChannels{memRes};
    const auto pairCount = bsc.inputIndices.size();
    for (std::size_t iPlusOne = pairCount; iPlusOne > 0ul; --iPlusOne) {
        const auto i = iPlusOne - 1ul;
        const auto controlIndex = bsc.inputIndices[i];
        if ((controlIndex >= loadedControls.size()) || (!loadedControls[controlIndex])) {
            unreferencedChannels.push_back(bsc.outputIndices[i]);
            // Remove behavior data
            removeByIndex(bsc.inputIndices, i);
            removeByIndex(bsc.outputIndices, i);
            for (std::size_t lod = {}; lod < bsc.lods.size(); ++lod) {
                if (i < originalLODs[lod]) {
                    --bsc.lods[lod];
                }
            }
        }
    }

    // Remove channel from definition
    dest.definition.lodBlendShapeMapping.filterIndices(
        [&unreferencedChannels](std::uint16_t index) { return !extd::contains(unreferencedChannels, index); });

    BlendShapeFilter::configure(boundCount(dest.definition.blendShapeChannelNames.size()),
                                dest.definition.lodBlendShapeMapping.getCombinedDistinctIndices(memRes));
    BlendShapeFilter::apply(dest.definition);

    // Remap remaining output indices
    for (auto& outputIdx : bsc.outputIndices) {
        outputIdx = BlendShapeFilter::remapped(outputIdx);
    }

    // Remove associated blend shape targets from geometry
    for (auto& mesh : dest.geometry.meshes) {
        BlendShapeFilter::apply(mesh);
    }
}

void FilteredBinaryInputArchive::process(RawRBFBehavior& dest) {
    if (malformed) {
        return;
    }

    if (!contains(layerBitmask, DataLayerBitmask::RBFBehavior)) {
        return;
    }

    process(dest.lodSolverMapping);
    if (!lodConstraint.hasImpactOn(unconstrainedLODCount)) {
        process(dest.solvers);
        process(dest.poses);
        return;
    }

    // Perform filtered load only if a different maxLOD is set
    const auto solverCount = boundCount(processSize());
    // The stream stands at the first solver of a table that is not counted: nothing is read from there
    if (malformed) {
        return;
    }
    dest.lodSolverMapping.discardLODs(lodConstraint);

    const auto passingSolverIndices = dest.lodSolverMapping.getCombinedDistinctIndices(memRes);
    UnorderedMap<std::uint16_t, std::uint16_t> remappedIndicesLocal{memRes};
    remap(solverCount, passingSolverIndices, remappedIndicesLocal);
    dest.lodSolverMapping.mapIndices(
        [this, &remappedIndicesLocal](std::uint16_t value) { return dna::remapped(remappedIndicesLocal, value, malformed); });

    dest.solvers.reserve(passingSolverIndices.size());
    for (std::uint16_t i = {}; i < solverCount; ++i) {
        // Check if the solver indices filtered for the current maxLOD permit loading
        // this solver
        if (extd::contains(passingSolverIndices, i)) {
            RawRBFSolver solver{memRes};
            process(solver);
            dest.solvers.push_back(std::move(solver));
        } else {
            // Jump over solver
            decltype(RawRBFSolver::size) solverSize{};
            decltype(RawRBFSolver::baseMarker) solverBase{};
            decltype(RawRBFSolver::sizeMarker) solverSizeMarker{solverSize, solverBase};
            process(solverSize);
            process(solverBase);
            process(solverSizeMarker);
        }
    }
    process(dest.poses);
}

void FilteredBinaryInputArchive::process(RawRBFBehaviorExt& dest) {
    if (malformed) {
        return;
    }

    if (contains(layerBitmask, DataLayerBitmask::RBFBehavior)) {
        process(dest.poseControlNames);
        process(dest.poses);
        loadedControls.resize(loadedControls.size() + dest.poseControlNames.size(), true);
    } else {
        const auto poseControlCount = processSize();
        loadedControls.resize(loadedControls.size() + poseControlCount, false);
    }
}

void FilteredBinaryInputArchive::process(RawJointBehaviorMetadata& dest) {
    if (malformed) {
        return;
    }
    if (!contains(layerBitmask, DataLayerBitmask::JointBehaviorMetadata)) {
        return;
    }

    BaseArchive::process(dest);
    // No filtering is done, unless LOD constraint may have some effect
    if (!lodConstraint.hasImpactOn(unconstrainedLODCount)) {
        return;
    }
    JointFilter::apply(dest);
}

void FilteredBinaryInputArchive::process(RawTwistSwingBehavior& dest) {
    if (malformed) {
        return;
    }
    if (!contains(layerBitmask, DataLayerBitmask::TwistSwingBehavior)) {
        return;
    }

    BaseArchive::process(dest);
    // No filtering is done, unless LOD constraint may have some effect
    if (!lodConstraint.hasImpactOn(unconstrainedLODCount)) {
        return;
    }
    JointFilter::apply(dest);
}

}  // namespace dna
