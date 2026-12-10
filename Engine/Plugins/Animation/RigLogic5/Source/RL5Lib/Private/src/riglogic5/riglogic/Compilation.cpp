// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "riglogic5/riglogic/Compilation.h"

#include "riglogic5/TypeDefs.h"
#include "riglogic5/riglogic/Slots.h"

namespace rl5 {

Reservation::Reservation(MemoryResource* memRes) :
    pImpl{makeScoped(PolyAllocatorCreate<Impl>{memRes}, PolyAllocatorDestroy<Impl>{memRes}, memRes)} {
}

Reservation::~Reservation() = default;

Reservation* Reservation::create(MemoryResource* memRes) {
    AlignedDefaultAllocator<Reservation> alloc{memRes};
    Reservation* instance = alloc.allocateObject(1);
    new (instance) Reservation(alloc.getMemoryResource());
    return instance;
}

void Reservation::destroy(const Reservation* instance) {
    if (instance == nullptr) {
        return;
    }
    auto* mutableInstance = const_cast<Reservation*>(instance);
    AlignedDefaultAllocator<Reservation> alloc{mutableInstance->pImpl->memRes};
    alloc.deleteObject(mutableInstance);
}

ConstArrayView<CompilationId> Reservation::ids() const {
    return ConstArrayView<CompilationId>{pImpl->ids};
}

Compilation::Compilation(MemoryResource* memRes) :
    pImpl{makeScoped(PolyAllocatorCreate<Impl>{memRes}, PolyAllocatorDestroy<Impl>{memRes}, memRes)} {
}

Compilation::~Compilation() = default;

Compilation* Compilation::create(MemoryResource* memRes) {
    AlignedDefaultAllocator<Compilation> alloc{memRes};
    Compilation* instance = alloc.allocateObject(1);
    new (instance) Compilation(alloc.getMemoryResource());
    return instance;
}

void Compilation::destroy(const Compilation* instance) {
    if (instance == nullptr) {
        return;
    }
    auto* mutableInstance = const_cast<Compilation*>(instance);
    AlignedDefaultAllocator<Compilation> alloc{mutableInstance->pImpl->memRes};
    alloc.deleteObject(mutableInstance);
}

std::size_t Compilation::length() const {
    return pImpl->entries.size();
}

CompilationId Compilation::id(std::size_t entry) const {
    return (entry < pImpl->entries.size()) ? pImpl->entries[entry].identity : CompilationId{};
}

Result Compilation::result(std::size_t entry) const {
    return (entry < pImpl->entries.size()) ? pImpl->entries[entry].result : Result{};
}

UnitRepresentation Compilation::representation(std::size_t entry) const {
    return (entry < pImpl->entries.size()) ? pImpl->entries[entry].representation : UnitRepresentation::Source;
}

CompilationStatus Compilation::status(std::size_t entry) const {
    return (entry < pImpl->entries.size()) ? pImpl->entries[entry].status : CompilationStatus::Ok;
}

}  // namespace rl5
