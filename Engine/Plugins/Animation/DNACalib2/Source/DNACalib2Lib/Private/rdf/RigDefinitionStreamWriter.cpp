// Copyright Epic Games, Inc. All Rights Reserved.

#include <rdf/RigDefinitionStreamWriter.h>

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

}  // namespace rdf
