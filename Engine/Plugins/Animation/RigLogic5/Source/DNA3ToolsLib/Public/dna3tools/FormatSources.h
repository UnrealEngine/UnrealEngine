// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include <dna3tools/Defs.h>
#include <dna3tools/Format.h>

#include <dna3/Access.h>
#include <dna3/Fragment.h>

#include <n2io/Buffer.h>
#include <n2io/Image.h>
#include <n2io/Macros.h>
#include <n2io/PersistentId.h>
#include <n2io/TypeDefs.h>

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cstdint>
#include <type_traits>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace dna3tools {

// The format-source unit's columns over a fragment. Entry i is one format that authored the
// fragment, the entries in ascending format order and a format at most
// once: the generation and version its file's header states (0 = the format
// states none), the database's maximum LOD and its complexity. An import
// writes its format's entry first; "the format authored the fragment" is
// this entry and nothing else.
template<class TAccess>
class FormatSources {
public:
    using Fragment =
        typename std::conditional<std::is_same<TAccess, dna3::ReadWrite>::value, dna3::Fragment, const dna3::Fragment>::type;
    using Image = typename std::
        conditional<std::is_same<TAccess, dna3::ReadWrite>::value, n2io::ResidentImage, const n2io::ResidentImage>::type;

    // A null fragment is a defect: an assert guard, no Release branch.
    DNA3TOOLS_API_TEMPLATE_MEMBER explicit FormatSources(Fragment* fragment);

    DNA3TOOLS_API_TEMPLATE_MEMBER n2io::Buffer<dna3::AccessAs<Format, TAccess>> formatTags() const;
    DNA3TOOLS_API_TEMPLATE_MEMBER n2io::Buffer<dna3::AccessAs<std::uint16_t, TAccess>> fileGenerations() const;
    DNA3TOOLS_API_TEMPLATE_MEMBER n2io::Buffer<dna3::AccessAs<std::uint16_t, TAccess>> fileVersions() const;
    DNA3TOOLS_API_TEMPLATE_MEMBER n2io::Buffer<dna3::AccessAs<std::uint16_t, TAccess>> databaseMaxLODs() const;
    DNA3TOOLS_API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<dna3::AccessAs<char, TAccess>>> databaseComplexities() const;

private:
    Image* image_;
};

extern template class DNA3TOOLS_API_TEMPLATE_DECL FormatSources<dna3::ReadWrite>;
extern template class DNA3TOOLS_API_TEMPLATE_DECL FormatSources<dna3::ReadOnly>;

}  // namespace dna3tools
