// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "genesplicer/splicedata/SpliceDataImpl.h"

#include "genesplicer/splicedata/DNADataValidation.h"
#include "genesplicer/splicedata/GenePool.h"
#include "genesplicer/splicedata/PoolSpliceParams.h"
#include "genesplicer/splicedata/PoolSpliceParamsImpl.h"
#include "genesplicer/splicedata/SpliceData.h"
#include "genesplicer/splicedata/genepool/GenePoolInterface.h"
#include "genesplicer/types/Aliases.h"
#include "genesplicer/types/PImplExtractor.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <iterator>
#include <limits>
#include <numeric>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

namespace {
StringView getStringView(const char* array) {
    auto end_array = array;
    while (*end_array != '\0') {
        end_array++;
    }
    return StringView{array, static_cast<std::size_t>(end_array - array)};
}

}  // namespace

const StatusCode SpliceData::InvalidBaseArchetype{1101, "Base archetype DNA contains invalid or out-of-range data.\n"};
const StatusCode SpliceData::IncompatibleGenePool{
    1102,
    "GenePool %s cannot be spliced together with the base archetype and the registered gene pools.\n"};

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wglobal-constructors"
sc::StatusProvider SpliceDataStatus::status{SpliceData::InvalidBaseArchetype, SpliceData::IncompatibleGenePool};
#pragma clang diagnostic pop

SpliceData::~SpliceData() = default;

SpliceData::SpliceData(SpliceData&& rhs) = default;
SpliceData& SpliceData::operator=(SpliceData&& rhs) = default;

SpliceData::SpliceData(MemoryResource* memRes) :
    pImpl{makePImpl<Impl>(memRes)} {
}

void SpliceData::registerGenePool(const char* name, const RegionAffiliationReader* reader, const GenePool* genePool) {
    pImpl->registerGenePool(getStringView(name), reader, genePool);
}

void SpliceData::unregisterGenePool(const char* name) {
    pImpl->unregisterGenePool(getStringView(name));
}

PoolSpliceParams* SpliceData::getPoolParams(const char* name) {
    return pImpl->getPoolParams(getStringView(name));
}

void SpliceData::setBaseArchetype(const dna::Reader* baseArchetype) {
    pImpl->setBaseArchetype(baseArchetype);
}

template struct PImplExtractor<SpliceData>;

SpliceData::Impl* SpliceData::Impl::create(MemoryResource* memRes) {
    PolyAllocator<Impl> alloc{memRes};
    return alloc.newObject(memRes);
}

void SpliceData::Impl::destroy(SpliceData::Impl* instance) {
    PolyAllocator<Impl> alloc{instance->memRes};
    alloc.deleteObject(instance);
}

SpliceData::Impl::Impl(MemoryResource* memRes_) :
    memRes{memRes_},
    pools{memRes},
    baseArchetype{memRes} {
}

void SpliceData::Impl::registerGenePool(StringView nameView, const RegionAffiliationReader* reader, const GenePool* genePool) {
    // Reset before the pool is built, so a GenePoolIncompatible from PoolSpliceParamsImpl survives, and so a pool that
    // accustimizePoolsAndBaseArch refuses below is reportable.
    status.reset();
    auto poolSpliceParams = makeScoped<PoolSpliceParamsImpl>(reader, genePool, memRes);
    if (!poolSpliceParams) {
        return;
    }
    std::string poolName{nameView.c_str()};
    // Pools are spliced together, so a new pool has to agree with every already registered one on the layouts the
    // splicers assume are shared (see skinWeightLayoutsCompatible). Re-registering under an existing name replaces
    // that pool, so it is not compared against itself.
    for (const auto& it : pools) {
        if ((it.first != poolName) && !skinWeightLayoutsCompatible(it.second->getGenePool(), poolSpliceParams->getGenePool())) {
            status.set(SpliceData::IncompatibleGenePool, poolName.c_str());
            return;
        }
    }
    pools[poolName] = std::move(poolSpliceParams);
    accustimizePoolsAndBaseArch();
}

void SpliceData::Impl::unregisterGenePool(StringView nameView) {
    std::string poolName{nameView.c_str()};
    auto it = pools.find(poolName);
    if (it != pools.end()) {
        pools.erase(it);
    }
}

PoolSpliceParams* SpliceData::Impl::getPoolParams(StringView nameView) {
    std::string poolName{nameView.c_str()};
    auto it = pools.find(poolName);
    if (it != pools.end()) {
        return it->second.get();
    }
    return nullptr;
}

void SpliceData::Impl::setBaseArchetype(const dna::Reader* baseArchetypeReader) {
    status.reset();
    // The base archetype is built into raw genes without any cross-reader compatibility check, so a crafted .dna could
    // otherwise drive out-of-bounds reads and writes during RawGenes::set. Reject an internally inconsistent reader.
    if (!dnaReaderDataValid(baseArchetypeReader)) {
        status.set(SpliceData::InvalidBaseArchetype);
        return;
    }
    baseArchetype.set(baseArchetypeReader);
    accustimizePoolsAndBaseArch();
}

void SpliceData::Impl::accustimizePoolsAndBaseArch() {
    for (const auto& it : pools) {
        baseArchetype.accustomize(it.second->getGenePool());
    }
    // Pairing checks need the final merged row dimensions. Accustomizing only grows groups, so removing an
    // incompatible pool does not invalidate the remaining pairings.
    for (auto it = pools.begin(); it != pools.end();) {
        if (baseArchetypeCompatible(baseArchetype, it->second->getGenePool(), memRes)) {
            ++it;
        } else {
            status.set(SpliceData::IncompatibleGenePool, it->first.c_str());
            it = pools.erase(it);
        }
    }
    for (const auto& it : pools) {
        it.second->generateJointBehaviorOutputIndexTargetOffsets(baseArchetype);
    }
}

Vector<const PoolSpliceParamsImpl*> SpliceData::Impl::getAllPoolParams() const {
    Vector<const PoolSpliceParamsImpl*> poolParams{memRes};
    poolParams.reserve(pools.size());
    for (const auto& it : pools) {
        poolParams.push_back(it.second.get());
    }
    poolParams.shrink_to_fit();
    return poolParams;
}

const RawGenes& SpliceData::Impl::getBaseArchetype() const {
    return baseArchetype;
}

void SpliceData::Impl::cacheAll() {
    for (auto& it : pools) {
        it.second->cacheAll();
    }
}

}  // namespace gs4
