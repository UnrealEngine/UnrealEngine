// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdf/RigDefinitionStreamReader.h"
#include "rdf/RigDefinitionStreamReaderStatus.h"

#include <trio/types/Status.h>

#ifdef __clang__
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wglobal-constructors"
#endif

namespace rdf {

DescriptorReader::~DescriptorReader() = default;
ControlReader::~ControlReader() = default;
JointReader::~JointReader() = default;
JointGroupReader::~JointGroupReader() = default;
DNAJointGroupReader::~DNAJointGroupReader() = default;
RegionReader::~RegionReader() = default;
TextureMaskReader::~TextureMaskReader() = default;
TextureMapTypeReader::~TextureMapTypeReader() = default;
TextureMapReader::~TextureMapReader() = default;
ShaderReader::~ShaderReader() = default;
MeshReader::~MeshReader() = default;
AnimatedMapReader::~AnimatedMapReader() = default;
SplitJointsReader::~SplitJointsReader() = default;
SplitMapReader::~SplitMapReader() = default;
SplitExpressionFunctionReader::~SplitExpressionFunctionReader() = default;
SubtractExpressionFunctionReader::~SubtractExpressionFunctionReader() = default;
SumExpressionFunctionReader::~SumExpressionFunctionReader() = default;
PhaseExpressionFunctionReader::~PhaseExpressionFunctionReader() = default;
ExpressionReader::~ExpressionReader() = default;
PSDDefinitionReader::~PSDDefinitionReader() = default;
PSDNetReader::~PSDNetReader() = default;
LODReader::~LODReader() = default;
MixRegionReader::~MixRegionReader() = default;
SymmetryReader::~SymmetryReader() = default;
RBFSolverReader::~RBFSolverReader() = default;
RBFPoseReader::~RBFPoseReader() = default;
TwistReader::~TwistReader() = default;
SwingReader::~SwingReader() = default;
SkinTransferReader::~SkinTransferReader() = default;
RigDefinitionReader::~RigDefinitionReader() = default;
RigDefinitionStreamReader::~RigDefinitionStreamReader() = default;

const sc::StatusCode RigDefinitionStreamReader::IOError{2001, "%s"};

const sc::StatusCode RigDefinitionStreamReader::SignatureMismatchError{
    2002,
    "RigDefinition signature mismatched, expected %.3s, got %.3s"};
const sc::StatusCode RigDefinitionStreamReader::VersionMismatchError{
    2003,
    "RigDefinition version mismatched, expected %hu.%hu, got %hu.%hu"};
const sc::StatusCode RigDefinitionStreamReader::InvalidDataError{2004, "RigDefinition data is invalid"};

sc::StatusProvider RigDefinitionStreamReaderStatus::status{RigDefinitionStreamReader::IOError,
                                                           RigDefinitionStreamReader::SignatureMismatchError,
                                                           RigDefinitionStreamReader::VersionMismatchError,
                                                           RigDefinitionStreamReader::InvalidDataError};

bool RigDefinitionStreamReaderStatus::isIOFailure(trio::Status streamVerdict) {
    return (streamVerdict != trio::Status::Ok) && (streamVerdict != trio::Status::OutOfBounds);
}

}  // namespace rdf

#ifdef __clang__
    #pragma clang diagnostic pop
#endif
