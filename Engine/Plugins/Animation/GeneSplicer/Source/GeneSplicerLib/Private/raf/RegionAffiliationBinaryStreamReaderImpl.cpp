// Copyright Epic Games, Inc. All Rights Reserved.

#include "raf/RegionAffiliationBinaryStreamReaderImpl.h"

#include "raf/BoundedInputArchive.h"
#include "raf/RegionAffiliation.h"
#include "raf/TypeDefs.h"

namespace raf {

RegionAffiliationBinaryStreamReader::~RegionAffiliationBinaryStreamReader() = default;

RegionAffiliationBinaryStreamReader* RegionAffiliationBinaryStreamReader::create(BoundedIOStream* stream,
                                                                                 MemoryResource* memRes) {
    PolyAllocator<RegionAffiliationBinaryStreamReaderImpl> alloc{memRes};
    return alloc.newObject(stream, memRes);
}

void RegionAffiliationBinaryStreamReader::destroy(RegionAffiliationBinaryStreamReader* instance) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
    auto reader = static_cast<RegionAffiliationBinaryStreamReaderImpl*>(instance);
    PolyAllocator<RegionAffiliationBinaryStreamReaderImpl> alloc{reader->getMemoryResource()};
    alloc.deleteObject(reader);
}

RegionAffiliationBinaryStreamReaderImpl::RegionAffiliationBinaryStreamReaderImpl(BoundedIOStream* stream_,
                                                                                 MemoryResource* memRes_) :
    BaseImpl{memRes_},
    ReaderImpl{memRes_},
    stream{stream_} {
}

void RegionAffiliationBinaryStreamReaderImpl::read() {
    status.reset();
    trio::StreamScope scope{stream};
    if (!Status::isOk()) {
        status.set(IOError, Status::get().message);
        return;
    }
    BoundedInputArchive archive{stream};
    archive >> regionAffiliation;

    // The archive's verdict comes first: a container clamped by boundSize() is the root cause of any short read that
    // follows it, so the file is invalid data rather than an I/O failure.
    if (!archive.isOk()) {
        status.set(InvalidDataError);
        return;
    }

    if (!Status::isOk()) {
        return;
    }

    if (!regionAffiliation.signature.matches()) {
        status.set(SignatureMismatchError,
                   regionAffiliation.signature.value.expected.data(),
                   regionAffiliation.signature.value.got.data());
        return;
    }

    if (!regionAffiliation.version.supported()) {
        status.set(VersionMismatchError, regionAffiliation.version.generation, regionAffiliation.version.version);
        return;
    }

    if (!regionAffiliation.isValid()) {
        status.set(InvalidDataError);
        return;
    }
}

}  // namespace raf
