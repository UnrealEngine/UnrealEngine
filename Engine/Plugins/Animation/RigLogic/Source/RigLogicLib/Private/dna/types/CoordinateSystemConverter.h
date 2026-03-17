// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "dna/Configuration.h"

namespace dna {

struct DNA;

class CoordinateSystemConverter {
public:
    CoordinateSystemConverter(const CoordinateSystem& dstCoordinateSystem_,
                              RotationSequence dstRotationSequence_,
                              const RotationSign& dstRotationSigns_,
                              MemoryResource* memRes_);
    void convert(DNA& dna);

private:
    void convertNeutralJointTranslations(DNA& dna,
                                         const CoordinateSystem& srcCoordinateSystem,
                                         RotationSequence srcRotationSequence,
                                         const RotationSign& srcRotationSigns);
    void convertNeutralJointRotations(DNA& dna,
                                      const CoordinateSystem& srcCoordinateSystem,
                                      RotationSequence srcRotationSequence,
                                      const RotationSign& srcRotationSigns);
    void convertJointDeltas(DNA& dna,
                            const CoordinateSystem& srcCoordinateSystem,
                            RotationSequence srcRotationSequence,
                            const RotationSign& srcRotationSigns);
    void convertVertexPositions(DNA& dna,
                                const CoordinateSystem& srcCoordinateSystem,
                                RotationSequence srcRotationSequence,
                                const RotationSign& srcRotationSigns);
    void convertVertexNormals(DNA& dna,
                              const CoordinateSystem& srcCoordinateSystem,
                              RotationSequence srcRotationSequence,
                              const RotationSign& srcRotationSigns);
    void convertBlendShapeDeltas(DNA& dna,
                                 const CoordinateSystem& srcCoordinateSystem,
                                 RotationSequence srcRotationSequence,
                                 const RotationSign& srcRotationSigns);
    void convertRBFSolverRawControlValues(DNA& dna,
                                          const CoordinateSystem& srcCoordinateSystem,
                                          RotationSequence srcRotationSequence,
                                          const RotationSign& srcRotationSigns);

private:
    CoordinateSystem dstCoordinateSystem;
    RotationSequence dstRotationSequence;
    RotationSign dstRotationSigns;
    MemoryResource* memRes;
};

}  // namespace dna
