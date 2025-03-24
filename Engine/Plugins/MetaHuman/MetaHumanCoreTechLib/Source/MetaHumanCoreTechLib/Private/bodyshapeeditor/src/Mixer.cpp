// Copyright Epic Games, Inc. All Rights Reserved.

#include "bodyshapeeditor/Mixer.h"
#include "carbon/common/Log.h"
#include "dna/Reader.h"
#include "nls/math/Math.h"
#include "pma/ScopedPtr.h"
#include "terse/archives/binary/InputArchive.h"
#include "terse/archives/binary/OutputArchive.h"
#include "trio/streams/MemoryStream.h"

#include "carbon/common/Defs.h"
#include <algorithm>
#include <carbon/io/JsonIO.h>
#include <carbon/io/Utils.h>
#include "carbon/utils/Base64.h"
#include <rig/SkinningWeightUtils.h>

#include <cstddef>
#include <cstring>
#include <string>


template <class T>
Mixer<T>::Mixer(const std::string& filename) :
    Mixer(ReadJson(ReadFile(filename)))
{}

template <class T>
Mixer<T>::Mixer(const JsonElement& json)
{
    InitFromJson(json);
}

template <class T>
void Mixer<T>::InitFromJson(const JsonElement& json)
{
    if (json.Contains("dna") && json["dna"].IsArray())
    {
        const auto& dnaArray = json["dna"].Array();
        pcaNames.resize(dnaArray.size());
        pcaCoefficients.resize(dnaArray.size());
        pcaOffsets.resize(dnaArray.size());
        rbfJointMatrices.resize(dnaArray.size());
        skinningMatrices.resize(dnaArray.size());
        for (size_t i = 0; i < dnaArray.size(); i++)
        {
            pcaNames[i] = dnaArray[i]["name"].String();
            const std::vector<T> coeffs = dnaArray[i]["pca"].Get<std::vector<T>>();
            const std::vector<T> offs = dnaArray[i]["offset"].Get<std::vector<T>>();
            pcaCoefficients[i] = Eigen::Map<const Eigen::VectorX<T>>(coeffs.data(), coeffs.size());
            pcaOffsets[i] = Eigen::Map<const Eigen::Matrix3X<T>>(offs.data(), 3, offs.size() / 3);

            if (dnaArray[i].Contains("rbfposes"))
            {
                const auto& rbf = dnaArray[i]["rbfposes"];
                const std::vector<int> shape = rbf["shape"].Get<std::vector<int>>();
                const std::vector<int> rows = rbf["rows"].Get<std::vector<int>>();
                const std::vector<int> cols = rbf["cols"].Get<std::vector<int>>();
                const std::vector<T> values = rbf["vals"].Get<std::vector<T>>();
                CARBON_ASSERT(rows.size() == cols.size(), "RBF matrix has wrong entries");
                CARBON_ASSERT(rows.size() == values.size(), "RBF matrix has wrong entries");
                std::vector<Eigen::Triplet<T>> triplets;
                for (size_t j = 0; j < rows.size(); j++)
                {
                    triplets.push_back(Eigen::Triplet<T>(rows[j], cols[j], values[j]));
                }
                rbfJointMatrices[i].resize(shape[0], shape[1]);
                rbfJointMatrices[i].setFromTriplets(triplets.begin(), triplets.end());
            }

            if (dnaArray[i].Contains("skins"))
            {
                const auto& skin = dnaArray[i]["skins"];
                const std::vector<int> shape = skin["shape"].Get<std::vector<int>>();
                const std::vector<int> rows = skin["rows"].Get<std::vector<int>>();
                const std::vector<int> cols = skin["cols"].Get<std::vector<int>>();
                const std::vector<T> values = skin["vals"].Get<std::vector<T>>();
                CARBON_ASSERT(rows.size() == cols.size(), "Skin matrix has wrong entries");
                CARBON_ASSERT(rows.size() == values.size(), "Skin matrix has wrong entries");
                std::vector<Eigen::Triplet<T>> triplets;
                for (size_t j = 0; j < rows.size(); j++)
                {
                    triplets.push_back(Eigen::Triplet<T>(rows[j], cols[j], values[j]));
                }
                skinningMatrices[i].resize(shape[0], shape[1]);
                skinningMatrices[i].setFromTriplets(triplets.begin(), triplets.end());
            }
        }
    }
    if (json.Contains("weights") && json["weights"].IsArray())
    {
        const std::vector<T> coeffs = json["weights"].Get<std::vector<T>>();
        pcaWeights = Eigen::Map<const Eigen::VectorX<T>>(coeffs.data(), coeffs.size());
    }
    if (pcaCoefficients.size() > 0 && pcaWeights.size() != pcaCoefficients[0].size())
    {
        pcaWeights = Eigen::VectorX<T>::Ones(pcaCoefficients[0].size());
    }
}

