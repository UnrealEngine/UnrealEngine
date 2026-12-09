// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/types/Aliases.h"

namespace dnac2 {

class DNACalibDNAReaderImpl;
struct ExpressionCalculationData;
struct RawExpression;

class DNAExporter {
public:
    DNAExporter();
    DNAExporter(float jointTranslationThreshold_,
                float jointRotationThreshold_,
                float jointScaleThreshold_,
                float blendShapeDeltaThreshold_);
    void setJointTranslationPruningThreshold(float threshold);
    void setJointRotationPruningThreshold(float threshold);
    void setJointScalePruningThreshold(float threshold);
    void setBlendShapeDeltaPruningThreshold(float threshold);

    void exportExpressions(const ExpressionCalculationData& expressionCalculationData,
                           ConstArrayView<RawExpression> expressions,
                           const RigDefinitionReader* rdf,
                           DNACalibDNAReaderImpl* output) const;

private:
    float jointTranslationThreshold;
    float jointRotationThreshold;
    float jointScaleThreshold;
    float blendShapeDeltaThreshold;
};

}  // namespace dnac2
