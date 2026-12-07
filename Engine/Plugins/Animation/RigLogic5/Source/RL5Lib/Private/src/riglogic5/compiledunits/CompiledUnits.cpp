// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/riglogic/CompiledUnits.h"

#include "riglogic5/compiledunits/CompiledContentCheck.h"
#include "riglogic5/compiledunits/CompiledMetadataCheck.h"
#include "riglogic5/compiledunits/CompiledUnitsInstantiations.h"
#include "riglogic5/compiledunits/CompiledUnitsSchema.h"

#include <dna3/DNA.h>
#include <dna3/ExtensionImpl.h>

#include <n2io/Insert.h>
#include <n2io/Manifest.h>
#include <n2io/Schema.h>

#include <pma/PolyAllocator.h>

namespace rl5 {

namespace {

class CompiledUnitsImpl final
    : public dna3::ext::FragmentExtensionImpl<format::CompiledUnitsSchema, CompiledUnits, dna3::format::DNASchema> {
public:
    using FragmentExtensionImpl::FragmentExtensionImpl;
};

}  // namespace

CompiledUnits::~CompiledUnits() = default;

CompiledUnits* CompiledUnits::create(Fragment* base, MemoryResource* memRes) {
    if (base == nullptr) {
        return nullptr;
    }
    return pma::PolyAllocator<CompiledUnitsImpl>{memRes}.newObject(base, memRes);
}

void CompiledUnits::destroy(const CompiledUnits* instance) {
    if (instance == nullptr) {
        return;
    }
    auto* impl = const_cast<CompiledUnitsImpl*>(static_cast<const CompiledUnitsImpl*>(instance));
    pma::PolyAllocator<CompiledUnitsImpl> alloc{impl->memRes()};
    alloc.deleteObject(impl);
}

Result CompiledUnits::validate(const DNA& dna,
                               const Modules& modules,
                               const Configuration* config,
                               CompiledUnitCheck check,
                               MemoryResource* memRes) {
    const Configuration defaults{};
    const Configuration& configuration = (config == nullptr) ? defaults : *config;
    const impl::CompiledModuleSet set{modules, configuration, memRes};
    const impl::CompiledSources sources = impl::compiledSources(set.instances());
    std::size_t accepted = 0u;
    for (const Fragment* fragment : dna.fragments()) {
        ConstArrayView<char> bytes{};
        const impl::CompiledUnitResidence residence = impl::compiledMetadataOf(*fragment, &bytes);
        if (residence == impl::CompiledUnitResidence::NotReady) {
            return Status::NotResident;
        }
        if (residence == impl::CompiledUnitResidence::Ready) {
            const Result result = impl::checkCompiledMetadata(*fragment, bytes, set.instances(), sources, configuration).result;
            if (result.status != Status::Ok) {
                return result;
            }
            ++accepted;
        }
    }
    if (check == CompiledUnitCheck::Metadata) {
        return Result{Status::Ok, accepted};
    }
    return impl::checkCompiledContent(dna, modules, configuration, set.instances(), sources, memRes);
}

}  // namespace rl5
