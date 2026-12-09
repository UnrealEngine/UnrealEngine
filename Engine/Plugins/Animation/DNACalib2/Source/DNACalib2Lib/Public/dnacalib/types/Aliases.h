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
#include <pma/PolyAllocator.h>
#include <pma/ScopedPtr.h>
#include <pma/resources/AlignedMemoryResource.h>
#include <pma/resources/ArenaMemoryResource.h>
#include <pma/resources/DefaultMemoryResource.h>
#include <rdf/RigDefinitionBinaryStreamReader.h>
#include <rdf/RigDefinitionBinaryStreamWriter.h>
#include <rdf/RigDefinitionJSONStreamReader.h>
#include <rdf/RigDefinitionJSONStreamWriter.h>
#include <rdf/RigDefinitionStreamReader.h>
#include <rdf/RigDefinitionStreamWriter.h>
#include <status/Status.h>
#include <status/StatusCode.h>
#include <tdm/TDM.h>
#include <trio/Stream.h>
#include <trio/streams/FileStream.h>
#include <trio/streams/MemoryMappedFileStream.h>
#include <trio/streams/MemoryStream.h>

namespace dnac2 {

using dna::ArrayView;
using dna::BinaryStreamReader;
using dna::BinaryStreamWriter;
using dna::ConstArrayView;
using dna::DataLayer;
using dna::Delta;
using dna::Reader;
using dna::RotationUnit;
using dna::StreamReader;
using dna::StreamWriter;
using dna::StringView;
using dna::TranslationUnit;
using dna::Vector3;
using dna::Writer;
using rdf::RigDefinitionBinaryStreamReader;
using rdf::RigDefinitionBinaryStreamWriter;
using rdf::RigDefinitionJSONStreamReader;
using rdf::RigDefinitionJSONStreamWriter;
using rdf::RigDefinitionReader;
using rdf::RigDefinitionStreamReader;
using rdf::RigDefinitionStreamWriter;
using rdf::RigDefinitionWriter;
using sc::Status;
using sc::StatusCode;
using trio::BoundedIOStream;
using trio::FileStream;
using trio::MemoryMappedFileStream;
using trio::MemoryStream;
using deg = tdm::fdeg;
using rad = tdm::frad;
using deg3 = tdm::fdeg3;
using rad3 = tdm::frad3;
using dna::UnknownLayerPolicy;
using tdm::fvec3;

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
using pma::PolyAllocator;
using pma::ScopedPtr;

}  // namespace dnac2
