// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

// dna3tools reader-API comparison API: equality checks that walk EVERY stored
// getter - and a reader's derived views where both readers' files clear the
// bounds those views are read under - and accumulate every divergence, each
// categorized, rather than aborting at the first mismatch - so a caller can
// tell genuine loss (Content) from mere re-encoding (Order / Repr).

#include <dna3tools/Defs.h>
#include <dna3tools/Report.h>

#include <dna/Reader.h>

#include <rdf/RigDefinitionReader.h>

namespace dna3tools {

// Compare two DNA readers across every layer the converter carries: `a` is
// the reference side (a round trip's source) and `b` the side judged
// against it. Every divergence is APPENDED to `report` (null: nothing is
// compared); an entry's "expected" is a's value and its "got" b's, and
// every direction-aware verdict reads the pair in that order. Scratch
// memory is the report's resource.
DNA3TOOLS_API void compareDNAReaders(const dna::Reader& a, const dna::Reader& b, Report* report);

// Same contract as compareDNAReaders, for two RDF readers (schema-native plus
// behavior-math layers).
DNA3TOOLS_API void compareRDFReaders(const rdf::RigDefinitionReader& a, const rdf::RigDefinitionReader& b, Report* report);

}  // namespace dna3tools
