// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Defs.h"
#include "dna3/Macros.h"
#include "dna3/Types.h"

#include <tdm/Vec.h>

#include <n2io/Buffer.h>
#include <n2io/PersistentId.h>
#include <n2io/TypeDefs.h>

#include <cstdint>
#include <type_traits>

namespace dna3 {

struct MeshGeometry;

}  // namespace dna3

namespace n2io {

DNA3_IGNORE_DLL_INTERFACE_PUSH

// One mesh's geometry. The position / normal / UV pools may differ in
// length: vertex welding shares attributes between distinct
// `vertexLayouts`; `uvs()[s]` is the pool of UV set `uvSetIds()[s]`, every
// set indexed by the one `uvIndex`. Faces are ragged n-gons in
// compressed-sparse form
// (like `MeshSkin`): face f is `faceVertexLayoutIndices()[faceOffsets()[f]
// .. +faceLengths()[f])`, each entry an index into `vertexLayouts`.
template<typename T>
class Proxy<T, n2io::EnableProxyFor<T, dna3::MeshGeometry>> {
    using TPersistentId = n2io::ConstAs<PersistentId, T>;
    using TVec2 = n2io::ConstAs<tdm::fvec2, T>;
    using TVec3 = n2io::ConstAs<tdm::fvec3, T>;
    using TUint32 = n2io::ConstAs<std::uint32_t, T>;
    using TVertexLayout = n2io::ConstAs<dna3::VertexLayout, T>;

public:
    using TImage = typename std::conditional<std::is_const<T>::value, const ResidentImage*, ResidentImage*>::type;

    DNA3API_TEMPLATE_MEMBER Proxy(TImage image_, AbsOffType offset_, const GenerationGate* parent = nullptr);

    DNA3API_TEMPLATE_MEMBER bool valid() const;

    DNA3API_TEMPLATE_MEMBER TPersistentId& meshId() const;

    DNA3API_TEMPLATE_MEMBER Buffer<TVec3> positions() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TVec3> normals() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TPersistentId> uvSetIds() const;
    DNA3API_TEMPLATE_MEMBER Buffer<Buffer<TVec2>> uvs() const;

    DNA3API_TEMPLATE_MEMBER Buffer<TVertexLayout> vertexLayouts() const;

    DNA3API_TEMPLATE_MEMBER Buffer<TUint32> faceOffsets() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TUint32> faceLengths() const;
    DNA3API_TEMPLATE_MEMBER Buffer<TUint32> faceVertexLayoutIndices() const;

private:
    TImage image;
    AbsOffType offset;
    GenerationGate gate;
};

extern template class DNA3API_TEMPLATE_DECL Proxy<dna3::MeshGeometry>;
extern template class DNA3API_TEMPLATE_DECL Proxy<const dna3::MeshGeometry>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<dna3::MeshGeometry>>;
extern template class DNA3API_TEMPLATE_DECL Buffer<Proxy<const dna3::MeshGeometry>>;
DNA3_IGNORE_DLL_INTERFACE_POP

}  // namespace n2io
