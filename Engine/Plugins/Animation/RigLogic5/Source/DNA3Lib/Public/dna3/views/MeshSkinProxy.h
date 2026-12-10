// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Defs.h"
#include "dna3/Macros.h"

#include <n2io/Buffer.h>
#include <n2io/PersistentId.h>
#include <n2io/TypeDefs.h>

#include <cstdint>
#include <type_traits>

namespace dna3 {

struct MeshSkin;

}  // namespace dna3

namespace n2io {

DNA3_IGNORE_DLL_INTERFACE_PUSH

// One mesh's skin influences, compressed-sparse: flat pools (`weights()`,
// `jointIds()`) plus a per-vertex (offset, length) lookup - vertex v's
// influences are `weights()[influenceOffsets()[v] + i]` paired with
// `jointIds()[influenceOffsets()[v] + i]` for i in [0,
// influenceLengths()[v]).
template<typename T>
class Proxy<T, n2io::EnableProxyFor<T, dna3::MeshSkin>> {
    using TPersistentId = n2io::ConstAs<PersistentId, T>;
    using TFloat = n2io::ConstAs<float, T>;
    using TUint32 = n2io::ConstAs<std::uint32_t, T>;

public:
    using TImage = typename std::conditional<std::is_const<T>::value, const ResidentImage*, ResidentImage*>::type;

    DNA3API_TEMPLATE_MEMBER Proxy(TImage image_, AbsOffType offset_, const GenerationGate* parent = nullptr);

    DNA3API_TEMPLATE_MEMBER bool valid() const;

    DNA3API_TEMPLATE_MEMBER TPersistentId& meshId() const;

    DNA3API_TEMPLATE_MEMBER Buffer<TUint32> influenceOffsets() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TUint32> influenceLengths() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TFloat> weights() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TPersistentId> jointIds() const;

private:
    TImage image;
    AbsOffType offset;
    GenerationGate gate;
};

extern template class DNA3API_TEMPLATE_DECL Proxy<dna3::MeshSkin>;
extern template class DNA3API_TEMPLATE_DECL Proxy<const dna3::MeshSkin>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<dna3::MeshSkin>>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<const dna3::MeshSkin>>;
DNA3_IGNORE_DLL_INTERFACE_POP

}  // namespace n2io
