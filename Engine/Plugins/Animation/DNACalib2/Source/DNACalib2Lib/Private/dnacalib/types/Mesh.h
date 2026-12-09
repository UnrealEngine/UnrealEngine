// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <dnacalib/TypeDefs.h>

namespace dnac2 {

class Mesh {
public:
    using value_type = fvec3;
    using pointer_type = value_type*;
    using const_pointer_type = const value_type*;
    using allocator_type = pma::PolyAllocator<value_type>;
    using container_type = Vector<value_type, allocator_type>;
    using iterator = typename container_type::iterator;
    using const_iterator = typename container_type::const_iterator;
    using reverse_iterator = typename container_type::reverse_iterator;
    using const_reverse_iterator = typename container_type::const_reverse_iterator;

public:
    explicit Mesh(const allocator_type& alloc);
    Mesh(const container_type& positions_, const allocator_type& alloc);

    explicit Mesh(container_type&& positions_);
    Mesh(std::initializer_list<value_type> positions_, const allocator_type& alloc);
    Mesh(iterator begin, iterator end, const allocator_type& alloc);
    Mesh(const_iterator begin, const_iterator end, const allocator_type& alloc);
    Mesh(pointer_type begin, pointer_type end, const allocator_type& alloc);
    Mesh(const_pointer_type begin, const_pointer_type end, const allocator_type& alloc);

    Mesh(std::uint32_t vertexCount, const allocator_type& alloc);

    Mesh(const Mesh& mesh, const allocator_type& alloc);
    Mesh(Mesh&& mesh, const allocator_type& alloc);

    value_type& operator[](std::uint32_t i);

    const value_type& operator[](std::uint32_t i) const;

    void delta(const Mesh& target, Mesh& result) const;

    std::uint32_t getVertexCount() const;

    value_type* data();
    const value_type* data() const;

    iterator begin() noexcept;
    iterator end() noexcept;

    reverse_iterator rbegin() noexcept;
    reverse_iterator rend() noexcept;

    const_iterator cbegin() const noexcept;
    const_iterator cend() const noexcept;

    const_reverse_iterator crbegin() const noexcept;
    const_reverse_iterator crend() const noexcept;

private:
    container_type positions;
};

}  // namespace dnac2
