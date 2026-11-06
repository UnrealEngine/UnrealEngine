// Copyright Epic Games, Inc. All Rights Reserved.

#include <rdf/RigDefinitionBinaryStreamWriterImpl.h>

#include "rdf/RigDefinition.h"
#include "rdf/TypeDefs.h"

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
    trio::StreamScope scope{stream};
    if (!Status::isOk()) {
        status.set(IOError, Status::get().message);
        return;
    }
    terse::BinaryOutputArchive<BoundedIOStream> archive{stream};
    archive << rigDefinition;
    archive.sync();
}

}  // namespace rdf
