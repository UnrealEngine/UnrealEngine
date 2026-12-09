// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <arrayview/ArrayView.h>
#include <arrayview/StringView.h>
#include <pma/MemoryResource.h>
#include <pma/ScopedPtr.h>
#include <status/Status.h>
#include <status/StatusCode.h>
#include <trio/Stream.h>
#include <trio/streams/FileStream.h>
#include <trio/types/Status.h>

namespace raf {

using sc::Status;
using sc::StatusCode;
using trio::BoundedIOStream;
using trio::FileStream;
using trio::Result;
using trio::statusName;
// trio::Status cannot share the name raf::Status holds for sc::Status
using StreamStatus = trio::Status;

using av::ArrayView;
using av::ConstArrayView;
using av::StringView;

using pma::DefaultInstanceCreator;
using pma::DefaultInstanceDestroyer;
using pma::Delete;
using pma::FactoryCreate;
using pma::FactoryDestroy;
using pma::makeScoped;
using pma::MemoryResource;
using pma::New;
using pma::ScopedPtr;

}  // namespace raf
