// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// dna3tools composition API: the library form of the `dna3-compose` tool -
// finds a composition by its presentation name across a database, resolves
// its joint bindings over the loaded members and judges it.

#include <dna3tools/Defs.h>

#include <dna3algo/Characterization.h>
#include <dna3algo/Validation.h>

#include <dna3/DNA.h>

#include <arrayview/ArrayView.h>
#include <pma/MemoryResource.h>

#include <n2io/Macros.h>
#include <n2io/PersistentId.h>

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cstdint>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace dna3tools {

// The composition whose `names` cell reads `name` byte for byte, over every
// loaded fragment of `database`; null when none or more than one does.
DNA3TOOLS_API n2io::PersistentId findComposition(const dna3::DNA& database, av::ConstArrayView<char> name);

// The composition `asset:fragment/ordinal` names, three decimal fields under
// the database's identity; null for any other spelling, a field past its id
// width (asset and fragment 24 bits, the ordinal n2io::kMaxOrdinal) or an empty database.
DNA3TOOLS_API n2io::PersistentId parseCompositionId(const dna3::DNA& database, av::ConstArrayView<char> text);

// The verdict on one composition: the composition it is on, the resolver's
// verdict, the loaded set's completeness, the validation tallies and
// whether the validation judged (verify alone fills them; resolve leaves
// the tallies zero and `judged` true). True when the resolver answered Ok,
// the set is Complete, the validation judged and no validation Error was
// tallied: a Cancelled or an Incomplete answer reads false, as a refusal
// does.
struct ComposeReport {
    n2io::PersistentId composition;
    dna3algo::Result bindings;
    dna3algo::Completeness completeness;
    std::uint32_t errors;
    std::uint32_t warnings;
    bool judged;

    ComposeReport() :
        composition{},
        bindings{dna3algo::Status::Ok, 0u},
        completeness{dna3algo::Completeness::Complete},
        errors{0u},
        warnings{0u},
        judged{true} {
    }

    explicit operator bool() const {
        return errors == 0u && judged && completeness == dna3algo::Completeness::Complete &&
               bindings.status == dna3algo::Status::Ok;
    }
};

namespace impl {

// Ok, or ValidationFailed on an Error the sink was handed, kept or dropped
// by verify.
inline bool validateJudged(const dna3algo::Result& validated, bool errorHanded) {
    return validated.status == dna3algo::Status::Ok || (validated.status == dna3algo::Status::ValidationFailed && errorHanded);
}

}  // namespace impl

// The completeness over the loaded set and dna3algo::bindingsOf, its
// bindings delivered to `enumerator` (null: to no one) - one that stops
// the delivery leaves `bindings` Cancelled; runs no validation, trusting a
// validated database.
DNA3TOOLS_API ComposeReport resolveComposition(const dna3::DNA& database,
                                               n2io::PersistentId composition,
                                               dna3algo::BindingEnumerator* enumerator = nullptr,
                                               pma::MemoryResource* memRes = nullptr);

// dna3algo::validate over the database under a scope over the compositions
// unit that admits, of its objects, `composition` alone - no other
// composition's finding is reported - with the writers kind off, every
// Whole-extent finding dropped but StructuralInvalid, DuplicatePartition
// and the DescriptorMismatch naming `composition`, its members'
// conventions; the kept findings go to `sink`, which may be null, and the
// report counts what the walk delivered before `sink` stopped it and
// whether the walk judged. Then resolveComposition.
DNA3TOOLS_API ComposeReport verifyComposition(const dna3::DNA& database,
                                              n2io::PersistentId composition,
                                              dna3algo::IssueSink* sink = nullptr,
                                              dna3algo::BindingEnumerator* enumerator = nullptr,
                                              pma::MemoryResource* memRes = nullptr);

}  // namespace dna3tools
