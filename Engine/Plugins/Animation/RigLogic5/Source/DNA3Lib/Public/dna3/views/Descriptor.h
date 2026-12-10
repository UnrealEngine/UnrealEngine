// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Access.h"
#include "dna3/Defs.h"
#include "dna3/Types.h"

#include <n2io/Buffer.h>
#include <n2io/Image.h>

#include <tdm/CoordSys.h>
#include <tdm/Types.h>

#include <cstdint>
#include <type_traits>

namespace dna3 {

// Forward-declared (DNA.h) to avoid cycling through Fragment.h.
enum class TranslationMeasure : std::uint8_t;
enum class RotationMeasure : std::uint8_t;
enum class FaceWinding : std::uint8_t;

// Singleton DescriptorUnit (UnitId 0): strings as Buffer<T>, convention
// singletons as by-value accessors with set* setters over fixed-size
// members (a deliberate asymmetry with the Buffer columns). Setters exist
// on the read-write handle alone, materialise the unit on demand and
// refuse (false) on a non-Mutable backing. The value accessors return the
// enum's `Invalid` (or a default-constructed tdm value / 0) when the unit
// is absent, and while a streaming backing holds it not resident.
template<class TAccess>
class Descriptor {
    template<class T>
    using IfReadWrite = typename std::enable_if<std::is_same<T, TAccess>::value && std::is_same<T, ReadWrite>::value>::type;

public:
    template<class TOther, EnableAccessNarrowing<TOther, TAccess> = 0>
    Descriptor(const Descriptor<TOther>& other) :
        image_{other.image_} {
    }

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<char, TAccess>> databaseName() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<char, TAccess>> assetName() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<char, TAccess>> fragmentName() const;

    // Parallel arrays: `metadataKeys()[i]` pairs with `metadataValues()[i]`;
    // the author keeps them the same length.
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> metadataKeys() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<n2io::Buffer<AccessAs<char, TAccess>>> metadataValues() const;

    DNA3API_TEMPLATE_MEMBER dna3::TranslationMeasure translationMeasure() const;
    template<class T = TAccess, class = IfReadWrite<T>>
    DNA3API_TEMPLATE_MEMBER bool setTranslationMeasure(dna3::TranslationMeasure value);

    DNA3API_TEMPLATE_MEMBER dna3::RotationMeasure rotationMeasure() const;
    template<class T = TAccess, class = IfReadWrite<T>>
    DNA3API_TEMPLATE_MEMBER bool setRotationMeasure(dna3::RotationMeasure value);

    DNA3API_TEMPLATE_MEMBER tdm::coord_sys coordinateSystem() const;
    template<class T = TAccess, class = IfReadWrite<T>>
    DNA3API_TEMPLATE_MEMBER bool setCoordinateSystem(tdm::coord_sys value);

    DNA3API_TEMPLATE_MEMBER tdm::rot_seq rotationSequence() const;
    template<class T = TAccess, class = IfReadWrite<T>>
    DNA3API_TEMPLATE_MEMBER bool setRotationSequence(tdm::rot_seq value);

    DNA3API_TEMPLATE_MEMBER tdm::rot_sign rotationSigns() const;
    template<class T = TAccess, class = IfReadWrite<T>>
    DNA3API_TEMPLATE_MEMBER bool setRotationSigns(tdm::rot_sign value);

    DNA3API_TEMPLATE_MEMBER dna3::FaceWinding faceWindingOrder() const;
    template<class T = TAccess, class = IfReadWrite<T>>
    DNA3API_TEMPLATE_MEMBER bool setFaceWindingOrder(dna3::FaceWinding value);

    // The DECLARED LOD-axis length, not residency: filtered / split
    // containers keep the original count. 0 = unauthored. The setter refuses a value past
    // `kMaxNumLODs` - false, nothing written, the unit not materialised -
    // so an author cannot set what the UnitLayout gate refuses.
    DNA3API_TEMPLATE_MEMBER std::uint32_t numLODs() const;
    template<class T = TAccess, class = IfReadWrite<T>>
    DNA3API_TEMPLATE_MEMBER bool setNumLODs(std::uint32_t value);

    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<LODRange, TAccess>> lodSpans() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<std::uint32_t, TAccess>> lodGapOffsets() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<std::uint32_t, TAccess>> lodGapLengths() const;
    DNA3API_TEMPLATE_MEMBER n2io::Buffer<AccessAs<LODRange, TAccess>> lodGaps() const;

private:
    template<class>
    friend class Descriptor;
    friend class Fragment;
    friend class LODSets;

    DNA3API_TEMPLATE_MEMBER explicit Descriptor(n2io::ResidentImage* image);

    n2io::ResidentImage* image_;
};

extern template class DNA3API_TEMPLATE_DECL Descriptor<ReadWrite>;
extern template class DNA3API_TEMPLATE_DECL Descriptor<ReadOnly>;

// Member templates are outside the class instantiation.
extern template DNA3API_TEMPLATE_DECL bool Descriptor<ReadWrite>::setTranslationMeasure<ReadWrite, void>(
    dna3::TranslationMeasure);
extern template DNA3API_TEMPLATE_DECL bool Descriptor<ReadWrite>::setRotationMeasure<ReadWrite, void>(dna3::RotationMeasure);
extern template DNA3API_TEMPLATE_DECL bool Descriptor<ReadWrite>::setCoordinateSystem<ReadWrite, void>(tdm::coord_sys);
extern template DNA3API_TEMPLATE_DECL bool Descriptor<ReadWrite>::setRotationSequence<ReadWrite, void>(tdm::rot_seq);
extern template DNA3API_TEMPLATE_DECL bool Descriptor<ReadWrite>::setRotationSigns<ReadWrite, void>(tdm::rot_sign);
extern template DNA3API_TEMPLATE_DECL bool Descriptor<ReadWrite>::setFaceWindingOrder<ReadWrite, void>(dna3::FaceWinding);
extern template DNA3API_TEMPLATE_DECL bool Descriptor<ReadWrite>::setNumLODs<ReadWrite, void>(std::uint32_t);

}  // namespace dna3
