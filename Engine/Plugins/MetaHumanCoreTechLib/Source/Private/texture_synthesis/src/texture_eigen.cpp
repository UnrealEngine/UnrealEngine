// Copyright Epic Games, Inc. All Rights Reserved.

#include <ts/texture_eigen.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> ts::TextureEigen::reshape_square_cwh2hwc(Eigen::Ref<const Eigen::VectorXf> src, int rows, int cols)
{
    const int size = int(src.size() / 3);
    if (size != rows * cols)
    {
        LOG_ERROR("invalid texture size");
        Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>();
    }

    Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> result(rows, cols);
    auto outMatrix = Eigen::Map<Eigen::Matrix<float, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>>((float*)result.data(), rows, cols * 3);
        
    for (int k = 0; k < 3; ++k)
    {
        auto inMatrix = Eigen::Map<const Eigen::Matrix<float, Eigen::Dynamic, Eigen::Dynamic, Eigen::ColMajor>>(src.data() + k * size, cols, rows);
        outMatrix(Eigen::all, Eigen::seq(k, Eigen::last, 3)) = inMatrix;
    }

    return result;
}

Eigen::Map<const Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>> ts::TextureEigen::reshape_square_hwc2hwc(Eigen::Ref<const Eigen::VectorXf> src, int rows, int cols)
{
    return Eigen::Map<const Eigen::Matrix<Eigen::Vector3f, -1, -1, Eigen::RowMajor>>((const Eigen::Vector3f*)src.data(), rows, cols);
}


Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> ts::TextureEigen::uint16_to_fp_reshape_square_hwc2hwc(Eigen::Ref<const Eigen::VectorX<std::uint16_t>> in)
{
    CARBON_ASSERT(in.size() % 3 == 0, "Input vector does not contain 3 channels.");
    int size = int(in.size() / 3);
    int sqrtSize = (int)sqrt(size);

    Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> result(sqrtSize, sqrtSize);

    auto inMatrix = Eigen::Map<const Eigen::Matrix<std::uint16_t, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>>(in.data(), sqrtSize, sqrtSize * 3);
    auto outMatrix = Eigen::Map<Eigen::Matrix<float, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>>((float*)result.data(), sqrtSize, sqrtSize * 3);
    outMatrix = (inMatrix.template cast<float>() * (2.0f / 65535.0f)).array() - 1.0f;

    return result;
}

Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> ts::TextureEigen::uint16_to_fp_reshape_square_cwh2hwc(Eigen::Ref<const Eigen::VectorX<std::uint16_t>> in)
{
    CARBON_ASSERT(in.size() % 3 == 0, "Input vector does not contain 3 channels.");
    int size = int(in.size() / 3);
    int sqrtSize = (int)sqrt(size);

    Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> result(sqrtSize, sqrtSize);
    auto outMatrix = Eigen::Map<Eigen::Matrix<float, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>>((float*)result.data(), sqrtSize, sqrtSize * 3);
        
    for (int k = 0; k < 3; ++k)
    {
        auto inMatrix = Eigen::Map<const Eigen::Matrix<std::uint16_t, Eigen::Dynamic, Eigen::Dynamic, Eigen::ColMajor>>(in.data() + k * size, sqrtSize, sqrtSize);
        outMatrix(Eigen::all, Eigen::seq(k, Eigen::last, 3)) = (inMatrix.template cast<float>() * (2.0f / 65535.0f)).array() - 1.0f;
    }

    return result;
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)
