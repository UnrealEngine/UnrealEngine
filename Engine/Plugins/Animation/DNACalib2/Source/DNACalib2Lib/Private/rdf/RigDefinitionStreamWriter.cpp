// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdf/RigDefinitionStreamWriter.h"
#include "rdf/RigDefinitionStreamWriterStatus.h"

#ifdef __clang__
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wglobal-constructors"
#endif

namespace rdf {

DescriptorWriter::~DescriptorWriter() = default;
ControlWriter::~ControlWriter() = default;
JointWriter::~JointWriter() = default;
JointGroupWriter::~JointGroupWriter() = default;
RegionWriter::~RegionWriter() = default;
TextureMaskWriter::~TextureMaskWriter() = default;
TextureMapTypeWriter::~TextureMapTypeWriter() = default;
TextureMapWriter::~TextureMapWriter() = default;
ShaderWriter::~ShaderWriter() = default;
MeshWriter::~MeshWriter() = default;
AnimatedMapWriter::~AnimatedMapWriter() = default;
SplitJointsWriter::~SplitJointsWriter() = default;
SplitMapWriter::~SplitMapWriter() = default;
SplitExpressionFunctionWriter::~SplitExpressionFunctionWriter() = default;
SubtractExpressionFunctionWriter::~SubtractExpressionFunctionWriter() = default;
SumExpressionFunctionWriter::~SumExpressionFunctionWriter() = default;
PhaseExpressionFunctionWriter::~PhaseExpressionFunctionWriter() = default;
ExpressionWriter::~ExpressionWriter() = default;
PSDDefinitionWriter::~PSDDefinitionWriter() = default;
PSDNetWriter::~PSDNetWriter() = default;
LODWriter::~LODWriter() = default;
MixRegionWriter::~MixRegionWriter() = default;
SymmetryWriter::~SymmetryWriter() = default;
RBFSolverWriter::~RBFSolverWriter() = default;
RBFPoseWriter::~RBFPoseWriter() = default;
TwistWriter::~TwistWriter() = default;
SwingWriter::~SwingWriter() = default;
SkinTransferWriter::~SkinTransferWriter() = default;
RigDefinitionWriter::~RigDefinitionWriter() = default;
RigDefinitionStreamWriter::~RigDefinitionStreamWriter() = default;

const sc::StatusCode RigDefinitionStreamWriter::IOError{2201, "%s"};

sc::StatusProvider RigDefinitionStreamWriterStatus::status{RigDefinitionStreamWriter::IOError};

}  // namespace rdf

#ifdef __clang__
    #pragma clang diagnostic pop
#endif
