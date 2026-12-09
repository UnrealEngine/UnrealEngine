// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <rdf/RigDefinitionBinaryStreamWriterImpl.h>

#include "rdf/RigDefinition.h"
#include "rdf/TypeDefs.h"

#include <trio/utils/FailurePreservingStreamWrapper.h>
#include <trio/utils/StreamScope.h>

namespace rdf {

RigDefinitionBinaryStreamWriter::~RigDefinitionBinaryStreamWriter() = default;

RigDefinitionBinaryStreamWriter* RigDefinitionBinaryStreamWriter::create(BoundedIOStream* stream, MemoryResource* memRes) {
    PolyAllocator<RigDefinitionBinaryStreamWriterImpl> alloc{memRes};
    return alloc.newObject(stream, memRes);
}

void RigDefinitionBinaryStreamWriter::destroy(RigDefinitionBinaryStreamWriter* instance) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    auto writer = static_cast<RigDefinitionBinaryStreamWriterImpl*>(instance);
    PolyAllocator<RigDefinitionBinaryStreamWriterImpl> alloc{writer->getMemoryResource()};
    alloc.deleteObject(writer);
}

RigDefinitionBinaryStreamWriterImpl::RigDefinitionBinaryStreamWriterImpl(BoundedIOStream* stream_, MemoryResource* memRes_) :
    BaseImpl{memRes_},
    WriterImpl{memRes_},
    stream{stream_} {
}

void RigDefinitionBinaryStreamWriterImpl::write() {
    status.reset();
    stream.reset();
    {
        // The scope closes through the wrapper, so the close that writes back what the stream holds is judged too
        trio::StreamScope scope{&stream};
        if (scope.status()) {
            terse::BinaryOutputArchive<trio::FailurePreservingStreamWrapper> archive{&stream};
            archive << rigDefinition;
            archive.sync();
        }
    }
    if (stream.failure() != trio::Status::Ok) {
        status.set(IOError, trio::statusName(stream.failure()));
    }
}

}  // namespace rdf
