// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/TypeDefs.h"

namespace dnac2 {

class RigValidator {
public:
    static bool validateCompatibility(const RigDefinitionReader* rdfReader, const dna::Reader* dnaReader, MemoryResource* memRes);

private:
    static bool checkDescriptorData(const RigDefinitionReader* rdfReader, const dna::Reader* dnaReader, MemoryResource* memRes);
    static bool checkControlData(const RigDefinitionReader* rdfReader, const dna::Reader* dnaReader, MemoryResource* memRes);
    static bool checkJointData(const RigDefinitionReader* rdfReader, const dna::Reader* dnaReader, MemoryResource* memRes);
    static bool checkMeshData(const RigDefinitionReader* rdfReader, const dna::Reader* dnaReader, MemoryResource* memRes);
    static bool checkLODData(const RigDefinitionReader* rdfReader, const dna::Reader* dnaReader, MemoryResource* memRes);

private:
    static sc::StatusProvider status;
};

}  // namespace dnac2
