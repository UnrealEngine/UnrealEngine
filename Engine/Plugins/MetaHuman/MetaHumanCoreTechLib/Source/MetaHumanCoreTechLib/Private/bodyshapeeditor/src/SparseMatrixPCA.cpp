// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <bodyshapeeditor/SparseMatrixPCA.h>

#include <carbon/common/Log.h>
#include <carbon/utils/Base64.h>

#include <pma/ScopedPtr.h>
#include <terse/archives/binary/InputArchive.h>
#include <terse/archives/binary/OutputArchive.h>
#include <trio/streams/MemoryStream.h>

#include <cstdint>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

namespace
{

template <class TArchive>
void SerializeSparseMatrixPCA(TArchive& archive,
                              const SparseMatrix<float>& mean,
                              const std::vector<Eigen::MatrixXf>& mods,
                              const std::vector<std::vector<int>>& rowsPerPart,
                              const std::vector<std::vector<int>>& colIndicesPerRow,
                              const Eigen::MatrixXf& globalToMods)
{
    std::vector<std::uint32_t> rows;
    std::vector<std::uint32_t> cols;
    std::vector<float> values;
    for (int k = 0; k < mean.outerSize(); ++k)
    {
        for (SparseMatrix<float>::InnerIterator it(mean, k); it; ++it)
        {
            rows.push_back(it.row());
            cols.push_back(it.col());
            values.push_back(it.value());
        }
    }
    archive(mean.cols());
    archive(mean.rows());
    archive(rows);
    archive(cols);
    archive(values);

    archive(mods.size());
    for (const auto& mod : mods)
    {
        archive(mod.cols());
        archive(mod.rows());
        archive(std::vector<float>(mod.data(), mod.data() + mod.size()));
    }

    archive(rowsPerPart);
    archive(colIndicesPerRow);
    archive(globalToMods.cols());
    archive(globalToMods.rows());
    archive(std::vector<float>(globalToMods.data(), globalToMods.data() + globalToMods.size()));
}

template <class TArchive>
void DeserializeSparseMatrixPCA(TArchive& archive,
                                SparseMatrix<float>& mean,
                                std::vector<Eigen::MatrixXf>& mods,
                                std::vector<std::vector<int>>& rowsPerPart,
                                std::vector<std::vector<int>>& colIndicesPerRow,
                                Eigen::MatrixXf& globalToMods)
{
    std::vector<std::uint32_t> rows;
    std::vector<std::uint32_t> cols;
    std::vector<float> values;

    SparseMatrix<float>::Index colCount;
    SparseMatrix<float>::Index rowCount;
    archive(colCount);
    archive(rowCount);
    archive(rows);
    archive(cols);
    archive(values);
    CARBON_ASSERT(rows.size() == cols.size(), "Model matrix has wrong entries");
    CARBON_ASSERT(rows.size() == values.size(), "Model matrix has wrong entries");
    std::vector<Eigen::Triplet<float>> triplets;
    triplets.reserve(values.size());
    for (size_t j = 0; j < rows.size(); j++)
    {
        triplets.push_back(Eigen::Triplet<float>(rows[j], cols[j], values[j]));
    }
    mean.resize(rowCount, colCount);
    mean.setFromTriplets(triplets.begin(), triplets.end());

    auto archiveDynMatrix = [&](Eigen::MatrixXf& matrix)
    {
        Eigen::MatrixXf::Index matColCount;
        Eigen::MatrixXf::Index matRowCount;
        archive(matColCount);
        archive(matRowCount);
        std::vector<float> matValues;
        archive(matValues);
        matrix = Eigen::Map<Eigen::MatrixXf> { matValues.data(), matRowCount, matColCount };
    };

    std::vector<Eigen::MatrixXf>::size_type modCount;
    archive(modCount);

    mods.resize(modCount);
    for (std::size_t mi = 0u; mi < modCount; ++mi)
    {
        archiveDynMatrix(mods[mi]);
    }

    archive(rowsPerPart);
    archive(colIndicesPerRow);
    archiveDynMatrix(globalToMods);
}

} // namespace

int SparseMatrixPCA::pcaModCount() const
{
    int i = 0;
    for (const auto& m : mods)
    {
        i += m.cols();
    }
    return i;
}

