// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "carbon/common/Defs.h"
#include "carbon/io/JsonIO.h"
#include "dna/Reader.h"
#include "dna/Writer.h"
#include <carbon/Common.h>
#include <nls/math/Math.h>

#include <numeric>

using namespace TITAN_NAMESPACE;

template <class T>
class Mixer
{
public:
    explicit Mixer(const std::string& filename);
    explicit Mixer(const JsonElement& json);
    explicit Mixer(const dna::Reader* reader);

    const Eigen::SparseVector<T> GetWeights(const Eigen::VectorX<T>& rawControls) const;
    const std::vector<std::string>& GetNames() const;
    const Eigen::VectorX<T>& GetPcaCoefficients(int idx) const;
    const Eigen::Matrix3X<T>& GetPcaOffsets(int idx) const;


    const Eigen::Matrix3X<T> EvaluateDelta(const Eigen::SparseVector<T>& weights) const;
    const SparseMatrix<T> EvaluateRBF(const Eigen::SparseVector<T>& weights) const;
    const SparseMatrix<T> EvaluateSkin(const Eigen::SparseVector<T>& weights, const int maxSkinWeights = 12) const;

    void WriteToDNA(dna::Writer* writer) const;
private:
    void InitFromJson(const JsonElement& json);

private:
    std::vector<std::string> pcaNames;
    std::vector<Eigen::VectorX<T>> pcaCoefficients;
    std::vector<Eigen::Matrix3X<T>> pcaOffsets;
    std::vector<SparseMatrix<T>> rbfJointMatrices;
    std::vector<SparseMatrix<T>> skinningMatrices;
    Eigen::VectorX<T> pcaWeights;
};
