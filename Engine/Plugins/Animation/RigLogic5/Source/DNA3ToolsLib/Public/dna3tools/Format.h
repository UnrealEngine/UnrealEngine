// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include <dna3/types/Objects.h>

#include <n2io/Introspect.h>
#include <n2io/PersistentId.h>

#include <cstdint>

namespace dna3tools {

// A source format the conversion's units record facts under.
enum class Format : std::uint32_t {
    DNA,
    RDF
};

// The lists a format states that are no dna3 object type's enumeration, in
// dna3's extension range: the parts RDF holds as regions, and as joint
// groups; the nets a format states for PSD controls - DNA's triplet row
// groups, RDF's net records - in the format's own order, each slot the
// control the net computes; the records a format lists in an order of its
// own that are stored with a mesh - RDF's symmetry mesh records and its
// skin transfers, DNA's mesh-to-channel pairs - each slot the mesh the
// record is stored with (the symmetry mesh, the mesh the transfer deforms,
// the pair's mesh), recorded where the chunks read in order do not give
// the format's record order back.
namespace objects {
constexpr n2io::ObjectType RDFRegion{dna3::objects::kExtensionFirst.value};
constexpr n2io::ObjectType RDFJointGroup{static_cast<std::uint16_t>(dna3::objects::kExtensionFirst.value + 1u)};
constexpr n2io::ObjectType PSDNet{static_cast<std::uint16_t>(dna3::objects::kExtensionFirst.value + 2u)};
constexpr n2io::ObjectType RDFSymmetryMesh{static_cast<std::uint16_t>(dna3::objects::kExtensionFirst.value + 3u)};
constexpr n2io::ObjectType RDFSkinTransfer{static_cast<std::uint16_t>(dna3::objects::kExtensionFirst.value + 4u)};
constexpr n2io::ObjectType DNAMeshBlendShapeChannelMapping{static_cast<std::uint16_t>(dna3::objects::kExtensionFirst.value + 5u)};
}  // namespace objects

}  // namespace dna3tools

namespace n2io {

template<>
struct EnumOf<dna3tools::Format> {
    static constexpr const char* name() {
        return "Format";
    }
    static const EnumEntry* entries(std::uint32_t& length) {
        static const EnumEntry list[] = {
            {"DNA", reflect::enumValue(dna3tools::Format::DNA)},
            {"RDF", reflect::enumValue(dna3tools::Format::RDF)},
        };
        length = static_cast<std::uint32_t>(sizeof(list) / sizeof(list[0]));
        return list;
    }
};

}  // namespace n2io