template <class T>
Mixer<T>::Mixer(const dna::Reader* reader)
{
    auto mixerVersion = reader->getMetaDataValue("mixer_model_v");
    std::string latestVersion = "0.0.1";
    if (std::equal(mixerVersion.begin(), mixerVersion.end(), latestVersion.begin(), latestVersion.end()))
    {
        auto mixerStr64 = reader->getMetaDataValue("mixer_model");
        auto mixerStr = TITAN_NAMESPACE::Base64Decode(std::string{ mixerStr64.begin(), mixerStr64.end() });
        auto stream = pma::makeScoped<trio::MemoryStream>(mixerStr.size());
        stream->open();
        stream->write(mixerStr.data(), mixerStr.size());
        stream->seek(0);
        mixerStr.clear();
        terse::BinaryInputArchive<trio::MemoryStream> archive{ stream.get() };

        archive(pcaNames);
        std::vector<T> coeffs;
        archive(coeffs);
        pcaWeights = Eigen::Map<const Eigen::VectorX<T>>(coeffs.data(), coeffs.size());

        int dnaCount = static_cast<int>(pcaNames.size());
        pcaCoefficients.resize(dnaCount);
        pcaOffsets.resize(dnaCount);
        rbfJointMatrices.resize(dnaCount);
        skinningMatrices.resize(dnaCount);
        for (size_t i = 0; i < dnaCount; i++)
        {
            std::vector<T> coeffs2;
            archive(coeffs2);
            pcaCoefficients[i] = Eigen::Map<const Eigen::VectorX<T>>(coeffs2.data(), coeffs2.size());

            std::vector<T> offs;
            archive(offs);
            pcaOffsets[i] = Eigen::Map<const Eigen::Matrix3X<T>>(offs.data(), 3, offs.size() / 3);

            const auto archiveSparseMatrix = [&](SparseMatrix<T>& sparseMatrix) {
                    int rowNum, colNum;
                    archive(colNum);
                    archive(rowNum);
                    std::vector<std::uint16_t> rows;
                    archive(rows);
                    std::vector<std::uint16_t> cols;
                    archive(cols);
                    std::vector<T> values;
                    archive(values);
                    CARBON_ASSERT(rows.size() == cols.size(), "Mixer matrix has wrong entries");
                    CARBON_ASSERT(rows.size() == values.size(), "Mixer matrix has wrong entries");
                    std::vector<Eigen::Triplet<T>> triplets;
                    triplets.reserve(values.size());
                    for (size_t j = 0; j < rows.size(); j++)
                    {
                        triplets.push_back(Eigen::Triplet<T>(rows[j], cols[j], values[j]));
                    }
                    sparseMatrix.resize(rowNum, colNum);
                    sparseMatrix.setFromTriplets(triplets.begin(), triplets.end());
                };
            archiveSparseMatrix(rbfJointMatrices[i]);
            archiveSparseMatrix(skinningMatrices[i]);
        }
    }
    else
    {
        const auto mixerJsonStringView = reader->getMetaDataValue("mixer_model");
        const JsonElement mixerJson = ReadJson(std::string { mixerJsonStringView.data(), mixerJsonStringView.size() });
        InitFromJson(mixerJson);
    }
}

template <typename T>
void Mixer<T>::WriteToDNA(dna::Writer* writer) const
{
    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->open();

    terse::BinaryOutputArchive<trio::MemoryStream> archive{ stream.get() };
    archive(pcaNames);
    int dnaCount = static_cast<int>(pcaNames.size());

    std::vector<T> pcaWeightsTemp{ pcaWeights.data(), pcaWeights.data() + pcaWeights.size() };
    archive(pcaWeightsTemp);

    size_t skinningSize = 0u;
    size_t rbfSize = 0u;
    size_t deltaSize = 0u;


    for (size_t i = 0; i < dnaCount; i++)
    {
        std::vector<T> coeffs { pcaCoefficients[i].data(), pcaCoefficients[i].data() + pcaCoefficients[i].size() };
        archive(coeffs);
        Eigen::VectorX<T> offsetTemp = Eigen::Map<const Eigen::VectorX<T>>(pcaOffsets[i].data(), pcaOffsets[i].size());
        std::vector<T> offs { offsetTemp.data(), offsetTemp.data() + offsetTemp.size() };
        archive(offs);
        deltaSize += offs.size() * 4;
        auto archiveSparseMatrix = [&](const SparseMatrix<T>& sparseMatrix) {
                std::vector<std::uint16_t> rows;
                std::vector<std::uint16_t> cols;
                std::vector<T> values;
                for (int k = 0; k < sparseMatrix.outerSize(); ++k)
                {
                    for (typename SparseMatrix<T>::InnerIterator it(sparseMatrix, k); it; ++it)
                    {
                        rows.push_back(it.row());
                        cols.push_back(it.col());
                        values.push_back(it.value());
                    }
                }

                int colNum = sparseMatrix.cols();
                int rowNum = sparseMatrix.rows();
                archive(colNum);
                archive(rowNum);
                archive(rows);
                archive(cols);
                archive(values);
                return 2 * rowNum + 2 * colNum + values.size() * 4;
            };
        rbfSize += archiveSparseMatrix(rbfJointMatrices[i]);
        skinningSize += archiveSparseMatrix(skinningMatrices[i]);
    }
    stream->seek(0);
    std::string mixerStr{};
    mixerStr.resize(stream->size());
    stream->read(mixerStr.data(), mixerStr.size());

    LOG_INFO("SKN {}", skinningSize);
    LOG_INFO("RBF {}", rbfSize);
    LOG_INFO("DLT {}", deltaSize);

    LOG_INFO("Size before base64 {}", mixerStr.size());

    auto mixerStr64 = TITAN_NAMESPACE::Base64Encode(reinterpret_cast<const unsigned char*>(mixerStr.c_str()), mixerStr.size());
    LOG_INFO("Size after encoding {}", mixerStr64.size());
    writer->setMetaData("mixer_model", mixerStr64.c_str());
    writer->setMetaData("mixer_model_v", "0.0.1");
}

