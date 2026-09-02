// Copyright Epic Games, Inc. All Rights Reserved.

#include "genesplicer/splicedata/genepool/GenePoolInterface.h"
#include "genesplicer/splicedata/DNADataValidation.h"
#include "genesplicer/splicedata/genepool/GenePoolImpl.h"
#include "genesplicer/splicedata/genepool/NullGenePoolImpl.h"
#include "genesplicer/splicedata/genepool/stream/FilteredInputArchive.h"
#include "genesplicer/splicedata/genepool/stream/FilteredOutputArchive.h"

namespace gs4 {

namespace {

FORCE_INLINE bool compatible(const Reader* lhs, const Reader* rhs) {
    if ((lhs == nullptr) || (rhs == nullptr)) {
        return false;
    }
    if ((lhs->getDBName() != rhs->getDBName()) || (lhs->getDBMaxLOD() != rhs->getDBMaxLOD()) ||
        (lhs->getDBComplexity() != rhs->getDBComplexity())) {
        return false;
    }
    if (lhs->getMeshCount() != rhs->getMeshCount()) {
        return false;
    }
    std::uint16_t meshCount = lhs->getMeshCount();
    if (lhs->getJointCount() != rhs->getJointCount()) {
        return false;
    }
    for (std::uint16_t meshIdx = 0u; meshIdx < meshCount; meshIdx++) {
        if (lhs->getVertexPositionCount(meshIdx) != rhs->getVertexPositionCount(meshIdx)) {
            return false;
        }
        if (lhs->getBlendShapeTargetCount(meshIdx) != rhs->getBlendShapeTargetCount(meshIdx)) {
            return false;
        }
    }
    return true;
}

bool dnaDataValid(const Reader* deltaArchetype, ConstArrayView<const Reader*> dnas) {
    if (!dnaReaderDataValid(deltaArchetype)) {
        return false;
    }
    for (std::size_t dnaIdx = 0u; dnaIdx < dnas.size(); dnaIdx++) {
        if (!dnaReaderDataValid(dnas[dnaIdx])) {
            return false;
        }
    }
    return true;
}

}  // namespace

const StatusCode GenePool::DNAMismatch{1001, "DNA with index %zu is incompatible with delta archetype.\n"};
const StatusCode GenePool::DNAsEmpty{1002, "DNA list is empty.\n"};
const StatusCode GenePool::InvalidGenePool{1003, "GenePool contains invalid or out-of-range data.\n"};

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wglobal-constructors"
sc::StatusProvider GenePoolInterface::status{GenePool::DNAMismatch, GenePool::DNAsEmpty, GenePool::InvalidGenePool};
#pragma clang diagnostic pop

GenePool::~GenePool() = default;
GenePool::GenePool(GenePool&& rhs) = default;
GenePool& GenePool::operator=(GenePool&& rhs) = default;
GenePoolInterface::~Impl() = default;
NullGenePoolImpl::~NullGenePoolImpl() = default;

GenePool::GenePool(const Reader* deltaArchetype,
                   const Reader** dnas,
                   std::uint16_t dnaCount,
                   GenePoolMask genePoolMask,
                   MemoryResource* memRes) :
    pImpl{makeScoped<GenePoolInterface>(deltaArchetype, dnas, dnaCount, genePoolMask, memRes)} {
}

GenePool::GenePool(BoundedIOStream* stream, GenePoolMask mask, MemoryResource* memRes) :
    pImpl{makeScoped<GenePoolInterface>(stream, mask, memRes)} {
}

void GenePool::dump(BoundedIOStream* stream, GenePoolMask mask) {
    auto genePoolImpl = pImpl.get();
    if (!genePoolImpl->getIsNullGenePool()) {
        FilteredOutputArchive archive{stream, mask, genePoolImpl->getMemoryResource()};
        archive << *static_cast<GenePoolImpl*>(genePoolImpl);
    }
}

std::uint16_t GenePool::getDNACount() const {
    return pImpl->getDNACount();
}

StringView GenePool::getDNAName(std::uint16_t dnaIndex) const {
    return pImpl->getDNAName(dnaIndex);
}

dna::Gender GenePool::getDNAGender(std::uint16_t dnaIndex) const {
    return pImpl->getDNAGender(dnaIndex);
}

std::uint16_t GenePool::getDNAAge(std::uint16_t dnaIndex) const {
    return pImpl->getDNAAge(dnaIndex);
}

std::uint16_t GenePool::getMeshCount() const {
    return pImpl->getMeshCount();
}

std::uint32_t GenePool::getVertexPositionCount(std::uint16_t meshIndex) const {
    return pImpl->getVertexPositionCount(meshIndex);
}

Vector3 GenePool::getDNAVertexPosition(std::uint16_t dnaIndex, std::uint16_t meshIndex, std::uint32_t vertexIndex) const {
    return pImpl->getDNAVertexPosition(dnaIndex, meshIndex, vertexIndex);
}

Vector3 GenePool::getArchetypeVertexPosition(std::uint16_t meshIndex, std::uint32_t vertexIndex) const {
    return pImpl->getArchetypeVertexPosition(meshIndex, vertexIndex);
}

std::uint16_t GenePool::getJointCount() const {
    return pImpl->getJointCount();
}

StringView GenePool::getJointName(std::uint16_t jointIndex) const {
    return pImpl->getJointName(jointIndex);
}

Vector3 GenePool::getDNANeutralJointWorldTranslation(std::uint16_t dnaIndex, std::uint16_t jointIndex) const {
    return pImpl->getDNANeutralJointWorldTranslation(dnaIndex, jointIndex);
}

Vector3 GenePool::getArchetypeNeutralJointWorldTranslation(std::uint16_t jointIndex) const {
    return pImpl->getArchetypeNeutralJointWorldTranslation(jointIndex);
}

Vector3 GenePool::getDNANeutralJointWorldRotation(std::uint16_t dnaIndex, std::uint16_t jointIndex) const {
    return pImpl->getDNANeutralJointWorldRotation(dnaIndex, jointIndex);
}

Vector3 GenePool::getArchetypeNeutralJointWorldRotation(std::uint16_t jointIndex) const {
    return pImpl->getArchetypeNeutralJointWorldRotation(jointIndex);
}

GenePoolInterface* GenePoolInterface::create(const Reader* deltaArchetype,
                                             const Reader** dnas,
                                             std::uint16_t dnaCount,
                                             GenePoolMask genePoolMask,
                                             MemoryResource* memRes) {
    status.reset();
    if (dnaCount == 0u) {
        status.set(GenePool::DNAsEmpty);
        PolyAllocator<NullGenePoolImpl> alloc{memRes};
        return alloc.newObject(memRes);
    }
    for (std::size_t i = 0; i < dnaCount; i++) {
        if (!compatible(deltaArchetype, dnas[i])) {
            status.set(GenePool::DNAMismatch, i);
            PolyAllocator<NullGenePoolImpl> alloc{memRes};
            return alloc.newObject(memRes);
        }
    }
    if (!dnaDataValid(deltaArchetype, ConstArrayView<const Reader*>{dnas, dnaCount})) {
        status.set(GenePool::InvalidGenePool);
        PolyAllocator<NullGenePoolImpl> alloc{memRes};
        return alloc.newObject(memRes);
    }
    PolyAllocator<GenePoolImpl> alloc{memRes};
    return alloc.newObject(deltaArchetype, ConstArrayView<const Reader*>{dnas, dnaCount}, genePoolMask, memRes);
}

GenePoolInterface* GenePoolInterface::create(BoundedIOStream* stream, GenePoolMask genePoolMask, MemoryResource* memRes) {
    status.reset();
    PolyAllocator<GenePoolImpl> alloc{memRes};
    GenePoolImpl* genePoolImpl = alloc.newObject(memRes);
    FilteredInputArchive archive{stream, genePoolMask, memRes};
    archive >> *genePoolImpl;
    if (!genePoolImpl->isValid()) {
        status.set(GenePool::InvalidGenePool);
        alloc.deleteObject(genePoolImpl);
        PolyAllocator<NullGenePoolImpl> nullAlloc{memRes};
        return nullAlloc.newObject(memRes);
    }
    return genePoolImpl;
}

GenePoolInterface* GenePoolInterface::create(MemoryResource* memRes) {
    PolyAllocator<GenePoolImpl> alloc{memRes};
    return alloc.newObject(memRes);
}

void GenePoolInterface::destroy(GenePoolInterface* instance) {
    PolyAllocator<Impl> alloc{instance->getMemoryResource()};
    alloc.deleteObject(instance);
}

}  // namespace gs4
