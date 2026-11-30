// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Stylization/LipColor.h"

/**
 * Module-internal pass builders of the lip color; not exported.
 */
namespace UE::TextureSynthesis::Stylization
{
/** Uploads the coverage and signed distance. The FLipCoverage must stay alive until the graph has executed. */
FLipCoverageRDG UploadLipCoverage(FRDGBuilder& GraphBuilder, const FLipCoverage& Coverage);

/** LipCoverage.feather(radius), the feather value replicated in xyz. */
FRDGImage AddLipFeatherPass(FRDGBuilder& GraphBuilder, const FLipCoverageRDG& Coverage, float Feather);

/** LipCoverage.compose on a byte image of the coverage's size, with the feather image of AddLipFeatherPass. */
FRDGImage AddLipComposePass(FRDGBuilder& GraphBuilder, const FRDGImage& PreparedBytes, const FRDGImage& Feather, const FLipColorSettings& Settings);
}
