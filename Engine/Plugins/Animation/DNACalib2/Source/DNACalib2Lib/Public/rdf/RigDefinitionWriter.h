// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/AnimatedMapWriter.h"
#include "rdf/ControlWriter.h"
#include "rdf/Defs.h"
#include "rdf/DescriptorWriter.h"
#include "rdf/ExpressionWriter.h"
#include "rdf/FunctionWriter.h"
#include "rdf/JointGroupWriter.h"
#include "rdf/JointWriter.h"
#include "rdf/LODWriter.h"
#include "rdf/MeshWriter.h"
#include "rdf/MixRegionWriter.h"
#include "rdf/PSDDefinitionWriter.h"
#include "rdf/PSDNetWriter.h"
#include "rdf/RBFWriter.h"
#include "rdf/RegionWriter.h"
#include "rdf/ShaderWriter.h"
#include "rdf/SkinTransferWriter.h"
#include "rdf/SplitJointsWriter.h"
#include "rdf/SplitMapWriter.h"
#include "rdf/SymmetryWriter.h"
#include "rdf/TextureMapTypeWriter.h"
#include "rdf/TextureMapWriter.h"
#include "rdf/TextureMaskWriter.h"
#include "rdf/TwistSwingWriter.h"

namespace rdf {

class RigDefinitionReader;

class RDFAPI_TYPE RigDefinitionWriter : public DescriptorWriter,
                                        public ControlWriter,
                                        public JointWriter,
                                        public JointGroupWriter,
                                        public RegionWriter,
                                        public TextureMaskWriter,
                                        public TextureMapTypeWriter,
                                        public TextureMapWriter,
                                        public ShaderWriter,
                                        public MeshWriter,
                                        public AnimatedMapWriter,
                                        public SplitJointsWriter,
                                        public SplitMapWriter,
                                        public SplitExpressionFunctionWriter,
                                        public SubtractExpressionFunctionWriter,
                                        public SumExpressionFunctionWriter,
                                        public PhaseExpressionFunctionWriter,
                                        public ExpressionWriter,
                                        public PSDDefinitionWriter,
                                        public PSDNetWriter,
                                        public LODWriter,
                                        public MixRegionWriter,
                                        public SymmetryWriter,
                                        public RBFSolverWriter,
                                        public RBFPoseWriter,
                                        public TwistWriter,
                                        public SwingWriter,
                                        public SkinTransferWriter {
public:
    RDFAPI_MEMBER ~RigDefinitionWriter() override;
    /**
        @brief Initialize the Writer from the given Reader.
        @note
            This function copies all the data from the given Reader into the Writer instance,
            by calling each getter function of the Reader, and passing the return values to
            the matching setter functions in the Writer.
            It is implemented in the abstract class itself to provide the functionality for
            all RDF Writers.
        @param source
            The source RDF Reader from which the data needs to be copied.
    */
    RDFAPI_MEMBER virtual void setFrom(const RigDefinitionReader* source);
};

}  // namespace rdf
