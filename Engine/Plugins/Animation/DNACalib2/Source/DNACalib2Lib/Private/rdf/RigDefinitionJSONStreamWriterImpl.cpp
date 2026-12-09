// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <rdf/RigDefinitionJSONStreamWriterImpl.h>

#include "rdf/RigDefinition.h"
#include "rdf/TypeDefs.h"

#include <trio/utils/FailurePreservingStreamWrapper.h>
#include <trio/utils/StreamScope.h>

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
    stream.reset();
    {
        // The scope closes through the wrapper, so the close that writes back what the stream holds is judged too
        trio::StreamScope scope{&stream};
        if (scope.status()) {
            terse::JSONOutputArchive<trio::FailurePreservingStreamWrapper> archive{&stream, indentWidth};
            archive << rigDefinition;
            archive.sync();
        }
    }
    if (stream.failure() != trio::Status::Ok) {
        status.set(IOError, trio::statusName(stream.failure()));
    }
}

}  // namespace rdf
