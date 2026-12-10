// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Defs.h"
#include "dna3/Macros.h"
#include "dna3/Types.h"

#include <n2io/Buffer.h>
#include <n2io/PersistentId.h>
#include <n2io/TypeDefs.h>

#include <tdm/TDM.h>

#include <cstdint>
#include <type_traits>

namespace dna3 {

struct MLTransformScatter;
enum class TranslationMeasure : std::uint8_t;
enum class RotationMeasure : std::uint8_t;

}  // namespace dna3

namespace n2io {

DNA3_IGNORE_DLL_INTERFACE_PUSH

template<typename T>
class Proxy<T, n2io::EnableProxyFor<T, dna3::MLTransformScatter>> {
    using TPersistentId = n2io::ConstAs<PersistentId, T>;
    using TCoordSys = n2io::ConstAs<tdm::coord_sys, T>;
    using TRotSeq = n2io::ConstAs<tdm::rot_seq, T>;
    using TRotSign = n2io::ConstAs<tdm::rot_sign, T>;
    using TTranslationMeasure = n2io::ConstAs<dna3::TranslationMeasure, T>;
    using TRotationMeasure = n2io::ConstAs<dna3::RotationMeasure, T>;
    using TJointAttribute = n2io::ConstAs<dna3::JointAttribute, T>;
    using TUInt32 = n2io::ConstAs<std::uint32_t, T>;

public:
    using TImage = typename std::conditional<std::is_const<T>::value, const ResidentImage*, ResidentImage*>::type;

    DNA3API_TEMPLATE_MEMBER Proxy(TImage image_, AbsOffType offset_, const GenerationGate* parent = nullptr);

    DNA3API_TEMPLATE_MEMBER bool valid() const;

    DNA3API_TEMPLATE_MEMBER TPersistentId& mlOperationId() const;
    DNA3API_TEMPLATE_MEMBER TCoordSys& coordinateSystem() const;
    DNA3API_TEMPLATE_MEMBER TRotSeq& rotationSequence() const;
    DNA3API_TEMPLATE_MEMBER TRotSign& rotationSigns() const;
    DNA3API_TEMPLATE_MEMBER TTranslationMeasure& translationMeasure() const;
    DNA3API_TEMPLATE_MEMBER TRotationMeasure& rotationMeasure() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TPersistentId> outputJointIds() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TJointAttribute> outputAttributes() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TUInt32> sourceIndices() const;

private:
    TImage image;
    AbsOffType offset;
    GenerationGate gate;
};

extern template class DNA3API_TEMPLATE_DECL Proxy<dna3::MLTransformScatter>;
extern template class DNA3API_TEMPLATE_DECL Proxy<const dna3::MLTransformScatter>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<dna3::MLTransformScatter>>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<const dna3::MLTransformScatter>>;
DNA3_IGNORE_DLL_INTERFACE_POP

}  // namespace n2io
