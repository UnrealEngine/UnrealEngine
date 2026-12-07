// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic5/Defs.h"
#include "riglogic5/types/Aliases.h"

#include <cstdint>

namespace rl5 {

enum class UnitRepresentation : std::uint8_t {
    Compiled,
    Source
};

enum class CompilationStatus : std::uint8_t {
    Ok,
    Build,
    Configuration,
    BlockLayout,
    Source,
    Damaged,
    Content,
    NarrowerBlockLayout
};

// The enumerator's spelling, "Unknown" for a value outside the enumeration: a view of a literal, valid for the
// program's life, whose bytes end in a zero.
RL5API StringView compilationStatusName(CompilationStatus status);

// Identity of one module's unit of one (fragment, chunk) in a rig: what `RigLogic::reserve` is handed and
// `RigLogic::retire` drops. `unitId` is the id of the DNA3 units compiled, a chunk of the fragment: a step of the
// rig's LOD k names a compilation whose chunk's stated set holds the fragment's own LOD there, whatever its id; a
// chunk whose set has a gap at that LOD has no step there. `unitType` is the one the unit's module is registered under
// (`Modules::add`), not that of a DNA3 unit the module reads beside it.
struct CompilationId {
    AssetId assetId;
    FragmentId fragmentId;
    n2io::UnitId unitId;
    UnitType unitType;
};

inline bool operator==(CompilationId a, CompilationId b) {
    return a.assetId == b.assetId && a.fragmentId == b.fragmentId && a.unitId == b.unitId && a.unitType == b.unitType;
}

inline bool operator!=(CompilationId a, CompilationId b) {
    return !(a == b);
}

// What one `RigLogic::reserve` fills: the ids it was handed and the one picture of the rig's slot tables their
// compiles read - which fragments the rig was shown may still bring objects, every address space's object-to-slot
// map and the slot bases of every reserved (fragment, LOD) - so a worker reads nothing a verb changes. Const while
// the units compile; the next reserve into it replaces both.
class RL5API_TYPE Reservation {
private:
    explicit Reservation(MemoryResource* memRes);

public:
    RL5API_MEMBER ~Reservation();
    RL5API_MEMBER static Reservation* create(MemoryResource* memRes = nullptr);
    // Of a reservation open on a rig (`RigLogic::discard`), discards it there first, on discard's thread and terms: it
    // lives within that rig's lifetime, and the rig's end with one still open on it is undefined: a Debug build trips the
    // guard, a Release build reads and writes freed memory. Of any other, on any thread.
    RL5API_MEMBER static void destroy(const Reservation* instance);

    RL5API_MEMBER ConstArrayView<CompilationId> ids() const;

private:
    friend class RigLogic;
    struct Impl;
    ScopedPtr<Impl, PolyAllocatorDestroy<Impl>> pImpl;
};

// One module's unit of a (fragment, LOD), its compile in flight: created empty by the caller, filled by
// `RigLogic::compile`, emptied by `RigLogic::amend` into a plan, reusable: one per compiling thread serves every
// unit of an arrival. The unit `compile` makes lives on the compilation's resource and is destroyed through its
// module, so a compilation holding a unit lives within its rig's lifetime.
class RL5API_TYPE Compilation {
private:
    explicit Compilation(MemoryResource* memRes);

public:
    RL5API_MEMBER ~Compilation();
    // An integrator's `memRes` must honour the alignment it is asked for (the units' tables are cache-line aligned);
    // null means the library's own aligned resource.
    RL5API_MEMBER static Compilation* create(MemoryResource* memRes = nullptr);
    RL5API_MEMBER static void destroy(const Compilation* instance);

    RL5API_MEMBER CompilationId id() const;
    // How the compile that filled it made its unit: Compiled, restored from the fragment's compiled unit; Source,
    // compiled from source. An empty compilation states Source, and so does one whose compile asked a module and did
    // not return Ok.
    RL5API_MEMBER UnitRepresentation representation() const;
    // Of a compile that returned Ok: NarrowerBlockLayout where it restored a unit laid at a narrower block layout than
    // its module's own (`ModuleMetadata::blockLayout`), its values walked at the heights it holds; Ok where it restored
    // one laid at that layout, and where it compiled from source with no compiled unit refused (the manifest lists none
    // at its id, or lists one not Ready under a form that stands and a module whose restores the rig refuses not: the
    // host did not fetch it); else why it compiled from source a unit whose compiled unit the manifest lists, Ready or
    // not: the finding of the Metadata check of `CompiledUnits::validate` that refused the whole form; BlockLayout,
    // its module listed at a block layout its own does not walk; Damaged, its module not listed at its compiled format,
    // or a restore the module or the rig refused. Of a compile that returned NotResident: that status where the compiled unit is
    // Ready, and the compile waits for its module's source: the host fetches under the Source representation, which brings it; a
    // fetch under the Compiled representation never does; Ok for any other wait. An empty compilation states Ok, and so does one
    // whose compile from source was refused. Behind a create that refused GUIToRaw's restores (a restored unit left the
    // configured GUI mapping held by no unit), every compile of a GUIToRaw unit on that rig whose compiled unit the
    // manifest lists under a form that stands, of every fragment and for the rig's life, a later dump included, states
    // Damaged and compiles from source, waiting NotResident where that unit is Ready and the source is not loaded.
    RL5API_MEMBER CompilationStatus status() const;

private:
    friend class RigLogic;
    struct Impl;
    ScopedPtr<Impl, PolyAllocatorDestroy<Impl>> pImpl;
};

}  // namespace rl5

namespace pma {

template<>
struct DefaultInstanceCreator<rl5::Reservation> {
    using type = FactoryCreate<rl5::Reservation>;
};

template<>
struct DefaultInstanceDestroyer<rl5::Reservation> {
    using type = FactoryDestroy<rl5::Reservation>;
};

template<>
struct DefaultInstanceCreator<rl5::Compilation> {
    using type = FactoryCreate<rl5::Compilation>;
};

template<>
struct DefaultInstanceDestroyer<rl5::Compilation> {
    using type = FactoryDestroy<rl5::Compilation>;
};

}  // namespace pma
