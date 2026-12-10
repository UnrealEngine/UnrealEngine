// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include <dna3tools/Defs.h>

#include <dna3/Fragment.h>

#include <pma/MemoryResource.h>
#include <pma/ScopedPtr.h>

namespace dna3tools {

// The conversion's extension over a fragment: the units of the tools' own
// schema, one table each - the formats that authored the fragment with
// their file header facts (FormatSources), a format's lists (FormatOrders),
// its spelling of an object (FormatNames), the LODs it lists an object at
// (FormatLODSets) and the blend shape channel count RDF states for a mesh
// (no view: the converters alone read it). No view runs a gate: a handle's
// reads are bounded only over a fragment that passed Fragment::validate at
// ValidationTier::Structural with a FormatExtension attached - the
// fragment's own gate judges no unit its schema does not declare - and past
// it a column is empty or as long as its anchor. Alive, it is attached, and the fragment's whole-image
// verbs (validate, convert, remap, compact, and the Canonical side of save
// and clean) cover those units through it; dna3algo::Remove nulls the list
// slots naming a removed object and erases its name, LOD-set and mesh
// count entries through their declarations. A fragment without one carries the units
// verbatim and refuses to remap them or to remove objects. Every dna3tools
// entry point that may write a fragment attaches one for its own duration,
// once the units' layout has passed its gate, unless one is attached
// already; the exporters only read and attach none. A caller needs its own
// only around the fragment's verbs.
class DNA3TOOLS_API FormatExtension {
public:
    // `memRes` allocates the wrapper (nullptr = default resource).
    static FormatExtension* create(dna3::Fragment* base, pma::MemoryResource* memRes = nullptr);
    // A null instance is a no-op.
    static void destroy(const FormatExtension* instance);

    // Whether an attached extension declares the units.
    static bool attached(const dna3::Fragment& fragment);

    virtual ~FormatExtension();
};

using FormatExtensionPtr = pma::ScopedPtr<FormatExtension, pma::FactoryDestroy<FormatExtension>>;

}  // namespace dna3tools

namespace pma {

template<>
struct DefaultInstanceCreator<dna3tools::FormatExtension> {
    using type = FactoryCreate<dna3tools::FormatExtension>;
};

template<>
struct DefaultInstanceDestroyer<dna3tools::FormatExtension> {
    using type = FactoryDestroy<dna3tools::FormatExtension>;
};

}  // namespace pma
