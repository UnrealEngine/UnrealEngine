// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/Mesh.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace dnac2 {

Mesh::Mesh(const allocator_type& alloc) :
    positions{alloc} {
}

Mesh::Mesh(const container_type& positions_, const allocator_type& alloc) :
    positions{positions_, alloc} {
}

Mesh::Mesh(container_type&& positions_) :
    positions{std::move(positions_)} {
}

Mesh::Mesh(std::initializer_list<fvec3> positions_, const allocator_type& alloc) :
    positions{positions_, alloc} {
}

Mesh::Mesh(iterator begin, iterator end, const allocator_type& alloc) :
    positions{begin, end, alloc} {
}

Mesh::Mesh(const_iterator begin, const_iterator end, const allocator_type& alloc) :
    positions{begin, end, alloc} {
}

Mesh::Mesh(pointer_type begin, pointer_type end, const allocator_type& alloc) :
    positions{begin, end, alloc} {
}

Mesh::Mesh(const_pointer_type begin, const_pointer_type end, const allocator_type& alloc) :
    positions{begin, end, alloc} {
}

Mesh::Mesh(std::uint32_t vertexCount, const allocator_type& alloc) :
    positions{vertexCount, {}, alloc} {
}

Mesh::Mesh(const Mesh& mesh, const allocator_type& alloc) :
    positions{mesh.positions, alloc} {
}

Mesh::Mesh(Mesh&& mesh, const allocator_type& alloc) :
    positions{std::move(mesh.positions), alloc} {
}

void Mesh::delta(const Mesh& target, Mesh& result) const {
    assert(getVertexCount() == target.getVertexCount());
    result.positions.resize(positions.size());
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(positions.size()); i++) {
        result.positions[i] = target[i] - positions[i];
    }
}

fvec3& Mesh::operator[](std::uint32_t i) {
    assert(i < positions.size());
    return positions[i];
}

const fvec3& Mesh::operator[](std::uint32_t i) const {
    assert(i < positions.size());
    return positions[i];
}

Mesh::value_type* Mesh::data() {
    return positions.data();
}

const Mesh::value_type* Mesh::data() const {
    return positions.data();
}

Mesh::iterator Mesh::begin() noexcept {
    return positions.begin();
}

Mesh::iterator Mesh::end() noexcept {
    return positions.end();
}

Mesh::reverse_iterator Mesh::rbegin() noexcept {
    return positions.rbegin();
}

Mesh::reverse_iterator Mesh::rend() noexcept {
    return positions.rend();
}

Mesh::const_iterator Mesh::cbegin() const noexcept {
    return positions.cbegin();
}

Mesh::const_iterator Mesh::cend() const noexcept {
    return positions.cend();
}

Mesh::const_reverse_iterator Mesh::crbegin() const noexcept {
    return positions.crbegin();
}

Mesh::const_reverse_iterator Mesh::crend() const noexcept {
    return positions.crend();
}

std::uint32_t Mesh::getVertexCount() const {
    return static_cast<std::uint32_t>(positions.size());
}

}  // namespace dnac2