template <class T>
const Eigen::SparseVector<T> Mixer<T>::GetWeights(const Eigen::VectorX<T>& rawControls) const
{
    const int numNeighbors = std::min<int>(3, (int)pcaCoefficients.size());

    Eigen::SparseVector<T> result(pcaCoefficients.size());

    std::vector<T> distance(pcaCoefficients.size());

    for (size_t i = 0; i < pcaCoefficients.size(); i++)
    {
        distance[i] = (pcaCoefficients[i] - rawControls.head(pcaCoefficients[i].size())).cwiseProduct(pcaWeights).norm();
    }

    // sort distances and keep track of indices
    std::vector<size_t> idx(pcaCoefficients.size());
    std::iota(idx.begin(), idx.end(), 0);
    std::sort(idx.begin(), idx.end(),
              [&distance](size_t i, size_t j) {
        return distance[i] < distance[j];
    });

    // create weights
    const T maxDistance = distance[idx[numNeighbors]];
    T sum = T(0);
    for (int i = 0; i < numNeighbors; i++)
    {
        const T w = T(1) - distance[idx[i]] / maxDistance;
        if (w > T(0))
        {
            result.insert(idx[i]) = w;
            sum += w;
        }
    }
    if (sum == 0)
    {
        sum = 1.0;
        result.insert(idx[0]) = 1.0f;
    }
    result /= sum;

    return result;
}

template <class T>
const std::vector<std::string>& Mixer<T>::GetNames() const
{
    return pcaNames;
}

template <class T>
const Eigen::VectorX<T>& Mixer<T>::GetPcaCoefficients(int idx) const
{
    if ((idx < 0) || (idx >= (int)pcaCoefficients.size()))
    {
        CARBON_CRITICAL("invalid index {} for mixer (size {})", idx, pcaCoefficients.size());
    }
    return pcaCoefficients[idx];
}

template <class T>
const Eigen::Matrix3X<T>& Mixer<T>::GetPcaOffsets(int idx) const
{
    if ((idx < 0) || (idx >= (int)pcaOffsets.size()))
    {
        CARBON_CRITICAL("invalid index {} for mixer (size {})", idx, pcaOffsets.size());
    }
    return pcaOffsets[idx];
}


template <class T>
const Eigen::Matrix3X<T> Mixer<T>::EvaluateDelta(const Eigen::SparseVector<T>& weights) const
{
    const auto& idx0 = weights.innerIndexPtr()[0];
    const auto& w0 = weights.valuePtr()[0];

    Eigen::Matrix3X<T> offsets = pcaOffsets[idx0] * w0;
    for (int i = 1; i < weights.nonZeros(); i++)
    {
        const auto& idx = weights.innerIndexPtr()[i];
        const auto& w = weights.valuePtr()[i];
        offsets += w * pcaOffsets[idx];
    }

    return offsets;
}

template <class T>
const SparseMatrix<T> Mixer<T>::EvaluateRBF(const Eigen::SparseVector<T>& weights) const
{
    const auto& idx0 = weights.innerIndexPtr()[0];
    const auto& w0 = weights.valuePtr()[0];

    SparseMatrix<T> rbf = rbfJointMatrices[idx0] * w0;
    for (int i = 1; i < weights.nonZeros(); i++)
    {
        const auto& idx = weights.innerIndexPtr()[i];
        const auto& w = weights.valuePtr()[i];
        rbf += w * rbfJointMatrices[idx];
    }

    return rbf;
}

template <class T>
const SparseMatrix<T> Mixer<T>::EvaluateSkin(const Eigen::SparseVector<T>& weights, const int maxSkinWeights) const
{
    const auto& idx0 = weights.innerIndexPtr()[0];
    const auto& w0 = weights.valuePtr()[0];

    SparseMatrix<T> skin = skinningMatrices[idx0] * w0;
    for (int i = 1; i < weights.nonZeros(); i++)
    {
        const auto& idx = weights.innerIndexPtr()[i];
        const auto& w = weights.valuePtr()[i];
        skin += w * skinningMatrices[idx];
    }

    skinningweightutils::SortPruneAndRenormalizeSkinningWeights(skin, maxSkinWeights);

    return skin;
}

// explicitly instantiate the rig geometry classes
template class Mixer<float>;
template class Mixer<double>;
