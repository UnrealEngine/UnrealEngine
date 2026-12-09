// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/AnimatedMapReader.h"
#include "rdf/ControlReader.h"
#include "rdf/DNAJointGroupReader.h"
#include "rdf/Defs.h"
#include "rdf/DescriptorReader.h"
#include "rdf/ExpressionReader.h"
#include "rdf/FunctionReader.h"
#include "rdf/JointGroupReader.h"
#include "rdf/JointReader.h"
#include "rdf/LODReader.h"
#include "rdf/MeshReader.h"
#include "rdf/MixRegionReader.h"
#include "rdf/PSDDefinitionReader.h"
#include "rdf/PSDNetReader.h"
#include "rdf/RBFReader.h"
#include "rdf/RegionReader.h"
#include "rdf/ShaderReader.h"
#include "rdf/SkinTransferReader.h"
#include "rdf/SplitJointsReader.h"
#include "rdf/SplitMapReader.h"
#include "rdf/SymmetryReader.h"
#include "rdf/TextureMapReader.h"
#include "rdf/TextureMapTypeReader.h"
#include "rdf/TextureMaskReader.h"
#include "rdf/TwistSwingReader.h"

namespace rdf {

class RDFAPI_TYPE RigDefinitionReader : public DescriptorReader,
                                        public ControlReader,
                                        public JointReader,
                                        public JointGroupReader,
                                        public DNAJointGroupReader,
                                        public RegionReader,
                                        public TextureMaskReader,
                                        public TextureMapTypeReader,
                                        public TextureMapReader,
                                        public ShaderReader,
                                        public MeshReader,
                                        public AnimatedMapReader,
                                        public SplitJointsReader,
                                        public SplitMapReader,
                                        public SplitExpressionFunctionReader,
                                        public SubtractExpressionFunctionReader,
                                        public SumExpressionFunctionReader,
                                        public PhaseExpressionFunctionReader,
                                        public ExpressionReader,
                                        public PSDDefinitionReader,
                                        public PSDNetReader,
                                        public LODReader,
                                        public MixRegionReader,
                                        public SymmetryReader,
                                        public RBFSolverReader,
                                        public RBFPoseReader,
                                        public TwistReader,
                                        public SwingReader,
                                        public SkinTransferReader {
public:
    RDFAPI_MEMBER ~RigDefinitionReader() override;

    virtual void validate() const = 0;
};

}  // namespace rdf
