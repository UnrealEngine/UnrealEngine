// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "raf/RegionAffiliationBinaryStreamWriterImpl.h"

#include "raf/RegionAffiliation.h"
#include "raf/TypeDefs.h"

#include <trio/utils/FailurePreservingStreamWrapper.h>
#include <trio/utils/StreamScope.h>

namespace raf {

RegionAffiliationBinaryStreamWriter::~RegionAffiliationBinaryStreamWriter() = default;

RegionAffiliationBinaryStreamWriter* RegionAffiliationBinaryStreamWriter::create(BoundedIOStream* stream,
                                                                                 MemoryResource* memRes) {
    PolyAllocator<RegionAffiliationBinaryStreamWriterImpl> alloc{memRes};
    return alloc.newObject(stream, memRes);
}

void RegionAffiliationBinaryStreamWriter::destroy(RegionAffiliationBinaryStreamWriter* instance) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    auto writer = static_cast<RegionAffiliationBinaryStreamWriterImpl*>(instance);
    PolyAllocator<RegionAffiliationBinaryStreamWriterImpl> alloc{writer->getMemoryResource()};
    alloc.deleteObject(writer);
}

RegionAffiliationBinaryStreamWriterImpl::RegionAffiliationBinaryStreamWriterImpl(BoundedIOStream* stream_,
                                                                                 MemoryResource* memRes_) :
    BaseImpl{memRes_},
    WriterImpl{memRes_},
    stream{stream_} {
}

void RegionAffiliationBinaryStreamWriterImpl::write() {
    status.reset();
    stream.reset();
    {
        // The scope closes through the wrapper, so the close that writes back what the stream holds is judged too
        trio::StreamScope scope{&stream};
        if (scope.status()) {
            terse::BinaryOutputArchive<trio::FailurePreservingStreamWrapper> archive{&stream};
            archive << regionAffiliation;
            archive.sync();
        }
    }
    if (stream.failure() != trio::Status::Ok) {
        status.set(IOError, trio::statusName(stream.failure()));
    }
}

}  // namespace raf