int SparseMatrixPCA::numColsForRows(const std::vector<int>& rows) const
{
    int totalCols = 0;
    for (int ri : rows)
    {
        totalCols += static_cast<int>(colIndicesPerRow[ri].size());
    }
    return totalCols;
}

void SparseMatrixPCA::ReadFromDNA(const dna::Reader* reader, const std::string& modelName)
{
    auto modelStr64 = reader->getMetaDataValue(modelName.c_str());
    if (modelStr64.size() == 0u)
    {
        return;
    }
    auto modelStr = TITAN_NAMESPACE::Base64Decode(std::string { modelStr64.begin(), modelStr64.end() });
    auto stream = pma::makeScoped<trio::MemoryStream>(modelStr.size());
    stream->open();
    stream->write(modelStr.data(), modelStr.size());
    stream->seek(0);
    modelStr.clear();
    terse::BinaryInputArchive<trio::MemoryStream> archive { stream.get() };
    DeserializeSparseMatrixPCA(archive, mean, mods, rowsPerPart, colIndicesPerRow, globalToMods);
}

void SparseMatrixPCA::WriteToDNA(dna::Writer* writer, const std::string& modelName) const
{
    auto stream = pma::makeScoped<trio::MemoryStream>();
    stream->open();

    terse::BinaryOutputArchive<trio::MemoryStream> archive { stream.get() };
    SerializeSparseMatrixPCA(archive, mean, mods, rowsPerPart, colIndicesPerRow, globalToMods);

    stream->seek(0);
    std::string modelStr {};
    modelStr.resize(stream->size());
    stream->read(modelStr.data(), modelStr.size());

    LOG_INFO("{} Size before base64 {}", modelName, modelStr.size());
    auto modelStr64 = TITAN_NAMESPACE::Base64Encode(reinterpret_cast<const unsigned char*>(modelStr.c_str()), modelStr.size());
    LOG_INFO("Size after encoding {}", modelStr64.size());
    writer->setMetaData(modelName.c_str(), modelStr64.c_str());
    writer->setMetaData((modelName + "_ver").c_str(), "0.0.1");
}

void SparseMatrixPCA::ReadFromStream(trio::BoundedIOStream* stream)
{
    terse::BinaryInputArchive<trio::BoundedIOStream> archive { stream };
    std::string serializationVersion;
    archive(serializationVersion);

    if (serializationVersion != "0.0.2")
    {
        CARBON_CRITICAL("Serialization version mismatch: expected 0.0.2, got {}", serializationVersion.c_str());
    }

    DeserializeSparseMatrixPCA(archive, mean, mods, rowsPerPart, colIndicesPerRow, globalToMods);
}

void SparseMatrixPCA::WriteToStream(trio::BoundedIOStream* stream) const
{
    terse::BinaryOutputArchive<trio::BoundedIOStream> archive { stream };
    std::string serializationVersion = ("0.0.2");
    archive(serializationVersion);
    SerializeSparseMatrixPCA(archive, mean, mods, rowsPerPart, colIndicesPerRow, globalToMods);
}

SparseMatrix<float> SparseMatrixPCA::calculateResult(const Eigen::VectorXf& global) const
{
    auto pcaCoeffAllRegions = globalToMods * global;
    std::size_t inputOffset = 0;
    auto result = mean;
    for (int ri = 0; ri < mods.size(); ++ri)
    {
        const auto& mod = mods[ri];
        auto pcaCoeff = pcaCoeffAllRegions.middleRows(inputOffset, mod.cols()).transpose().array();
        Eigen::VectorXf regionResult = mod.col(0) * pcaCoeff[0];

        for (int mi = 1; mi < mod.cols(); ++mi)
        {
            regionResult += mod.col(mi) * pcaCoeff[mi];
        }

        inputOffset += mod.cols();

        int jOffset = 0;
        // size_t counters: j was uint16_t against a size_t bound, so a row with more than 65535 column
        // indices would wrap the counter and loop forever (and both comparisons were signed/unsigned).
        for (size_t i = 0; i < rowsPerPart[ri].size(); ++i)
        {
            const auto rowIndex = rowsPerPart[ri][i];
            for (size_t j = 0; j < colIndicesPerRow[rowIndex].size(); ++j)
            {
                const auto ji = colIndicesPerRow[rowIndex][j];
                result.coeffRef(rowIndex, ji) += regionResult[jOffset];
                jOffset++;
            }
        }
    }
    return result;
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
