// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <dna/BinaryStreamReader.h>
#include <dna/BinaryStreamWriter.h>
#include <dna/Configuration.h>
#include <dna/StreamReader.h>
#include <dna/StreamWriter.h>
#include <dna/types/Aliases.h>
#include <dna/types/Vector3.h>
#include <pma/MemoryResource.h>
#include <pma/ScopedPtr.h>
#include <pma/resources/AlignedMemoryResource.h>
#include <pma/resources/ArenaMemoryResource.h>
#include <pma/resources/DefaultMemoryResource.h>
#include <status/Status.h>
#include <status/StatusCode.h>
#include <trio/Stream.h>
#include <trio/streams/FileStream.h>
#include <trio/streams/MemoryMappedFileStream.h>
#include <trio/streams/MemoryStream.h>
#include <trio/types/Status.h>

namespace dnac {

using dna::ArrayView;
using dna::BinaryStreamReader;
using dna::BinaryStreamWriter;
using dna::ConstArrayView;
using dna::DataLayer;
using dna::RotationUnit;
using dna::StreamReader;
using dna::StreamWriter;
using dna::StringView;
using dna::TranslationUnit;
using dna::UnknownLayerPolicy;
using dna::Vector3;
using sc::Status;
using trio::BoundedIOStream;
using trio::FileStream;
using trio::MemoryMappedFileStream;
using trio::MemoryStream;
using trio::Result;
using trio::statusName;
// trio::Status under the name the sc::Status alias leaves free
using StreamStatus = trio::Status;

using pma::AlignedMemoryResource;
using pma::ArenaMemoryResource;
using pma::DefaultInstanceCreator;
using pma::DefaultInstanceDestroyer;
using pma::DefaultMemoryResource;
using pma::Delete;
using pma::FactoryCreate;
using pma::FactoryDestroy;
using pma::makeScoped;
using pma::MemoryResource;
using pma::New;
using pma::ScopedPtr;

}  // namespace dnac
