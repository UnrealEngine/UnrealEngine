// Copyright Epic Games, Inc. All Rights Reserved.

#include <ts/utils/ts_utils.h>
#include <ts/ResizeHelper.h>
#include <carbon/Math.h>
#include <carbon/utils/Timer.h>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

namespace detail
{
using ImageType = Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>;

ImageType ResizeImage(const ImageType& image, const int new_size, const Eigen::Vector3f& offset, TaskThreadPool* threadPool)
{
    if (image.cols() == new_size && offset == Eigen::Vector3f::Zero())
    {
        return image;
    }
    return ResizeImageCubic3f(image, new_size, new_size, offset, threadPool);
}

ImageType uint8_to_fp(const uint8_t* imageData, int resolution) {
    Eigen::Map<const Eigen::Matrix<uint8_t, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>> in_map(imageData, resolution, resolution * 3);

    Eigen::Matrix<float, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> float_in = in_map.cast<float>();

    float_in = float_in * (2.0f / 255.0f);
    float_in.array() -= 1.0f;

    Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor> out(resolution, resolution);
    for (int i = 0; i < resolution; ++i) {
        for (int j = 0; j < resolution; ++j) {
            out(i, j) = Eigen::Vector3f(float_in(i, j * 3), float_in(i, j * 3 + 1), float_in(i, j * 3 + 2));
        }
    }

    return out;
}

ImageType ModelDataToImageType(const Model_Data& model_data)
{
    CARBON_ASSERT(model_data.word_size() == 1, "Incorrect word size");
    return detail::uint8_to_fp(model_data.data<uint8_t>(), model_data.cols());
}

Eigen::Map<const ImageType> reshape_square_hwc2hwc(Eigen::Ref<const Eigen::VectorXf> src)
{
    CARBON_ASSERT(src.size() % 3 == 0, "Input vector does not contain 3 channels.");
    const int n_pixels = int(src.size() / 3);
    const int size = (int)sqrt(n_pixels);

    return Eigen::Map<const Eigen::Matrix<Eigen::Vector3f, -1, -1, Eigen::RowMajor>>((const Eigen::Vector3f*)src.data(), size, size);
}

ImageType uint16_to_fp_reshape_square_hwc2hwc(Eigen::Ref<const Eigen::VectorX<std::uint16_t>> in, TaskThreadPool* threadPool)
{
    ImageType result;
    uint16_to_fp_reshape_square_hwc2hwc(in, result, threadPool);
    return result;
}

ImageType uint8_to_fp_reshape_square_hwc2hwc(Eigen::Ref<const Eigen::VectorX<std::uint8_t>> in, TaskThreadPool* threadPool)
{
    ImageType result;
    uint8_to_fp_reshape_square_hwc2hwc(in, result, threadPool);
    return result;
}

void uint16_to_fp_reshape_square_hwc2hwc(Eigen::Ref<const Eigen::VectorX<std::uint16_t>> in, Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>& out, TaskThreadPool* threadPool)
{
    CARBON_ASSERT(in.size() % 3 == 0, "Input vector does not contain 3 channels.");
    const int n_pixels = int(in.size() / 3);
    const int size = (int)sqrt(n_pixels);

    out.resize(size, size);

    auto inMatrix = Eigen::Map<const Eigen::Matrix<std::uint16_t, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>>(in.data(), size, size * 3);
    auto outMatrix = Eigen::Map<Eigen::Matrix<float, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>>((float*)out.data(), size, size * 3);
    if (threadPool)
    {
        auto convertData = [&](int start, int end) {
            outMatrix.array()(Eigen::seq(start, end -1), Eigen::all) = inMatrix.array()(Eigen::seq(start, end -1), Eigen::all).template cast<float>() * (2.0f / 65535.0f) - 1.0f;
        };
        threadPool->AddTaskRangeAndWait((int)outMatrix.rows(), convertData);
    }
    else
    {
        outMatrix = (inMatrix.template cast<float>() * (2.0f / 65535.0f)).array() - 1.0f;
    }
}

void uint8_to_fp_reshape_square_hwc2hwc(Eigen::Ref<const Eigen::VectorX<std::uint8_t>> in, Eigen::Matrix<Eigen::Vector3f, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>& out, TaskThreadPool* threadPool)
{
    CARBON_ASSERT(in.size() % 3 == 0, "Input vector does not contain 3 channels.");
    const int n_pixels = int(in.size() / 3);
    const int size = (int)sqrt(n_pixels);

    out.resize(size, size);

    auto inMatrix = Eigen::Map<const Eigen::Matrix<std::uint8_t, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>>(in.data(), size, size * 3);
    auto outMatrix = Eigen::Map<Eigen::Matrix<float, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>>((float*)out.data(), size, size * 3);
    if (threadPool)
    {
        auto convertData = [&](int start, int end) {
            outMatrix.array()(Eigen::seq(start, end -1), Eigen::all) = inMatrix.array()(Eigen::seq(start, end -1), Eigen::all).template cast<float>() * (2.0f / 255.0f) - 1.0f;
        };
        threadPool->AddTaskRangeAndWait((int)outMatrix.rows(), convertData);
    }
    else
    {
        outMatrix = (inMatrix.template cast<float>() * (2.0f / 65535.0f)).array() - 1.0f;
    }
}

ImageType normalize_normal_map(const ImageType& normal_map)
{
    const float eps = 1e-12f;
    ImageType normal_map_normalized = normal_map;

    for (int i = 0; i < normal_map_normalized.rows(); i++) {
        for (int j = 0; j < normal_map_normalized.cols(); j++) {
            Eigen::Vector3f& vec = normal_map_normalized(i, j);

            // Transform x and y axis to get vector representation
            vec.x() = vec.x() * 2.0f - 1.0f;
            vec.y() = vec.y() * 2.0f - 1.0f;

            // Normalize vector
            const float length = vec.norm();
            vec /= (length + eps);

            // Back to image representation
            vec.x() = 0.5f * (vec.x() + 1.0f);
            vec.y() = 0.5f * (vec.y() + 1.0f);
        }
    }

    return normal_map_normalized;
}

} // namespace detail

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)
