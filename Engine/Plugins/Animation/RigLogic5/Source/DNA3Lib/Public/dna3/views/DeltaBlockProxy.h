// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Defs.h"
#include "dna3/Macros.h"

#include <n2io/Buffer.h>
#include <n2io/PersistentId.h>
#include <n2io/TypeDefs.h>

#include <type_traits>

namespace dna3 {

struct DeltaBlock;
enum class JointAttribute : std::uint8_t;

}  // namespace dna3

namespace n2io {

DNA3_IGNORE_DLL_INTERFACE_PUSH

// Every method is `const`: a Proxy is a non-owning handle whose target
// constness is encoded in T.
template<typename T>
class Proxy<T, n2io::EnableProxyFor<T, dna3::DeltaBlock>> {
    using TPersistentId = n2io::ConstAs<PersistentId, T>;
    using TJointAttribute = n2io::ConstAs<dna3::JointAttribute, T>;
    using TFloat = n2io::ConstAs<float, T>;

public:
    // Mirrors T's constness so const-view lookups route through
    // `Image::get` const.
    using TImage = typename std::conditional<std::is_const<T>::value, const ResidentImage*, ResidentImage*>::type;

    DNA3API_TEMPLATE_MEMBER Proxy(TImage image_, AbsOffType offset_, const GenerationGate* parent = nullptr);

    DNA3API_TEMPLATE_MEMBER bool valid() const;

    DNA3API_TEMPLATE_MEMBER TPersistentId& deltaGroupId() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TPersistentId> jointIds() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TJointAttribute> attributes() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TPersistentId> controlIds() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TFloat> deltas() const;

private:
    TImage image;
    AbsOffType offset;
    GenerationGate gate;
};

extern template class DNA3API_TEMPLATE_DECL Proxy<dna3::DeltaBlock>;
extern template class DNA3API_TEMPLATE_DECL Proxy<const dna3::DeltaBlock>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<dna3::DeltaBlock>>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<const dna3::DeltaBlock>>;
DNA3_IGNORE_DLL_INTERFACE_POP

}  // namespace n2io
