// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <arrayview/ArrayView.h>
#include <arrayview/StringView.h>
#include <n2io/Buffer.h>
#include <pma/MemoryResource.h>
#include <pma/PolyAllocator.h>
#include <pma/ScopedPtr.h>
#include <trio/Stream.h>
#include <trio/streams/FileStream.h>
#include <trio/streams/MemoryMappedFileStream.h>
#include <trio/streams/MemoryStream.h>

namespace dna3 {

using n2io::Buffer;
using trio::BoundedIOStream;
using trio::FileStream;
using trio::MemoryMappedFileStream;
using trio::MemoryStream;

// Targeted using-declarations only: a header-wide `using namespace`
// would leak every av/pma name into includers and perturb overload
// resolution.
using av::ArrayView;
using av::StringView;

using pma::FactoryDestroy;
using pma::makeScoped;
using pma::MemoryResource;
using pma::PolyAllocator;
using pma::PolyAllocatorCreate;
using pma::PolyAllocatorDestroy;
using pma::PolyAllocatorDynamicDestroy;
using pma::ScopedPtr;

}  // namespace dna3
