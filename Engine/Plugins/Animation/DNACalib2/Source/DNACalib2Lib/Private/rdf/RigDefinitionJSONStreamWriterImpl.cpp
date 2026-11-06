// Copyright Epic Games, Inc. All Rights Reserved.

#include <rdf/RigDefinitionJSONStreamWriterImpl.h>

#include "rdf/RigDefinition.h"
#include "rdf/TypeDefs.h"

namespace rdf {

RigDefinitionJSONStreamWriter::~RigDefinitionJSONStreamWriter() = default;

RigDefinitionJSONStreamWriter* RigDefinitionJSONStreamWriter::create(BoundedIOStream* stream,
                                                                     std::uint32_t indentWidth,
                                                                     MemoryResource* memRes) {
    PolyAllocator<RigDefinitionJSONStreamWriterImpl> alloc{memRes};
    return alloc.newObject(stream, indentWidth, memRes);
}

void RigDefinitionJSONStreamWriter::destroy(RigDefinitionJSONStreamWriter* instance) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    auto writer = static_cast<RigDefinitionJSONStreamWriterImpl*>(instance);
    PolyAllocator<RigDefinitionJSONStreamWriterImpl> alloc{writer->getMemoryResource()};
    alloc.deleteObject(writer);
}

RigDefinitionJSONStreamWriterImpl::RigDefinitionJSONStreamWriterImpl(BoundedIOStream* stream_,
                                                                     std::uint32_t indentWidth_,
                                                                     MemoryResource* memRes_) :
    BaseImpl{memRes_},
    WriterImpl{memRes_},
    stream{stream_},
    indentWidth{indentWidth_} {
}

void RigDefinitionJSONStreamWriterImpl::write() {
    status.reset();
    trio::StreamScope scope{stream};
    if (!Status::isOk()) {
        status.set(IOError, Status::get().message);
        return;
    }
    terse::JSONOutputArchive<BoundedIOStream> archive{stream, indentWidth};
    archive << rigDefinition;
    archive.sync();
}

}  // namespace rdf
