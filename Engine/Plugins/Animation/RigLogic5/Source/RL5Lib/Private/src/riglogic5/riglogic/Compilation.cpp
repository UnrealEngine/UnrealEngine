// Copyright Epic Games, Inc. All Rights Reserved.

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

CompilationId Compilation::id() const {
    return pImpl->identity;
}

UnitRepresentation Compilation::representation() const {
    return pImpl->representation;
}

CompilationStatus Compilation::status() const {
    return pImpl->status;
}

}  // namespace rl5
