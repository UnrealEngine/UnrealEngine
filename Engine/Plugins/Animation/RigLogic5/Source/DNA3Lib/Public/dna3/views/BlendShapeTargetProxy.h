// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Defs.h"
#include "dna3/Macros.h"

#include <tdm/Vec.h>

#include <n2io/Buffer.h>
#include <n2io/PersistentId.h>
#include <n2io/TypeDefs.h>

#include <cstdint>
#include <type_traits>

namespace dna3 {

struct BlendShapeTarget;

}  // namespace dna3

namespace n2io {

DNA3_IGNORE_DLL_INTERFACE_PUSH

// All blend shape targets of one mesh, compressed-sparse like `MeshSkin`:
// flat pools (`vertexIndices()`, `deltas()`) plus a per-target
// (blendShapeChannelId, offset, length) lookup - target t is the `targetLengths()[t]`
// pool entries from `targetOffsets()[t]`, driving `blendShapeChannelIds()[t]`.
template<typename T>
class Proxy<T, n2io::EnableProxyFor<T, dna3::BlendShapeTarget>> {
    using TPersistentId = n2io::ConstAs<PersistentId, T>;
    using TVec3 = n2io::ConstAs<tdm::fvec3, T>;
    using TUint32 = n2io::ConstAs<std::uint32_t, T>;

public:
    using TImage = typename std::conditional<std::is_const<T>::value, const ResidentImage*, ResidentImage*>::type;

    DNA3API_TEMPLATE_MEMBER Proxy(TImage image_, AbsOffType offset_, const GenerationGate* parent = nullptr);

    DNA3API_TEMPLATE_MEMBER bool valid() const;

    DNA3API_TEMPLATE_MEMBER TPersistentId& meshId() const;

    DNA3API_TEMPLATE_MEMBER Buffer<TPersistentId> blendShapeChannelIds() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TUint32> targetOffsets() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TUint32> targetLengths() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TUint32> vertexIndices() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TVec3> deltas() const;

private:
    TImage image;
    AbsOffType offset;
    GenerationGate gate;
};

extern template class DNA3API_TEMPLATE_DECL Proxy<dna3::BlendShapeTarget>;
extern template class DNA3API_TEMPLATE_DECL Proxy<const dna3::BlendShapeTarget>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<dna3::BlendShapeTarget>>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<const dna3::BlendShapeTarget>>;
DNA3_IGNORE_DLL_INTERFACE_POP

}  // namespace n2io
